/*
 * Hardware GPU backend on the SDL3 GPU API (Metal on macOS, Vulkan or
 * Direct3D 12 on Windows).
 *
 * VRAM lives in an upscaled RGBA8 render target (1024*S x 512*S). Every
 * texel encodes a 16-bit PS1 pixel (5-5-5 colour + mask bit in alpha), so
 * the fragment shader can reconstruct raw VRAM words to decode 4/8/15-bit
 * textures and CLUTs exactly like the hardware does, while primitives are
 * rasterized at S times the native resolution.
 *
 * Textures are sampled from a second texture (vram_read) that is refreshed
 * from the render target only when a draw samples an area that was
 * rendered to since the last refresh (render-to-texture).
 *
 * Semi-transparency maps to fixed-function blending:
 *   mode 0  B/2 + F/2   (constant 0.5, 0.5)
 *   mode 1  B + F
 *   mode 2  B - F       (reverse subtract)
 *   mode 3  B + F/4     (constant 0.25, 1)
 * Textured semi-transparent primitives are drawn in two passes (opaque
 * texels, then texels with the STP bit), as on the PS1 only STP texels
 * blend.
 */
#include <math.h>
#include <stdlib.h>

#include "../hw/gpu.h"
#include "../platform/movie.h"
#include "../runtime/legacy.h"
#include "../runtime/pgxp.h"
#include "../runtime/psx.h"
#include "../runtime/widescreen.h"
#include "../runtime/controls_stage4.h"
#include "render.h"
#include "hd_text.h"
#include "stage6_gpu.h"
#include "water_modes.h"
#include "../game/ar_render_adapter.h"
#include "light_cell.h"
#include "panel_priority.h"
#include "panel_bounds.h"
#include "texcache.h"
#include "ray_scene.h"
#include "relief.h"

/* shaders: GLSL sources in shaders/, compiled for every backend by
 * tools/compile_shaders.py */
#include "shaders_gen.h"

/* Only the game device opts into this private Vulkan layer. The launcher,
 * alternate graphics APIs and machines without a matching module retain
 * the ordinary GPU software traversal. No changes to the system loader. */
static struct {
    SDL_SharedObject *lib;
    uint64_t (*build)(const RayFace *, uint32_t, uint32_t);
    void (*motion)(const RayFace *, uint32_t, uint64_t *, unsigned, uint32_t);
    uint64_t section, scene[2];
    uint32_t solid, moving[2];
} rq;
bool g_rt_software, g_rt_hardware;

#if defined(_WIN32) || defined(__linux__)
#ifdef _WIN32
#define RT_LIB "rq.dll"
#define ENV_SEP ";"
#else
#define RT_LIB "rq.so"
#define ENV_SEP ":"
#endif

static void restore_loader(const char *key, char *previous) {
    if (previous) SDL_setenv_unsafe(key, previous, 1);
    else SDL_unsetenv_unsafe(key);
    SDL_free(previous);
}

static SDL_GPUDevice *try_ray_query(void) {
    const char *base = SDL_GetBasePath();
    if (!base || g_rt_software || !strcmp(g_render_driver, "direct3d12")) return NULL;
    char dir[4096], plugin[4096];
    int n = SDL_snprintf(dir, sizeof dir, "%srt", base);
    if (n < 0 || (size_t)n >= sizeof dir || SDL_strstr(dir, ENV_SEP)) return NULL;
    n = SDL_snprintf(plugin, sizeof plugin, "%s/" RT_LIB, dir);
    if (n < 0 || (size_t)n >= sizeof plugin) return NULL;
    rq.lib = SDL_LoadObject(plugin);
    if (!rq.lib) {
        LOGI("render", "Vulkan Ray Query module unavailable");
        return NULL;
    }
    SDL_GPUDevice *dev = NULL;
    int (*ready)(void) = (int (*)(void))SDL_LoadFunction(rq.lib, "reborn_rq_ready");
    rq.build = (uint64_t (*)(const RayFace *, uint32_t, uint32_t))
        SDL_LoadFunction(rq.lib, "build_section_rq");
    rq.motion = (void (*)(const RayFace *, uint32_t, uint64_t *, unsigned, uint32_t))
        SDL_LoadFunction(rq.lib, "submit_moving");
    if (ready && rq.build && rq.motion) {
        const char *path = SDL_getenv_unsafe("VK_LAYER_PATH");
        const char *layers = SDL_getenv_unsafe("VK_INSTANCE_LAYERS");
        char *old_path = path ? SDL_strdup(path) : NULL;
        char *old_layers = layers ? SDL_strdup(layers) : NULL;
        char *paths = NULL, *names = NULL;
        if ((!path || old_path) && (!layers || old_layers) &&
            SDL_asprintf(&paths, "%s%s%s", dir, path && *path ? ENV_SEP : "", path ? path : "") >= 0 &&
            SDL_asprintf(&names, "VK_LAYER_REBORN_rq%s%s", layers && *layers ? ENV_SEP : "",
                         layers ? layers : "") >= 0) {
            if (!SDL_setenv_unsafe("VK_LAYER_PATH", paths, 1) &&
                !SDL_setenv_unsafe("VK_INSTANCE_LAYERS", names, 1))
                dev = render_create_device();
            restore_loader("VK_INSTANCE_LAYERS", old_layers);
            restore_loader("VK_LAYER_PATH", old_path);
        } else {
            SDL_free(old_layers);
            SDL_free(old_path);
        }
        SDL_free(paths);
        SDL_free(names);
        if (dev && !strcmp(SDL_GetGPUDeviceDriver(dev), "vulkan") && ready()) {
            g_rt_hardware = true;
            return dev;
        }
    }
    SDL_UnloadObject(rq.lib);
    SDL_zero(rq);
    return dev;
}
#endif

static SDL_GPUDevice *create_game_device(bool enabled) {
    SDL_GPUDevice *dev = NULL;
    g_rt_hardware = false;
#if defined(_WIN32) || defined(__linux__)
    if (enabled) dev = try_ray_query();
#endif
    if (!dev) dev = render_create_device();
    if (dev) LOGI("render", "Path Tracing backend: %s (%s)",
                  g_rt_hardware ? "Vulkan Ray Query" : "software",
                  g_rt_software ? "forced software" : "automatic");
    return dev;
}

/* Vulkan can skip all coverage tests for opaque triangles. The remainder
 * stays in the cutout geometry. Material and geometry order must match. */
static uint32_t group_solid(RayFace *faces, uint32_t count) {
    uint32_t i = 0;
    while (i < count) {
        unsigned opaque = ~0u;
        for (unsigned j = 0; j < 128; ++j) opaque &= faces[i].cut[j];
        if (opaque == ~0u) ++i;
        else if (i < --count) {
            RayFace tmp = faces[i];
            faces[i] = faces[count];
            faces[count] = tmp;
        }
    }
    return count;
}


/* ------------------------------------------------------------------ */

typedef enum {
    LAYER_WORLD_3D, LAYER_VIEWMODEL_3D, LAYER_TRANSPARENT_3D, LAYER_WATER, LAYER_UI_2D, LAYER_FMV, LAYER_DRIP
} RenderLayer;

static RenderLayer classify_layer(uint32_t flags) {
    if (flags & PRIM_WEAPON) return LAYER_VIEWMODEL_3D;
    if (flags & PRIM_WS_SPRITE) return LAYER_TRANSPARENT_3D;
    if (!(flags & PRIM_WORLD) || (flags & (PRIM_WS_2D | PRIM_WS_FULL))) return LAYER_UI_2D;
    return (flags & PRIM_SEMI) ? LAYER_TRANSPARENT_3D : LAYER_WORLD_3D;
}

#include "facility_host.h"
#include "../runtime/auriga.h"

typedef struct {
    uint32_t first, count;
    int blend;      /* -1 none, 0..3 semi mode */
    uint32_t pass;  /* 0 all, 1 opaque texels, 2 stp texels */
    int sx, sy, sw, sh; /* scissor in native pixels */
    bool depth;
    RenderLayer layer;
    SDL_GPUTexture *cached, *material;
    int image;          /* replacement image + 1, 0 = game textures */
} DrawCmd;

typedef struct {
    float rect[4];
    uint32_t texel[64];
} PanelImage;

typedef struct {
    PanelLight light;
    PanelImage image;
    uint32_t mount;
    uint64_t seen, first_seen;
    unsigned confirmations;
    unsigned level;
} PanelRecord;

typedef struct {
    float world[3][4], rect[4], cam[4], grid[4], options[4], reuse[4];
} TraceView;

typedef struct {
    float pos[4], rgb[4], axis[4];
} PathLight;

typedef struct {
    TraceView cur;
    float old_view[3][4], old_rect[4], old_cam[4], path[4];
    PathLight source[STAGE6_MAX_LIGHTS];
    uint64_t accel[2];
    float liquid[4];
    RebornWake wake;
} PathView;
_Static_assert(sizeof(PathView)==256+48*64+sizeof(RebornWake),"section path uniforms");

typedef struct {
    float rect[4], camera[4], inv_fade, count, metric_y, eye_z;
    float shadow_near, tan_half, columns, tile_size;
    float specular, traced, reserved[2];
    float world[3][4]; // same camera inverse as the path and refraction passes
    RebornWake wake;
    // The complete geometry and images stay in storage. Uniform
    // slots only hold the header and per-light derived values.
    PanelLight lights[PANEL_CACHE];
    PanelImage image[PANEL_CACHE];
} PanelUniform;

// Keep the FP32 light sums separate from the live material and indirect
// light. Single-depth pages keep a prefix to tolerate blinking tail lamps.
// Split pages compact the list, so their key covers the entire inventory.
typedef struct {
    PanelUniform key;
    SDL_GPUTexture *sum, *direct, *surface;
    bool observed, valid, unavailable, stable;
} PanelMemo;

static bool panel_prefix_matches(const PanelUniform *a, const PanelUniform *b, unsigned keep) {
    return !memcmp(a,b,offsetof(PanelUniform,reserved)) &&
           !memcmp(a->lights,b->lights,keep*sizeof(PanelLight)) &&
           !memcmp(a->image,b->image,keep*sizeof(PanelImage));
}

_Static_assert(offsetof(PanelUniform,lights)==448, "reflection header layout");
_Static_assert(PANEL_CACHE==256 && sizeof(PanelLight)==64 && sizeof(PanelImage)==272,
               "reflection storage layout");
// Dense dynamic scenes keep separate static and live reverse-Z depth.
// The game can build the next page before presenting the previous one.
typedef struct {
    SDL_GPUTexture *depth;
    unsigned rows;
    bool active;
    unsigned count;
    unsigned tile[PANEL_CACHE];
    PanelProjections projections;
} FixedAtlas;

// SDL Vulkan descriptors expose 4 KiB per uniform slot, even when
// maxUniformBufferRange is larger. Never truncate a section to fit.
typedef float PanelTerms[PANEL_CACHE][4];
_Static_assert(sizeof(PanelTerms)<=4096, "reflection uniform too large");

#define MAX_VERTS 65536
#define MAX_DRAWS 8192
/* upload staging: room for several flushes / uploads per frame */
#define VTB_SIZE (4u * MAX_VERTS * (uint32_t)sizeof(HwVertex))
#define TEX_TB_SIZE (8u * 1024u * 1024u)
#define MAX_IMAGES 64



enum { GRID_PLANES = 48 };
typedef struct {
    double a, b, c;
    uint16_t page, clut;
    uint32_t rect;
    unsigned order;
} GridPlane;

/* The immutable state depends on attachment sample count, not scale.
 * Cache only the variants used in this session. In particular switching
 * back on D3D12 should not compile all the lighting shaders a second time. */
typedef struct {
    SDL_GPUGraphicsPipeline *draw_pipe[2][6], *s6_pipe[2][5], *water[2], *traced_world, *opaque_depth, *traced_visible;
    SDL_GPUGraphicsPipeline *reflect_world, *reflect_visible;
    SDL_GPUGraphicsPipeline *image_pipe, *blit_pipe;
} PipelineSet;

static struct {
    PipelineSet variants[SDL_GPU_SAMPLECOUNT_8+1];
    GridPlane planes[GRID_PLANES];
    uint64_t plane_frame;
    unsigned plane_count;
    SDL_GPUDevice *dev;
    SDL_Window *win;
    RenderConfig cfg;
    RenderPerf timing;
    bool extra_frame;
    int S;
    unsigned layers[LAYER_FMV + 1];
    unsigned passes, draw_count;
    CacheStats previous;
    SDL_GPUTexture *msaa, *depth;
    struct {
        SDL_GPUTexture *depth, *lower;
        SDL_GPUBuffer *storage;
        SDL_GPUTransferBuffer *upload;
        unsigned rows;
        SDL_GPUGraphicsPipeline *reduce, *bounded, *split;
        bool ready, unavailable;
        unsigned generation, count;
        float view[PANEL_CACHE][16];
        PanelTerms shape, basis;
    } panel_cache;
    SDL_GPUSampleCount samples;
    int tmp_w, tmp_h;
    Uint32 dl_bytes;
    bool depth_clear;
    uint64_t depth_frame;
    // The page being scanned out can lag behind the draw by a field.
    struct { uint64_t flip; uint16_t section; bool packed; float matte; RebornWaterSurface water; } world[2];
    SDL_GPUTexture *vram, *vram_read, *upload, *tmp, *offscreen;
    int off_w, off_h;
    SDL_GPUBuffer *vbuf;
    SDL_GPUTransferBuffer *vtb, *tex_tb, *dl_tb;
    SDL_GPUGraphicsPipeline *shadow_pipe;     /* Stage 6 2048x2048 flashlight depth pass */
    SDL_GPUTexture *shadow_depth, *room_depth, *surface_map;
    SDL_GPUGraphicsPipeline *flux_pipe;
    SDL_GPUBuffer *light_ssbo;
    SDL_GPUTransferBuffer *light_tb;
    bool shadow_clear;
    uint64_t shadow_frame;
    SDL_GPUGraphicsPipeline *disp_pipe, *disp_off_pipe, *glow_pipe;
    SDL_GPUTexture *glow[4], *optics, *streaks;
    SDL_GPUTexture *reflection, *filtered;
    RayTree *tree;
    SDL_GPUTransferBuffer *ray_tb;
    SDL_GPUTexture *probes, *probe_history, *radiance;
    float probe_grid[3];
    uint32_t probe_epoch, probe_phase;
    uint64_t probe_frame;
    SDL_GPUGraphicsPipeline *trace_pipe, *probe_pipe, *room_pipe;
    SDL_GPUBuffer *section, *section_storage; /* section is NULL until a valid upload */
    SectionScratch section_scratch;
    uint32_t section_capacity, section_transfer_capacity;
    SDL_GPUTransferBuffer *section_transfer;
    SDL_GPUGraphicsPipeline *region_pipe;
    bool region_resolve;
    SDL_GPUGraphicsPipeline *path_pipe, *section_pipe, *resolve_pipe;
    SDL_GPUTexture *history[2], *soft[2], *direct, *path_samples;
    SDL_GPUGraphicsPipeline *direct_pipe, *visibility_pipe;
    struct {
        SDL_GPUGraphicsPipeline *march[2], *filter;
        SDL_GPUTexture *light[2][2], *depth[2][2], *resolved;
        unsigned count, mode, generation;
        uint64_t frame;
        float view[3][4], rect[4], cam[4];
    } air;
    SDL_GPUTexture *visibility[2];
    unsigned direct_count, direct_flags, direct_still;
    uint64_t direct_frame;
    uint16_t prev_travel[96];
    float direct_view[3][4], direct_cam[4], direct_lens[3];
    int direct_page;
    SectionStats section_stats;
    ModelCursor warm;
    unsigned warm_draws;
    unsigned loading_fields;
    uint32_t section_epoch, map, section_id, atlas, section_generation, path_count, path_flags;
    uint64_t path_frame, retry_frame;
    unsigned steady_frames, reactive_frames;
    bool had_beam;
    float prev_view[3][4], prev_rect[4], prev_cam[4];
    SDL_GPUTransferBuffer *paint_transfer;
    bool paint_retry;
    PanelLight static_lamps[512];
    PanelImage static_image[512];
    uint32_t static_id[512];
    unsigned static_count;
    PanelRecord panels[PANEL_CACHE];
    uint64_t panel_frame;
    uint32_t panel_epoch, panel_rooms;
    SDL_GPUGraphicsPipeline *reflection_pipe, *filter_pipe, *panel_pipe;
    SDL_GPUGraphicsPipeline *panel_store, *panel_load, *split_store, *split_load;
    SDL_GPUGraphicsPipeline *receiver_pipe, *coverage_pipe, *optics_pipe;
    struct {
        SDL_GPUTexture *color, *depth, *coverage, *scene, *panel_depth;
        float cam[4], inv_fade;
        PanelUniform panels;
        unsigned depth_rows;
        PanelMemo memo;
        bool bounded;
        FixedAtlas fixed;
        TraceView view;
        uint16_t travel[96];
        float path_view[3][4];
        uint32_t section_generation, light_count;
        AirField medium;
        unsigned light_flags[STAGE6_MAX_LIGHTS];
        PathLight source[STAGE6_MAX_LIGHTS];
        PanelLight world_lamp[PANEL_CACHE];
        uint32_t ray_vertices;
        SDL_GPUBuffer *tree;
        bool masked, traced, liquid;
        uint64_t frame;
        bool valid;
    } receivers[2];
    SDL_GPUSampler *nearest, *linear, *image_sampler, *texture_sampler;
    SDL_GPUTexture *images[MAX_IMAGES];
    int nimages;
    SDL_GPUCommandBuffer *cmd;
    bool d3d12;
    uint32_t sampler_count;
    HwVertex verts[MAX_VERTS];
    uint32_t nverts;
    DrawCmd draws[MAX_DRAWS];
    uint32_t ndraws;
    /* rendered-since-last-refresh area of vram (native coords) */
    int dirty_x1, dirty_y1, dirty_x2, dirty_y2;
    bool dirty;
    uint8_t *capture;
    int cap_w, cap_h;
    bool capture_wanted;
    RenderOverlayFn overlay;
    uint32_t vtb_off, tex_off; /* staging offsets in this command buffer */
    /* fences of the last frames submitted (see submit_frame) */
    SDL_GPUFence *inflight[2];
    int inflight_pos;
    bool hold_aspect;
    float held_aspect;
    // Keep game VRAM, movies and premultiplied interface formats independent
    // from changes to the monitor transfer function.
    SDL_GPUTextureFormat ui_format, output_format;
    OutputMode output;
    SDL_GPUTexture *linear_frame, *ui_frame;
    SDL_GPUGraphicsPipeline *linear_pipe, *output_pipe, *preview_pipe, *proof_pipe, *off_preview_pipe;
    SDL_GPUTexture *proof;
    Uint32 color_w, color_h;
    bool calibration, ui_drawn, movie_frame, refresh_color, chart_saved;
    int last_request;
    bool last_hdr;
    char status[96];
} H;

static bool wide_frame(void) {
    return H.output==COLOR_SCRGB || H.output==COLOR_PQ || H.cfg.hdr_proof || H.cfg.probe_wide;
}

const char *render_output_name(void) {
    return H.output==COLOR_SCRGB ? "scRGB" : H.output==COLOR_PQ ? "HDR10 PQ" : "SDR";
}
const char *render_output_status(void) { return H.status; }
SDL_GPUTextureFormat render_ui_format(void) { return H.ui_format; }
void render_display_changed(void) { H.refresh_color=true; }
void render_calibration(bool enabled) { H.calibration=enabled; }
void render_update_color(const DisplayColor *settings) {
    if (H.cfg.color.mode!=settings->mode) H.refresh_color=true;
    H.cfg.color=*settings;
}
static SDL_GPUSwapchainComposition composition(OutputMode mode) {
    if (mode==COLOR_SCRGB) return SDL_GPU_SWAPCHAINCOMPOSITION_HDR_EXTENDED_LINEAR;
    if (mode==COLOR_PQ) return SDL_GPU_SWAPCHAINCOMPOSITION_HDR10_ST2084;
    return SDL_GPU_SWAPCHAINCOMPOSITION_SDR;
}
static bool set_present_mode(bool vsync);
static void release_color_targets(void) {
    if(H.linear_frame) SDL_ReleaseGPUTexture(H.dev,H.linear_frame);
    if(H.ui_frame) SDL_ReleaseGPUTexture(H.dev,H.ui_frame);
    if(H.proof) SDL_ReleaseGPUTexture(H.dev,H.proof);
    H.linear_frame=H.ui_frame=H.proof=NULL;
    H.color_w=H.color_h=0;
}

static SDL_GPUShader *make_shader_ex(const ShaderBlob *b, SDL_GPUShaderStage stage,
                                     int samplers, int storage_buffers, int uniforms) {
    SDL_GPUShader *s = render_create_shader_ex(H.dev, b, stage, samplers, storage_buffers, uniforms);
    if (!s)
        fatal("shader: %s", SDL_GetError());
    return s;
}

static SDL_GPUShader *make_shader(const ShaderBlob *b, SDL_GPUShaderStage stage,
                                  int samplers, int uniforms) {
    return make_shader_ex(b, stage, samplers, 0, uniforms);
}

enum { BLEND_MIST = 4 };

static SDL_GPUColorTargetBlendState blend_state(int mode) {
    SDL_GPUColorTargetBlendState b = {0};
    if (mode < 0)
        return b;
    b.enable_blend = true;
    b.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    b.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
    b.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    switch (mode) {
    case BLEND_MIST:
        // Only the particle atlas in a shoulder-encoded HDR scene.
        // C' = C * (1 - density) + scatter * density. Overlapping
        // puffs converge on diffuse light instead of encoding a lamp.
        b.src_color_blendfactor = SDL_GPU_BLENDFACTOR_CONSTANT_COLOR;
        b.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR;
        b.color_blend_op = SDL_GPU_BLENDOP_ADD;
        break;
    case 0:
        b.src_color_blendfactor = SDL_GPU_BLENDFACTOR_CONSTANT_COLOR;
        b.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_CONSTANT_COLOR;
        b.color_blend_op = SDL_GPU_BLENDOP_ADD;
        break;
    case 1:
        b.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        b.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        b.color_blend_op = SDL_GPU_BLENDOP_ADD;
        break;
    case 2:
        b.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        b.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        b.color_blend_op = SDL_GPU_BLENDOP_REVERSE_SUBTRACT;
        break;
    default:
        b.src_color_blendfactor = SDL_GPU_BLENDFACTOR_CONSTANT_COLOR;
        b.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        b.color_blend_op = SDL_GPU_BLENDOP_ADD;
        break;
    }
    return b;
}

/* premultiplied alpha over the picture, leaving the target's alpha (mask bit) */
static SDL_GPUColorTargetBlendState image_blend_state(void) {
    SDL_GPUColorTargetBlendState b = {0};
    b.enable_blend = true;
    b.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    b.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    b.color_blend_op = SDL_GPU_BLENDOP_ADD;
    b.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
    b.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    b.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    return b;
}

static SDL_GPUGraphicsPipeline *make_draw_pipeline(SDL_GPUShader *vs, SDL_GPUShader *fs,
                                                   SDL_GPUColorTargetBlendState blend, bool depth, bool opaque) {
    SDL_GPUVertexBufferDescription vbd = {
        .slot = 0, .pitch = sizeof(HwVertex),
        .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX};
    SDL_GPUVertexAttribute attrs[5] = {
        {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(HwVertex, x)},
        {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, offsetof(HwVertex, r)},
        {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(HwVertex, u)},
        {3, 0, SDL_GPU_VERTEXELEMENTFORMAT_UINT4, offsetof(HwVertex, info)},
        {4, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, offsetof(HwVertex, w)},
    };
    SDL_GPUColorTargetDescription ctd = {
        .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .blend_state = blend};
    SDL_GPUGraphicsPipelineCreateInfo ci = {
        .vertex_shader = vs,
        .fragment_shader = fs,
        .multisample_state = {.sample_count = H.samples},
        .vertex_input_state = {&vbd, 1, attrs, 5},
        .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .rasterizer_state = {.fill_mode = SDL_GPU_FILLMODE_FILL,
                             .cull_mode = SDL_GPU_CULLMODE_NONE},
        .target_info = {.color_target_descriptions = &ctd,
                        .num_color_targets = 1},
    };
    if (H.depth) {
        ci.target_info.has_depth_stencil_target = true;
        ci.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
        ci.depth_stencil_state.enable_depth_test = depth;
        ci.depth_stencil_state.enable_depth_write = depth && opaque;
        ci.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_GREATER_OR_EQUAL;
    }
    SDL_GPUGraphicsPipeline *p = SDL_CreateGPUGraphicsPipeline(H.dev, &ci);
    if (!p)
        fatal("draw pipeline: %s", SDL_GetError());
    return p;
}

static SDL_GPUGraphicsPipeline *make_stage6_pipeline(SDL_GPUShader *vs, SDL_GPUShader *fs,
                                                     SDL_GPUColorTargetBlendState blend, bool depth, bool opaque) {
    SDL_GPUVertexBufferDescription vbd = {
        .slot = 0, .pitch = sizeof(HwVertex),
        .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX};
    SDL_GPUVertexAttribute attrs[7] = {
        {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(HwVertex, x)},
        {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, offsetof(HwVertex, r)},
        {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(HwVertex, u)},
        {3, 0, SDL_GPU_VERTEXELEMENTFORMAT_UINT4, offsetof(HwVertex, info)},
        {4, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, offsetof(HwVertex, w)},
        {5, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(HwVertex, view_pos)},
        {6, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(HwVertex, normal)},
    };
    SDL_GPUColorTargetDescription ctd = {
        .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .blend_state = blend};
    SDL_GPUGraphicsPipelineCreateInfo ci = {
        .vertex_shader = vs,
        .fragment_shader = fs,
        .multisample_state = {.sample_count = H.samples},
        .vertex_input_state = {&vbd, 1, attrs, 7},
        .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .rasterizer_state = {.fill_mode = SDL_GPU_FILLMODE_FILL,
                             .cull_mode = SDL_GPU_CULLMODE_NONE},
        .target_info = {.color_target_descriptions = &ctd,
                        .num_color_targets = 1},
    };
    if (H.depth) {
        ci.target_info.has_depth_stencil_target = true;
        ci.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
        ci.depth_stencil_state.enable_depth_test = depth;
        ci.depth_stencil_state.enable_depth_write = depth && opaque;
        ci.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_GREATER_OR_EQUAL;
    }
    SDL_GPUGraphicsPipeline *p = SDL_CreateGPUGraphicsPipeline(H.dev, &ci);
    if (!p)
        fatal("stage6 pipeline: %s", SDL_GetError());
    return p;
}

typedef enum { SHADOW_DEPTH, SHADOW_PANEL, SHADOW_ROOM, SHADOW_SECTION, SHADOW_FLUX, RECEIVER, COVERAGE } SurfacePass;

static SDL_GPUGraphicsPipeline *make_shadow_pipeline(SurfacePass pass) {
    bool reflective = pass == SHADOW_FLUX || pass == RECEIVER || pass == COVERAGE;
    bool coverage = pass == COVERAGE;
    SDL_GPUColorTargetDescription colors[2] = {
        {.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM},
        {.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM}};
    if (pass == RECEIVER) colors[0].format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    if (coverage) colors[0].format = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
    bool world = pass == SHADOW_ROOM || pass == SHADOW_SECTION;
    SDL_GPUShader *vs = world ? make_shader_ex(pass == SHADOW_SECTION ? &k_section_shadow_vert : &k_room_shadow_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 1, 1) :
                       make_shader(coverage || pass == RECEIVER ? &k_receiver_vert :
                                     pass == SHADOW_PANEL ? &k_panel_shadow_vert : &k_flashlight_shadow_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    SDL_GPUShader *fs = pass==SHADOW_SECTION ? make_shader_ex(&k_section_shadow_frag,SDL_GPU_SHADERSTAGE_FRAGMENT,0,1,0) :
                        world ? make_shader(&k_room_shadow_frag,SDL_GPU_SHADERSTAGE_FRAGMENT,0,0) :
                       make_shader(coverage ? &k_coverage_frag : pass == RECEIVER ? &k_receiver_frag :
                                    reflective ? &k_flashlight_flux_frag : &k_flashlight_shadow_frag, SDL_GPU_SHADERSTAGE_FRAGMENT, pass==RECEIVER ? 2 : 1, 1);
    SDL_GPUVertexBufferDescription vbd = {
        .slot = 0, .pitch = sizeof(HwVertex),
        .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX};
    SDL_GPUVertexAttribute attrs[7] = {
        {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(HwVertex, x)},
        {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, offsetof(HwVertex, r)},
        {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(HwVertex, u)},
        {3, 0, SDL_GPU_VERTEXELEMENTFORMAT_UINT4, offsetof(HwVertex, info)},
        {4, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, offsetof(HwVertex, w)},
        {5, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(HwVertex, view_pos)},
        {6, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(HwVertex, normal)},
    };
    SDL_GPUGraphicsPipelineCreateInfo ci = {
        .vertex_shader = vs,
        .fragment_shader = fs,
        .vertex_input_state = {&vbd, 1, attrs, 7},
        .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .rasterizer_state = {.fill_mode = SDL_GPU_FILLMODE_FILL,
                             .cull_mode = SDL_GPU_CULLMODE_NONE,
                             // Reject the emitter housing inside the near
                             // plane instead of clamping it to maximum depth.
                             .enable_depth_clip = pass == SHADOW_PANEL || world,
                             .enable_depth_bias = !coverage,
                             .depth_bias_constant_factor = -1.0f},
        .depth_stencil_state = {.enable_depth_test = !coverage,
                                .enable_depth_write = !coverage,
                                .compare_op = SDL_GPU_COMPAREOP_GREATER_OR_EQUAL},
        .target_info = {.num_color_targets = pass == RECEIVER ? 2u : reflective ? 1u : 0u,
                        .color_target_descriptions = reflective ? colors : NULL,
                        .has_depth_stencil_target = !coverage,
                        .depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT},
    };
    if (world) memset(&ci.vertex_input_state,0,sizeof ci.vertex_input_state);
    SDL_GPUGraphicsPipeline *p = SDL_CreateGPUGraphicsPipeline(H.dev, &ci);
    SDL_ReleaseGPUShader(H.dev, vs);
    SDL_ReleaseGPUShader(H.dev, fs);
    if (!p)
        fatal("shadow pipeline: %s", SDL_GetError());
    return p;
}

typedef struct { float x, y, u, v; } BlitVertex;

static SDL_GPUGraphicsPipeline *make_blit_pipeline(void) {
    SDL_GPUShader *vs = make_shader(&k_blit_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    SDL_GPUShader *fs = make_shader(&k_blit_frag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
    SDL_GPUVertexBufferDescription vbd = {
        .slot = 0, .pitch = sizeof(BlitVertex),
        .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX};
    SDL_GPUVertexAttribute attrs[2] = {
        {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 0},
        {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 8},
    };
    SDL_GPUColorTargetDescription ctd = {
        .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM};
    SDL_GPUGraphicsPipelineCreateInfo ci = {
        .vertex_shader = vs,
        .fragment_shader = fs,
        .multisample_state = {.sample_count = H.samples},
        .vertex_input_state = {&vbd, 1, attrs, 2},
        .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .rasterizer_state = {.cull_mode = SDL_GPU_CULLMODE_NONE},
        .target_info = {.color_target_descriptions = &ctd,
                        .num_color_targets = 1},
    };
    SDL_GPUGraphicsPipeline *p = SDL_CreateGPUGraphicsPipeline(H.dev, &ci);
    SDL_ReleaseGPUShader(H.dev, vs);
    SDL_ReleaseGPUShader(H.dev, fs);
    if (!p)
        fatal("blit pipeline: %s", SDL_GetError());
    return p;
}

static SDL_GPUGraphicsPipeline *make_display_pipeline(SDL_GPUTextureFormat fmt, const ShaderBlob *fragment) {
    SDL_GPUShader *vs = make_shader(&k_disp_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
    bool store=fragment==&k_panel_store_frag || fragment==&k_panel_split_store_frag;
    bool load=fragment==&k_panel_load_frag || fragment==&k_panel_split_load_frag;
    bool direct=fragment==&k_direct_rt_frag;
    bool air=fragment==&k_air_frag || fragment==&k_rq_air_frag;
    bool pair=direct || fragment==&k_path_trace_frag ||
              fragment==&k_reflection_filter_frag;
    bool reduce=fragment==&k_panel_min_frag;
    int samplers = reduce ? 1 :
                   fragment==&k_panel_split_load_frag ? 8 : fragment==&k_panel_split_store_frag ? 5 :
                   (fragment==&k_panel_bounded_frag || fragment==&k_panel_split_frag) ? 5 :
                   load ? 7 : store ? 4 : (pair || fragment==&k_output_frag) ? 2 : fragment == &k_disp_frag ? 7 :
                   (fragment == &k_room_probe_frag || fragment == &k_region_frag) ? 1 :
                   fragment == &k_optics_frag || fragment == &k_reflection_frag ? 4 : 3;
    int uniforms = reduce || fragment == &k_region_frag ? 0 : 1;
    bool tracing = fragment == &k_room_trace_frag || fragment == &k_room_probe_frag;
    const ShaderBlob *code = fragment;
    if (g_rt_hardware && direct) code = &k_rq_direct_rt_frag;
    if (g_rt_hardware && fragment == &k_path_trace_frag) code = &k_rq_path_trace_frag;
    bool panels=fragment==&k_reflection_frag || store || load || fragment==&k_panel_bounded_frag || fragment==&k_panel_split_frag;
    SDL_GPUShader *fs = make_shader_ex(code, SDL_GPU_SHADERSTAGE_FRAGMENT, samplers,
                                      direct || air || fragment == &k_path_trace_frag ? 2 : (tracing || panels),
                                      panels ? 3 : uniforms);
    SDL_GPUColorTargetDescription ctd[4] = {{.format=fmt},{.format=air ?
        SDL_GPU_TEXTUREFORMAT_R16_FLOAT : SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT},
        {.format=SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT},{.format=fmt}};
    SDL_GPUGraphicsPipelineCreateInfo ci = {
        .vertex_shader = vs,
        .fragment_shader = fs,
        .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .rasterizer_state = {.cull_mode = SDL_GPU_CULLMODE_NONE},
        .target_info = {.color_target_descriptions = ctd,
                        .num_color_targets = store ? 4 : direct || air ? 2 : 1},
    };
    SDL_GPUGraphicsPipeline *p = SDL_CreateGPUGraphicsPipeline(H.dev, &ci);
    SDL_ReleaseGPUShader(H.dev, vs);
    SDL_ReleaseGPUShader(H.dev, fs);
    if (!p)
        fatal("display pipeline: %s", SDL_GetError());
    return p;
}

static SDL_GPUTexture *make_texture(int w, int h, SDL_GPUTextureUsageFlags usage) {
    SDL_GPUTextureCreateInfo ci = {
        .type = SDL_GPU_TEXTURETYPE_2D,
        .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .usage = usage,
        .width = (Uint32)w,
        .height = (Uint32)h,
        .layer_count_or_depth = 1,
        .num_levels = 1,
    };
    SDL_GPUTexture *t = SDL_CreateGPUTexture(H.dev, &ci);
    if (!t)
        fatal("texture %dx%d: %s", w, h, SDL_GetError());
    return t;
}

RenderPerf render_perf(void) {
    CacheStats current = texcache_stats();
    RenderPerf stats = H.timing;
    stats.passes = H.passes;
    stats.draws = H.draw_count;
    stats.uploads = current.uploads - H.previous.uploads;
    stats.evictions = current.evictions - H.previous.evictions;
    stats.cache_kb = current.bytes / 1024;
    stats.deferred = current.deferred - H.previous.deferred;
    H.timing = (RenderPerf){0};
    H.previous = current;
    H.passes = H.draw_count = 0;
    return stats;
}

/* Keep the multisample surface between passes. Every reader (including
 * VRAM self-copies) uses its resolved single-sample counterpart. */
static SDL_GPUColorTargetInfo vram_target(void) {
    H.passes++;
    return (SDL_GPUColorTargetInfo){
        .texture = H.msaa ? H.msaa : H.vram, .load_op = SDL_GPU_LOADOP_LOAD,
        .resolve_texture = H.msaa ? H.vram : NULL,
        .store_op = H.msaa ? SDL_GPU_STOREOP_RESOLVE_AND_STORE : SDL_GPU_STOREOP_STORE};
}

static void ensure_download(int w, int h) {
    Uint32 bytes = (Uint32)w * (Uint32)h * 4;
    if (bytes <= H.dl_bytes)
        return;
    if (H.dl_tb)
        SDL_ReleaseGPUTransferBuffer(H.dev, H.dl_tb);
    SDL_GPUTransferBufferCreateInfo info = {.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD,
                                             .size = bytes};
    H.dl_tb = SDL_CreateGPUTransferBuffer(H.dev, &info);
    if (!H.dl_tb)
        fatal("readback buffer: %s", SDL_GetError());
    H.dl_bytes = bytes;
}

static void ensure_cmd(void) {
    if (!H.cmd) {
        H.cmd = SDL_AcquireGPUCommandBuffer(H.dev);
        if (!H.cmd)
            fatal("acquire command buffer: %s", SDL_GetError());
        H.vtb_off = H.tex_off = 0;
        H.sampler_count = 0;
    }
}

/* Staging for uploads: within one command buffer, successive uploads go to
 * disjoint ranges of the same transfer buffer, and the buffer is cycled
 * (SDL hands out an instance no pending command buffer uses) only for the
 * first upload of a command buffer or when it is full. Cycling on every
 * upload made SDL allocate a new instance per flush while the earlier ones
 * were still referenced by the same command buffer: hundreds of megabytes
 * per frame in flight. Returns the mapped range; *at is its offset and
 * *cycled says whether a destination buffer written from it must be cycled
 * too (its earlier contents may still be in use). */
static uint8_t *stage_map(SDL_GPUTransferBuffer *tb, uint32_t *off, uint32_t size,
                          uint32_t bytes, uint32_t align, uint32_t *at, bool *cycled) {
    bool cycle = *off == 0 || *off + bytes > size;
    if (cycle)
        *off = 0;
    uint8_t *p = SDL_MapGPUTransferBuffer(H.dev, tb, cycle);
    if (!p)
        fatal("map transfer buffer: %s", SDL_GetError());
    *at = *off;
    *off = (*off + bytes + align - 1) & ~(align - 1);
    if (cycled)
        *cycled = cycle;
    return p + *at;
}

static inline void rgba_from16(uint16_t p, uint8_t *o) {
    int r = p & 31, g = (p >> 5) & 31, b = (p >> 10) & 31;
    o[0] = (uint8_t)((r * 255 + 15) / 31);
    o[1] = (uint8_t)((g * 255 + 15) / 31);
    o[2] = (uint8_t)((b * 255 + 15) / 31);
    o[3] = (p & 0x8000) ? 255 : 0;
}

static inline uint16_t from_rgba(const uint8_t *c) {
    int r = (c[0] * 31 + 127) / 255, g = (c[1] * 31 + 127) / 255,
        b = (c[2] * 31 + 127) / 255;
    return (uint16_t)(r | (g << 5) | (b << 10) | (c[3] > 127 ? 0x8000 : 0));
}

/* ------------------------------------------------------------------ */
/* dirty tracking                                                      */

static void mark_dirty(int x1, int y1, int x2, int y2) {
    if (x1 < 0) x1 = 0;
    if (y1 < 0) y1 = 0;
    if (x2 > 1023) x2 = 1023;
    if (y2 > 511) y2 = 511;
    if (x1 > x2 || y1 > y2)
        return;
    texcache_write(x1, y1, x2-x1+1, y2-y1+1, true);
    if (!H.dirty) {
        H.dirty_x1 = x1, H.dirty_y1 = y1, H.dirty_x2 = x2, H.dirty_y2 = y2;
        H.dirty = true;
        return;
    }
    if (x1 < H.dirty_x1) H.dirty_x1 = x1;
    if (y1 < H.dirty_y1) H.dirty_y1 = y1;
    if (x2 > H.dirty_x2) H.dirty_x2 = x2;
    if (y2 > H.dirty_y2) H.dirty_y2 = y2;
}

static bool dirty_overlaps(int x1, int y1, int x2, int y2) {
    if (!H.dirty)
        return false;
    return !(x2 < H.dirty_x1 || x1 > H.dirty_x2 || y2 < H.dirty_y1 ||
             y1 > H.dirty_y2);
}

/* ------------------------------------------------------------------ */
/* batch submission                                                    */

/* Keep the optional pipelines and D32 shadow target out of Vanilla.
 * F2 can opt in while a game is already running. */
static void init_lighting_pipelines(void) {
    SDL_GPUShader *s6vs = make_shader(&k_lighting_perpixel_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    SDL_GPUShader *s6fs = make_shader_ex(&k_lighting_perpixel_frag, SDL_GPU_SHADERSTAGE_FRAGMENT, 6, 1, 1);
    for (int z = 0; z <= (H.depth != NULL); z++)
        for (int m = -1; m < 4; m++)
            H.variants[H.samples].s6_pipe[z][m + 1] = make_stage6_pipeline(s6vs, s6fs, blend_state(m), z != 0, m == -1);
    for (int z=0; z<=(H.depth!=NULL); ++z)
        H.variants[H.samples].water[z]=make_stage6_pipeline(s6vs,s6fs,image_blend_state(),z!=0,false);
    if (H.depth) {
        SDL_GPUShader *fs = make_shader_ex(&k_lighting_traced_frag, SDL_GPU_SHADERSTAGE_FRAGMENT, 5, 1, 1);
        H.variants[H.samples].traced_world = make_stage6_pipeline(s6vs, fs, blend_state(-1), true, true);
        if (!SDL_strcmp(SDL_GetGPUDeviceDriver(H.dev), "vulkan")) {
            SDL_GPUShader *depth = make_shader(&k_opaque_depth_frag, SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 0);
            SDL_GPUColorTargetBlendState z = blend_state(-1);
            z.enable_color_write_mask = true;
            z.color_write_mask = 0;
            H.variants[H.samples].opaque_depth = make_stage6_pipeline(s6vs, depth, z, true, true);
            H.variants[H.samples].traced_visible = make_stage6_pipeline(s6vs, fs, blend_state(-1), true, false);
            SDL_ReleaseGPUShader(H.dev, depth);
            SDL_GPUShader *lit = make_shader_ex(&k_lighting_reflect_frag, SDL_GPU_SHADERSTAGE_FRAGMENT, 5, 1, 1);
            if (lit) {
                H.variants[H.samples].reflect_visible = make_stage6_pipeline(s6vs, lit, blend_state(-1), true, false);
                H.variants[H.samples].reflect_world = make_stage6_pipeline(s6vs, lit, blend_state(-1), true, true);
                SDL_ReleaseGPUShader(H.dev, lit);
            }
        }
        SDL_ReleaseGPUShader(H.dev, fs);
    }
    SDL_ReleaseGPUShader(H.dev, s6vs);
    SDL_ReleaseGPUShader(H.dev, s6fs);
}

static void init_lighting(void) {
    SDL_GPUTextureCreateInfo sdi = {
        .type = SDL_GPU_TEXTURETYPE_2D,
        .format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
        .usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width = 2048, .height = 2048,
        .layer_count_or_depth = 1, .num_levels = 1,
        .sample_count = SDL_GPU_SAMPLECOUNT_1};
    H.shadow_depth = SDL_CreateGPUTexture(H.dev, &sdi);
    sdi.width = 3 * STAGE6_FACE_SIZE;
    sdi.height = 2 * STAGE6_FACE_SIZE * STAGE6_ROOM_SHADOWS;
    H.room_depth = SDL_CreateGPUTexture(H.dev, &sdi);
    sdi.width = sdi.height = 2048;
    sdi.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    sdi.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    H.surface_map = SDL_CreateGPUTexture(H.dev, &sdi);
    uint32_t lbytes = (uint32_t)offsetof(Stage6FrameState, cell_count);
    SDL_GPUBufferCreateInfo lbi = {
        .usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, .size = lbytes};
    H.light_ssbo = SDL_CreateGPUBuffer(H.dev, &lbi);
    SDL_GPUTransferBufferCreateInfo lti = {
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = lbytes};
    H.light_tb = SDL_CreateGPUTransferBuffer(H.dev, &lti);
    if (!H.light_ssbo || !H.light_tb || !H.shadow_depth || !H.room_depth) fatal("lighting resources: %s", SDL_GetError());
    init_lighting_pipelines();
    H.shadow_pipe = make_shadow_pipeline(SHADOW_DEPTH);
    if (H.surface_map) H.flux_pipe = make_shadow_pipeline(SHADOW_FLUX);
    // Retain PSX page coordinates in the uniforms, rasterize two
    // samples per axis for the projected ray and its target surface.
    sdi.width = 2 * 384;
    sdi.height = 2 * 240;
    bool have_receivers = SDL_GPUTextureSupportsFormat(H.dev, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
        SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER);
    for (int i = 0; i < 2 && have_receivers; ++i) {
        sdi.format = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
        sdi.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        H.receivers[i].color = SDL_CreateGPUTexture(H.dev, &sdi);
        sdi.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        H.receivers[i].scene = SDL_CreateGPUTexture(H.dev, &sdi);
        sdi.format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
        sdi.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
        H.receivers[i].depth = SDL_CreateGPUTexture(H.dev, &sdi);
        have_receivers = H.receivers[i].color && H.receivers[i].depth && H.receivers[i].scene;
    }
    if (have_receivers) {
        H.receiver_pipe = make_shadow_pipeline(RECEIVER);
        if (SDL_GPUTextureSupportsFormat(H.dev, SDL_GPU_TEXTUREFORMAT_R8_UNORM, SDL_GPU_TEXTURETYPE_2D,
                SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER)) {
            sdi.width = 3 * 384;
            sdi.height = 3 * 240;
            sdi.format = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
            sdi.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
            for (int i = 0; i < 2; ++i)
                H.receivers[i].coverage = SDL_CreateGPUTexture(H.dev, &sdi);
            if (H.receivers[0].coverage && H.receivers[1].coverage)
                H.coverage_pipe = make_shadow_pipeline(COVERAGE);
        }
        if (!H.coverage_pipe)
            LOGW("render", "Viewmodel coverage unavailable for screen reflections");
    } else LOGW("render", "Screen reflections unavailable, keeping material highlights");
    H.shadow_clear = true;
    LOGI("render", "Stage 6 per-pixel lighting + 2048x2048 shadow map pipeline ready (active=%d)",
         (int)g_modern_lighting);
}

static bool shadow_caster(const DrawCmd *d) {
    return !d->image && d->layer == LAYER_WORLD_3D && d->blend == -1 && d->pass != 2u;
}

/* Cull batches conservatively. A face can be touched only if the
 * furthest forward corner reaches the nearest transverse extent in
 * both other axes. A triangle spanning a cube seam goes to both. */
static unsigned cube_faces(const DrawCmd *d, const Stage6GpuLight *l, const float axis[3][4]) {
    if (!shadow_caster(d)) return 0;
    float lo[3] = {1e30f,1e30f,1e30f}, hi[3] = {-1e30f,-1e30f,-1e30f};
    for (uint32_t j = d->first; j < d->first + d->count; ++j) {
        const float *v = H.verts[j].view_pos;
        float dx = v[0] - l->pos[0], dy = v[1] - l->pos[1], dz = v[2] - l->pos[2];
        for (int k = 0; k < 3; ++k) {
            float x = dx*axis[k][0] + dy*axis[k][1] + dz*axis[k][2];
            if (x < lo[k]) lo[k] = x;
            if (x > hi[k]) hi[k] = x;
        }
    }
    float near_axis[3];
    for (int k = 0; k < 3; ++k) {
        near_axis[k] = fmaxf(0, fmaxf(lo[k], -hi[k]));
        if (near_axis[k] > l->radius) return 0;
    }
    unsigned faces = 0;
    for (int k = 0; k < 3; ++k) {
        float edge = fmaxf(near_axis[(k+1)%3], near_axis[(k+2)%3]);
        if (hi[k] >= edge) faces |= 1u << (2*k);
        if (-lo[k] >= edge) faces |= 2u << (2*k);
    }
    return faces;
}

static float panel_dot(const float a[3], const float b[3]) {
    return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
}

static void panel_cross(float out[3], const float a[3], const float b[3]) {
    for (int i=0; i<3; ++i) {
        int j=(i+1)%3, k=(i+2)%3;
        out[i]=a[j]*b[k]-a[k]*b[j];
    }
}

static float panel_unit(float a[3]) {
    float n=sqrtf(panel_dot(a,a));
    if (n>1e-6f) for (int j=0; j<3; ++j) a[j]/=n;
    return n;
}

/* Static emitters survive a long look away. Only repeated observations
 * in the same world location qualify. Transient patches expire quickly
 * and a dark observation can turn an existing lamp off. */
static void remember_panel(const PanelLight *p,const PanelImage *image,uint32_t mount,bool bright) {
    PanelRecord *match=NULL, *victim=NULL;
    float best=6*6;
    for (int i=0; i<PANEL_CACHE; ++i) {
        PanelRecord *r=H.panels+i;
        if (!r->confirmations) {
            if (!victim || victim->confirmations) victim=r;
            continue;
        }
        if (mount && r->mount==mount) { match=r; break; }
        float d[3];
        for (int j=0; j<3; ++j) d[j]=p->center[j]-r->light.center[j];
        // A live draw may use only a subrectangle of the MAP texture.
        // Ignore its moving bright centroid if it lies on the same
        // mounted display. Do not suppress nearby parallel walls.
        if (!mount && r->mount && r->image.rect[2]<0 && r->seen==g_gpu_flip_counter) {
            const PanelLight *q=&r->light;
            float normal[3],other[3];
            panel_cross(normal,q->tangent,q->bitangent);
            if (fabsf(panel_dot(d,normal))<2.5f &&
                fabsf(panel_dot(d,q->tangent))<1.2f*q->half_width &&
                fabsf(panel_dot(d,q->bitangent))<1.2f*q->half_height) {
                panel_cross(other,p->tangent,p->bitangent);
                if (fabsf(panel_dot(normal,other))>0.97f) return;
            }
        }
        float d2=panel_dot(d,d);
        if (d2<best) { best=d2; match=r; }
        if (!r->level && (!victim || (victim->confirmations && r->seen<victim->seen)))
            victim=r;
    }
    if (match) {
        if (match->seen==g_gpu_flip_counter || (match->mount && !mount)) return;
        match->seen=g_gpu_flip_counter;
        if (mount) {
            match->mount=mount;
            match->light=*p;
            match->image=*image;
            match->confirmations=8;
            return;
        }
        if (best<2.25f) {
            if (match->confirmations<8) ++match->confirmations;
        } else {
            // Moving luminous geometry must not leave a permanent trail.
            match->confirmations=1;
            memcpy(match->light.center,p->center,sizeof p->center);
        }
        for (int j=0;j<3;++j) {
            float *v=match->light.rgb+j;
            *v+=0.24f*(p->rgb[j]-*v);
        }
    } else if (bright && victim && (!victim->confirmations || victim->seen!=g_gpu_flip_counter)) {
        *victim=(PanelRecord){.light=*p,.mount=mount,.seen=g_gpu_flip_counter,
            .first_seen=g_gpu_flip_counter,.confirmations=mount ? 8 : 1};
        if (image) victim->image=*image;
    }
}

/* Find the luminous patch in the original texture, never in the
 * post-lit framebuffer. Interpolate the same UV point even when the
 * panel is clipped or split into many triangles by the guest. */
static void track_panel(const HwVertex *v, const PanelSeed *seed, int reverse) {
    if (v->view_pos[3] < 0.5f || v[1].view_pos[3] < 0.5f || v[2].view_pos[3] < 0.5f) return;
    float du = seed->u - v->u, dv = seed->v - v->v;
    float ax = v[1].u - v->u, ay = v[1].v - v->v;
    float bx = v[2].u - v->u, by = v[2].v - v->v;
    float det = ax*by - ay*bx;
    if (fabsf(det) < (reverse<0 ? 0.1f : 1e-6f)) return;
    float a = (du*by - dv*bx)/det, b = (dv*ax - du*ay)/det;
    if (a < -0.002f || b < -0.002f || a+b > 1.002f) return;
    const Stage6FrameState *s = stage6_get_frame();
    float scale = s->world_to_gte_scale;
    float col[3] = {0}, pos[3] = {0};
    float weights[3] = {1-a-b,a,b};
    for (int i = 0; i < 3; ++i) {
        col[0] += weights[i]*v[i].r;
        col[1] += weights[i]*v[i].g;
        col[2] += weights[i]*v[i].b;
        for (int j = 0; j < 3; ++j) pos[j] += weights[i]*v[i].view_pos[j];
    }
    float peak = 0;
    for (int j = 0; j < 3; ++j) {
        col[j] *= seed->rgb[j] / 128.0f;
        peak = fmaxf(peak,col[j]);
    }
    if (reverse<0 && (pos[2] < scale || pos[2] > 4*s->fog_start)) return;
    float e1[3], e2[3];
    for (int j = 0; j < 3; ++j) {
        e1[j] = v[1].view_pos[j] - v->view_pos[j];
        e2[j] = v[2].view_pos[j] - v->view_pos[j];
    }
    // Derivatives of the world position with respect to the original
    // texel coordinates. The two axes remain attached to the fixture.
    PanelLight panel={0};
    // Paletted displays pass a stricter spatial test, but their peak is
    // lower even in a powered state. Still honour baked vertex dimming.
    // Thin white strips are sometimes coloured entirely by the baked
    // vertex light. A strong tint lowers the peak just like a dim CRT
    // palette. Do not infer an emitter from the tint alone.
    float low=fminf(col[0],fminf(col[1],col[2]));
    bool tinted=peak>0 && low<0.63f*peak;
    float knee=seed->screen ? 0.205f : (seed->accent || tinted) ? 0.39f : 0.62f;
    bool lit=peak>=knee+(seed->screen ? 0.015f : 0.07f);
    float emission=fminf(1, fmaxf(0,(peak-knee)*((seed->accent || tinted) ? 4.25f : 2.65f)));
    if (seed->screen) emission*=sqrtf(seed->power);
    for (int j=0; j<3; ++j) {
        const float *row=s->view_to_world[j];
        panel.center[j]=reverse<0 ? row[3]+panel_dot(row,pos) : pos[j];
        float da=reverse<0 ? panel_dot(row,e1) : e1[j];
        float db=reverse<0 ? panel_dot(row,e2) : e2[j];
        panel.tangent[j]=(da*by-db*ay)/det;
        panel.bitangent[j]=(db*ax-da*bx)/det;
        panel.rgb[j]=col[j]*emission;
    }
    float wu=panel_unit(panel.tangent);
    float skew=panel_dot(panel.tangent,panel.bitangent);
    for (int j=0; j<3; ++j) panel.bitangent[j]-=panel.tangent[j]*skew;
    float wv=panel_unit(panel.bitangent);
    float area=seed->texels;
    // Scan lines and text have gaps inside one luminous face. Fit the
    // footprint rather than projecting just the lit pixels as a dot.
    // Limit expansion for split displays or separated indicator lights.
    if (seed->accent || tinted) {
        float rectangle=12*sqrtf(fmaxf(0,seed->variance_u*seed->variance_v));
        area=fmaxf(area,fminf(2.8f*area,0.78f*rectangle));
    }
    panel.size=sqrtf(area*wu*wv);
    if (panel.size<7 || panel.size>380) return;
    float floor_var=reverse<0 ? 0.08f : 1e-6f;
    float aspect=wu*sqrtf(fmaxf(floor_var,seed->variance_u)) /
                 (wv*sqrtf(fmaxf(floor_var,seed->variance_v)));
    // A single row of bright texels can occupy the full length of
    // a housing. Keep its actual aspect in the rectangle projection.
    float stretch=sqrtf(fminf(28,fmaxf(1.0f/28,aspect)));
    panel.half_width=panel.size*0.5f*stretch;
    panel.half_height=panel.size*0.5f/stretch;
    float dir[3], from_eye[3];
    panel_cross(dir,panel.tangent,panel.bitangent);
    for (int j=0; j<3; ++j)
        from_eye[j]=panel.center[j]-s->view_to_world[j][3];
    bool flip=reverse<0 ? panel_dot(dir,from_eye)>0 : ((det<0)!=reverse);
    if (flip) for (int j=0; j<3; ++j) panel.bitangent[j]=-panel.bitangent[j];
    panel.weight=1;
    if (reverse<0) remember_panel(&panel,NULL,0,lit);
    else if (lit && H.static_count<SDL_arraysize(H.static_lamps)) {
        unsigned i=H.static_count++;
        H.static_lamps[i]=panel;
        H.static_id[i]=seed->mount;
        PanelImage *im=H.static_image+i;
        im->rect[0]=seed->u; im->rect[1]=seed->v;
        im->rect[2]=panel.half_width/wu*(seed->screen ? -1 : 1);
        im->rect[3]=panel.half_height/wv*(flip ? -1 : 1);
        memcpy(im->texel,seed->tile,sizeof im->texel);
    }
}

/* Transform the two orthogonal unit axes to aspect-corrected view
 * space. Set their handedness once on the observed face in world space.
 * A later view from behind must not turn a lamp through the wall. */
static void panel_to_view(PanelLight *light, const Stage6FrameState *s, const PanelLight *p) {
    for (int j=0; j<3; ++j) {
        const float *r=g_camera.view[j];
        float k=j==1 ? s->metric_y : 1;
        light->center[j]=r[3]+panel_dot(r,p->center);
        light->tangent[j]=k*panel_dot(r,p->tangent);
        light->bitangent[j]=k*panel_dot(r,p->bitangent);
    }
    panel_unit(light->tangent);
    float skew=panel_dot(light->tangent,light->bitangent);
    for (int j=0; j<3; ++j) light->bitangent[j]-=skew*light->tangent[j];
    panel_unit(light->bitangent);
    light->size=p->size*s->world_to_gte_scale;
    light->half_width=p->half_width*s->world_to_gte_scale;
    light->half_height=p->half_height*s->world_to_gte_scale;
}

static bool trace_triangle(RayFace *dst, const HwVertex *v, const PanelSeed *seed, const Stage6FrameState *s) {
    RayFace f;
    uint32_t rect=v->info[3];
    int u0=rect&255, v0=(rect>>8)&255;
    int w=((rect>>16)&255)-u0+1, h=(rect>>24)-v0+1;
    if (w<=0 || h<=0) return false;
    float *out[3]={f.a,f.ab,f.ac};
    for (int i=0;i<3;++i) {
        if (v[i].view_pos[3]<0.5f) return false;
        for (int j=0;j<3;++j) {
            const float *row=s->view_to_world[j];
            out[i][j]=row[3]+panel_dot(row,v[i].view_pos);
            if (i) out[i][j]-=f.a[j];
        }
        // RGB in the mantissa range of an exact 24-bit integer.
        out[i][3]=(float)(v[i].r | (v[i].g<<8) | (v[i].b<<16));
        f.uv[i][0]=(v[i].u-u0)/w;
        f.uv[i][1]=(v[i].v-v0)/h;
    }
    memcpy(f.cut,seed->cut,sizeof f.cut);
    f.mask[0]=f.mask[1]=0;
    for (unsigned j=0;j<64;++j)
        if ((seed->tile[j]>>24)>114) f.mask[j>>5]|=1u<<(j&31);
    memcpy(f.texel,seed->tile,sizeof f.texel);
    *dst=f;
    return true;
}

// A beam can be a strip of additive world triangles rather than an
// entry in the sprite pool. Keep their PGXP endpoints and the actual
// animated texels. Never duplicate a flat view-aligned billboard, an
// opaque pass, a projected HUD line or a first-person weapon.
static unsigned trace_strips(RayFace *out, unsigned room, int page, const Stage6FrameState *s) {
    unsigned used=0;
    for (uint32_t i=0;i<H.ndraws && used<room;i++) {
        const DrawCmd *d=H.draws+i;
        if (d->layer!=LAYER_TRANSPARENT_3D || !d->cached || d->pass!=2 ||
            (d->blend!=1 && d->blend!=3) || d->sx/384!=page || d->sy>=240) continue;
        const HwVertex *v=H.verts+d->first;
        for (uint32_t j=0;j+2<d->count && used<room;j+=3,v+=3) {
            if (fabsf(v->view_pos[2]-v[1].view_pos[2])<0.5f &&
                fabsf(v->view_pos[2]-v[2].view_pos[2])<0.5f) continue;
            const PanelSeed *seed=texcache_panel((uint16_t)v->info[0],(uint16_t)v->info[1],v->info[3],d->cached);
            if (!seed || !trace_triangle(out+used,v,seed,s)) continue;
            out[used].mask[0]=(unsigned)d->blend;
            out[used].mask[1]=2;
            ++used;
        }
    }
    return used;
}

// Submit live geometry only when requested by the scene adapter.
static void particle_geometry(struct EffectLights *fx) {
    for (unsigned i=0;i<H.ndraws;i++) {
        const DrawCmd *d=H.draws+i;
        if (d->layer!=LAYER_TRANSPARENT_3D || d->pass!=2 || d->blend!=1) continue;
        const HwVertex *v=H.verts+d->first;
        for (unsigned j=0;j+2<d->count;j+=3,v+=3)
            ar_particle_triangle(fx,v->info[0],v->info[1],v->view_pos,
                                 v[1].view_pos,v[2].view_pos,v->r);
    }
}

// Match FaceBlock in room_mesh.glsl. Most probes reject the face
// without touching UV2, coverage or colour. Keep adjacent triangles
// adjacent in GPU cache, including in the live object tree.
// Keep a 4 KiB run of intersection data together before the masks.
enum { BLOCK_FACES=64, HOT_BYTES=64 };
_Static_assert(offsetof(RayFace,uv[2])==HOT_BYTES && RAY_LIMIT%BLOCK_FACES==0 &&
               SECTION_LIMIT%BLOCK_FACES==0, "GPU face block layout");

static uint32_t upload_size(size_t bytes,size_t header) {
    size_t block=BLOCK_FACES*sizeof(RayFace);
    return (uint32_t)(header+((bytes-header+block-1)/block)*block);
}

static void upload_faces(void *out,const void *src,size_t bytes,size_t header) {
    memcpy(out,src,header);
    uint8_t *dst=(uint8_t*)out+header;
    const uint8_t *in=(const uint8_t*)src+header;
    size_t left=(bytes-header)/sizeof(RayFace);
    while (left) {
        size_t n=left<BLOCK_FACES ? left : BLOCK_FACES;
        uint8_t *cold=dst+BLOCK_FACES*HOT_BYTES;
        if (n<BLOCK_FACES) {
            memset(dst+n*HOT_BYTES,0,(BLOCK_FACES-n)*HOT_BYTES);
            memset(cold+n*(sizeof(RayFace)-HOT_BYTES),0,(BLOCK_FACES-n)*(sizeof(RayFace)-HOT_BYTES));
        }
        for (size_t j=0;j<n;j++,in+=sizeof(RayFace)) {
            memcpy(dst+j*HOT_BYTES,in,HOT_BYTES);
            memcpy(cold+j*(sizeof(RayFace)-HOT_BYTES),in+HOT_BYTES,sizeof(RayFace)-HOT_BYTES);
        }
        dst+=BLOCK_FACES*sizeof(RayFace);
        left-=n;
    }
}

// Only the positions and the opaque/cutout split enter the hardware
// acceleration structure. Panel shadows additionally read UVs and mask.
// The 64x64 coverage and texels are always refreshed by pack_room.
typedef struct {
    uint8_t face[RAY_LIMIT][offsetof(RayFace,cut)];
    PanelBounds bounds[(RAY_LIMIT+PANEL_GROUP-1)/PANEL_GROUP];
    unsigned count, solid, generation;
    bool shadow;
} CasterPose;

static CasterPose poses[2];

static bool same_casters(int page, unsigned count, unsigned solid) {
    CasterPose *p=poses+page;
    bool same=p->count==count && p->solid==solid && p->generation==H.section_generation;
    for (unsigned i=0;i<count;i++) {
        const RayFace *f=H.tree->face+i;
        if (same && !memcmp(p->face[i],f,sizeof p->face[i])) continue;
        same=false;
        memcpy(p->face[i],f,sizeof p->face[i]);
    }
    p->count=count;
    p->solid=solid;
    p->generation=H.section_generation;
    if (!same) {
        p->shadow=false;
        for (unsigned i=0;i<count;i+=PANEL_GROUP)
            panel_bounds(&p->bounds[i/PANEL_GROUP],H.tree->face+i,
                         count-i<PANEL_GROUP ? count-i : PANEL_GROUP);
    }
    return same;
}

typedef struct {
    int page;
    uint64_t previous;
    unsigned nodes, layer_nodes, extra, retained;
    size_t bytes;
    void *mapped;
} RoomBatch;

static void pack_room(const RoomBatch *batch) {
    unsigned nodes=batch->nodes, layer_nodes=batch->layer_nodes;
    size_t bytes=batch->bytes;
    void *p=batch->mapped;
    // Faces have a fixed shader offset, but both node trees are packed
    // contiguously from zero. Never stage the unused tail of 8192 nodes.
    const uint32_t first=offsetof(RayTree,face);
    const uint32_t used=(nodes+layer_nodes)*sizeof(RayNode);
    memcpy(p,H.tree->node,used);
    upload_faces((uint8_t*)p+first,H.tree->face,bytes-first,0);
}

// No GPU calls here. During receiver recording the game and its texture
// cache are read-only. Only this job owns the dynamic material cache,
// RayTree and the mapped range until the matching wait on this page.
static void build_room(RoomBatch *batch) {
    int page=batch->page;
    TraceView *view=&H.receivers[page].view;
    const Stage6FrameState *s=stage6_get_frame();
    view->options[0]=0;
    // Keep off-screen casters for the raster light atlas even when
    // tracing is disabled. Neither ray pass runs in that mode.
    bool shadows=g_dynamic_shadows && !g_disable_room_shadows && H.receivers[page].panels.count>0;
    bool air=g_effects.volumetric_lighting>0;
    bool trace=g_ray_tracing || air;
    H.receivers[page].light_count=0;
    if (!g_contrast_lighting || g_disable_room_relight || !(trace || shadows)) return;
    memcpy(H.receivers[page].path_view,g_camera.view,sizeof H.receivers[page].path_view);
    H.receivers[page].section_generation=H.section_generation;
    if (air) {
        AirField *medium=&H.receivers[page].medium;
        *medium=(AirField){0};
        ar_air_frame(medium,g_effects.volumetric_fog);
    }
    if (trace) {
        H.receivers[page].light_count=s->light_count;
        for (unsigned i=0;i<s->light_count;i++) {
            const Stage6GpuLight *l=&s->lights[i];
            PathLight *dst=&H.receivers[page].source[i];
            if (air) H.receivers[page].light_flags[i]=l->flags;
            bool beam=(l->flags&STAGE6_LIGHT_SPOT)!=0;
            for (int j=0;j<3;j++) {
                const float *row=s->view_to_world[j];
                dst->pos[j]=row[3]+panel_dot(row,l->pos);
                dst->axis[j]=panel_dot(row,l->dir);
                dst->rgb[j]=l->color[j]*l->intensity;
            }
            if (beam) panel_unit(dst->axis);
            dst->pos[3]=l->radius/s->world_to_gte_scale;
            dst->axis[3]=(beam || (l->flags&STAGE6_LIGHT_RECESS)) ? l->cos_outer :
                         (l->flags&STAGE6_LIGHT_SEGMENT) ? -1 : 0;
            dst->rgb[3]=l->cos_inner;
        }
    }
    memcpy(view->world,s->view_to_world,sizeof view->world);
    float eye[3];
    for (int j=0;j<3;++j) {
        eye[j]=view->world[j][3]+s->eye_z*view->world[j][2];
        view->grid[j]=(roundf(eye[j]/128)-(j==1 ? 4 : 7))*128;
    }
    view->grid[3]=128;
    if (g_path_tracing && H.section) view->grid[0]=0;
    view->options[1]=s->eye_z;
    if (!H.tree) H.tree=calloc(1,sizeof(RayTree));
    if (!H.tree) return;
    unsigned nodes=0,retained=0,extra=0,layer_nodes=0;
    size_t bytes=0;
    if (g_path_tracing && H.section) {
        DynamicStats live;
        nodes=ar_dynamic_scene_build(H.tree,eye,H.section_generation,&live,g_rt_hardware);
        if (g_rt_hardware) {
            rq.moving[page]=group_solid(H.tree->face,live.total);
            if (live.total && same_casters(page,live.total,rq.moving[page]) &&
                rq.scene[page]!=rq.section)
                batch->previous=rq.scene[page];
            rq.scene[page]=rq.section;
        }
        unsigned room=RAY_LIMIT-live.total;
        unsigned reserved=H.section_stats.translucent+256u+64u; // guest sprites and lines
        unsigned strips=room>reserved && !g_disable_traced_reflections &&
                        !(g_disable_dynamic_rear & (16u|128u)) ?
            trace_strips(H.tree->face+live.total,room-reserved,page,s) : 0;
        LayerStats layer=section_layers(H.tree,nodes,live.total,H.section_stats.translucent,strips,
                                        g_effects.particle_lighting ? stage6_smoke_rgb : NULL);
        extra=layer.glass+layer.sprites+strips+layer.sparks;
        if (g_trace_lighting && layer.sparks)
            LOGI("sparks","%u %u",(unsigned)g_gpu_flip_counter,layer.sparks);
        if (g_trace_lighting && strips)
            LOGI("strips","%u %u",(unsigned)g_gpu_flip_counter,strips);
        // The extra tree is excluded from solid shadow and AO tests.
        layer_nodes=layer.nodes;
        memcpy(H.receivers[page].travel,live.travel,sizeof live.travel);
        view->grid[1]=(float)live.total;
        if (nodes || extra) bytes=offsetof(RayTree,face)+(live.total+extra)*sizeof(RayFace);
        if (g_trace_lighting)
            LOGI("layers","%u %u %u %u %u",(unsigned)g_gpu_flip_counter,
                 layer.glass,layer.sprites,layer.nodes,live.morphs);
        if (g_trace_lighting)
            LOGI("moving","%u %u %u %u %u %u",(unsigned)g_gpu_flip_counter,live.actors,
                 live.doors,live.props,live.skipped,live.total);
    } else {
        ray_scene_begin(s->epoch,g_gpu_flip_counter,eye);
        if (ar_supported() && H.section_id==ar_section())
            ar_section_local_doors(eye,H.section_generation);
        for (uint32_t i=0;i<H.ndraws;++i) {
            const DrawCmd *d=H.draws+i;
            if (!d->cached || !shadow_caster(d) || d->sx/384!=page || d->sy>=240) continue;
            const HwVertex *v=H.verts+d->first;
            for (uint32_t j=0;j+2<d->count;j+=3,v+=3) {
                if ((v->info[0]>>16)&(2u|4u|1024u|2048u|4096u)) continue;
                const PanelSeed *seed=texcache_panel((uint16_t)v->info[0],(uint16_t)v->info[1],v->info[3],d->cached);
                RayFace f;
                if (seed && trace_triangle(&f,v,seed,s)) ray_scene_add(&f);
            }
        }
        bytes=ray_scene_build(H.tree,&nodes,&retained);
    }
    batch->nodes=nodes;
    batch->layer_nodes=layer_nodes;
    batch->extra=extra;
    batch->retained=retained;
    batch->bytes=bytes;
    if (bytes && batch->mapped) pack_room(batch);
}

static void *map_room(int page) {
    if (!H.receivers[page].tree) {
        SDL_GPUBufferCreateInfo bs={.usage=SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ,.size=sizeof(RayTree)};
        H.receivers[page].tree=SDL_CreateGPUBuffer(H.dev,&bs);
    }
    if (!H.ray_tb) {
        SDL_GPUTransferBufferCreateInfo ts={.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,.size=sizeof(RayTree)};
        H.ray_tb=SDL_CreateGPUTransferBuffer(H.dev,&ts);
    }
    if (!H.ray_tb || !H.receivers[page].tree) return NULL;
    return SDL_MapGPUTransferBuffer(H.dev,H.ray_tb,true);
}

static struct {
    SDL_Thread *thread;
    SDL_Semaphore *start, *done;
    bool stop, tried;
    RoomBatch batch;
} mesh;

static int SDLCALL mesh_worker(void *unused) {
    (void)unused;
    for (;;) {
        SDL_WaitSemaphore(mesh.start);
        if (mesh.stop) return 0;
        build_room(&mesh.batch);
        SDL_SignalSemaphore(mesh.done);
    }
}

static void mesh_shutdown(void) {
    if (mesh.thread) {
        mesh.stop=true;
        SDL_SignalSemaphore(mesh.start);
        SDL_WaitThread(mesh.thread,NULL);
    }
    if (mesh.start) SDL_DestroySemaphore(mesh.start);
    if (mesh.done) SDL_DestroySemaphore(mesh.done);
    memset(&mesh,0,sizeof mesh);
}

// Avoid waking another core for small batches. There is only one job
// per receiver pass and none queued across frames or section changes.
static bool prepare_mesh(int page) {
    if (!g_rt_hardware || !g_path_tracing || !g_ray_tracing || !H.section ||
        !g_contrast_lighting || g_disable_room_relight || g_trace_lighting || H.ndraws<512) return false;
    if (!mesh.tried) {
        mesh.start=SDL_CreateSemaphore(0);
        mesh.done=SDL_CreateSemaphore(0);
        if (mesh.start && mesh.done)
            mesh.thread=SDL_CreateThread(mesh_worker,"Live mesh",NULL);
        mesh.tried=true;
    }
    if (!mesh.thread) return false;
    mesh.batch=(RoomBatch){.page=page,.mapped=map_room(page)};
    return mesh.batch.mapped!=NULL;
}

static void collect_room(int page, bool prepared) {
    RoomBatch batch={.page=page};
    if (prepared) {
        SDL_WaitSemaphore(mesh.done);
        batch=mesh.batch;
        if (!batch.bytes) {
            SDL_UnmapGPUTransferBuffer(H.dev,H.ray_tb);
            return;
        }
    } else {
        build_room(&batch);
        if (!batch.bytes) return;
        batch.mapped=map_room(page);
        if (!batch.mapped) return;
        pack_room(&batch);
    }
    TraceView *view=&H.receivers[page].view;
    unsigned nodes=batch.nodes, extra=batch.extra, layer_nodes=batch.layer_nodes;
    size_t bytes=batch.bytes;
    const uint32_t first=offsetof(RayTree,face);
    const uint32_t used=(nodes+layer_nodes)*sizeof(RayNode);
    SDL_UnmapGPUTransferBuffer(H.dev,H.ray_tb);
    SDL_GPUCopyPass *cp=SDL_BeginGPUCopyPass(H.cmd);
    SDL_GPUTransferBufferLocation src={H.ray_tb,0};
    SDL_GPUBufferRegion dst={H.receivers[page].tree,0,used};
    if (used) SDL_UploadToGPUBuffer(cp,&src,&dst,true);
    src.offset=dst.offset=first;
    dst.size=upload_size(bytes-first,0);
    // Cycle only the first write, keeping nodes and faces on the same backing.
    SDL_UploadToGPUBuffer(cp,&src,&dst,!used);
    SDL_EndGPUCopyPass(cp);
    // rq_layer retains the most recent TLAS per page and all in-flight
    // references. Never borrow the address from the other page.
    if (batch.previous) rq.scene[page]=batch.previous;
    else if (g_rt_hardware && g_path_tracing && H.section && nodes)
        rq.motion(H.tree->face,(uint32_t)view->grid[1],&rq.scene[page],page,rq.moving[page]);
    view->options[0]=(float)nodes;
    if (extra) view->grid[0]=(float)layer_nodes;
    H.receivers[page].ray_vertices=3*((uint32_t)((bytes - offsetof(RayTree,face))/sizeof(RayFace))-extra);
    if (g_trace_lighting)
        LOGI("rays","%u %u %u %u", (unsigned)g_gpu_flip_counter,
             (unsigned)((bytes - offsetof(RayTree,face))/sizeof(RayFace)),batch.retained,nodes);
}

static void section_emitter(const RayFace *face, const PanelSeed *seed, int reverse) {
    HwVertex v[3]={0};
    const float *p[]={face->a,face->ab,face->ac};
    for (int k=0;k<3;k++) {
        for (int j=0;j<3;j++) v[k].view_pos[j]=face->a[j]+(k ? p[k][j] : 0);
        v[k].view_pos[3]=1;
        unsigned c=(unsigned)p[k][3];
        v[k].r=c&255; v[k].g=(c>>8)&255; v[k].b=c>>16;
        v[k].u=face->uv[k][0]; v[k].v=face->uv[k][1];
    }
    track_panel(v,seed,reverse);
}

// One immutable upload per MAP, never per draw or camera turn. Use
// the small room renderer while a level is loading or unavailable.
static void prepare_section(const Stage6FrameState *s) {
    bool usa=ar_supported();
    bool want=g_path_tracing && usa;
    uint32_t map=want ? ar_map() : 0;
    // The local door mesh shares the material cache even without PT.
    uint32_t id=usa ? ar_section() : 0;
    uint32_t atlas=usa ? ar_atlas() : 0;
    if (H.map==map && H.section_id==id && H.atlas==atlas && H.section_epoch==s->epoch &&
        (H.section || !want || g_gpu_flip_counter<H.retry_frame)) return;
    if (H.section) {
        // Invalidate the view immediately, including while a MAP is
        // unavailable. Storage can be reused on this same GPU queue.
        H.section=NULL;
        memset(H.panels,0,sizeof H.panels);
    }
    H.atlas=atlas;
    H.section_epoch=s->epoch;
    ++H.section_generation;
    H.warm=(ModelCursor){0};
    H.map=map;
    H.section_id=id;
    H.static_count=0;
    H.paint_retry=false;
    H.air.count=H.direct_count=H.path_count=H.probe_phase=0;
    ray_scene_reset();
    H.retry_frame=g_gpu_flip_counter+60;
    if (!want) {
        if (usa) ar_section_raster_lamps();
        return;
    }
    uint64_t start=SDL_GetTicksNS();
    SectionStats *st=&H.section_stats;
    SectionTree *tree=ar_section_rebuild(&H.section_scratch,st,section_emitter,g_rt_hardware);
    if (!tree) {
        if (g_trace_lighting) LOGI("path","section %x unavailable, using local rays",id);
        return;
    }
    uint64_t mapped=H.cfg.trace_perf ? SDL_GetTicksNS() : 0;
    SDL_GPUTransferBufferCreateInfo info={.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,.size=upload_size(st->bytes,offsetof(SectionTree,face))};
    // Keep one staging allocation. Cycle only when the last upload
    // is still in flight. Smaller maps reuse the larger buffer.
    if (info.size>H.section_transfer_capacity) {
        SDL_GPUTransferBufferCreateInfo reserve=info;
        if (g_rt_hardware && reserve.size < 12u*1024*1024) reserve.size=12u*1024*1024;
        SDL_GPUTransferBuffer *next=SDL_CreateGPUTransferBuffer(H.dev,&reserve);
        if (!next && reserve.size!=info.size) {
            reserve=info;
            next=SDL_CreateGPUTransferBuffer(H.dev,&reserve);
        }
        if (next) {
            if (H.section_transfer) SDL_ReleaseGPUTransferBuffer(H.dev,H.section_transfer);
            H.section_transfer=next;
            H.section_transfer_capacity=reserve.size;
        }
    }
    SDL_GPUTransferBuffer *tb=info.size<=H.section_transfer_capacity ? H.section_transfer : NULL;
    void *data=tb ? SDL_MapGPUTransferBuffer(H.dev,tb,true) : NULL;
    if (data) {
        uint64_t staging=H.cfg.trace_perf ? SDL_GetTicksNS() : 0;
        if (g_rt_hardware) {
            rq.solid=group_solid(tree->face,st->faces);
            rq.section=rq.build(tree->face,st->faces,rq.solid);
            rq.scene[0]=rq.scene[1]=rq.section;
            rq.moving[0]=rq.moving[1]=0;
        }
        uint64_t indexed=H.cfg.trace_perf ? SDL_GetTicksNS() : 0;
        // Preserve the shader ABI but skip the unused two MiB CPU
        // node array on Ray Query. Keep the empty root initialized.
        const uint32_t header=offsetof(SectionTree,face);
        const uint32_t prefix=g_rt_hardware ? offsetof(SectionTree,node)+sizeof(RayNode) : header;
        memcpy(data,tree,prefix);
        upload_faces((uint8_t*)data+header,tree->face,st->bytes-header,0);
        SDL_UnmapGPUTransferBuffer(H.dev,tb);
        // Releasing the small title MAP left a hole on the Vulkan page
        // shared with long-lived render targets. SDL then relocated that
        // entire page in a gameplay present. Reserve the bounded section
        // capacity once. Upload and traverse only the actual MAP bytes.
        if (info.size>H.section_capacity) {
            uint32_t limit=(uint32_t)(offsetof(SectionTree,face)+SECTION_LIMIT*sizeof(RayFace));
            SDL_GPUBufferCreateInfo bi={.usage=SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ,
                                        .size=SDL_max(info.size,limit)};
            SDL_GPUBuffer *store=SDL_CreateGPUBuffer(H.dev,&bi);
            if (!store && bi.size!=info.size) {
                bi.size=info.size;
                store=SDL_CreateGPUBuffer(H.dev,&bi);
            }
            if (store) {
                if (H.section_storage) SDL_ReleaseGPUBuffer(H.dev,H.section_storage);
                H.section_storage=store;
                H.section_capacity=bi.size;
            }
        }
        if (info.size<=H.section_capacity) H.section=H.section_storage;
        if (H.section) {
            SDL_GPUCopyPass *cp=SDL_BeginGPUCopyPass(H.cmd);
            SDL_GPUTransferBufferLocation src={tb,0};
            SDL_GPUBufferRegion dst={H.section,0,g_rt_hardware ? prefix : info.size};
            SDL_UploadToGPUBuffer(cp,&src,&dst,false);
            if (g_rt_hardware) {
                src.offset=dst.offset=header;
                dst.size=info.size-header;
                SDL_UploadToGPUBuffer(cp,&src,&dst,false);
            }
            SDL_EndGPUCopyPass(cp);
            memset(H.panels,0,sizeof H.panels);
            // One inventory per MAP, before per-view light selection. The
            // existing panel trace reports just the active tiles in view space.
            if (g_trace_lighting) for (unsigned i=0;i<H.static_count;i++) {
                const PanelLight *l=&H.static_lamps[i];
                LOGI("fixture","%04x %u %.1f %.1f %.1f %.1f %.1f %.3f %.3f %.3f",
                     id,i,l->center[0],l->center[1],l->center[2],l->half_width,
                     l->half_height,l->rgb[0],l->rgb[1],l->rgb[2]);
            }
            if (H.cfg.trace_perf)
                LOGI("setup", "%04x %llu %llu %llu %llu", id,
                     (unsigned long long)((mapped-start)/1000),
                     (unsigned long long)((staging-mapped)/1000),
                     (unsigned long long)((indexed-staging)/1000),
                     (unsigned long long)((SDL_GetTicksNS()-indexed)/1000));
            LOGI("path","section %04x rooms %u faces %u nodes %u materials %u lamps %u bytes %u setup %.2f ms",
                 id,st->rooms,st->faces,st->nodes,st->materials,H.static_count,info.size,
                 (SDL_GetTicksNS()-start)/1e6);
        }
    }
    if (!H.section) LOGI("path","section allocation failed, using local rays");
}

// The BLAS and coverage stay resident. Change only the colour table
// and the atlas cells that actually advanced since the previous draw.
_Static_assert(sizeof(SectionPaint)==(5462+32768)*16, "MAP shader paint layout");
static void update_section_paint(void) {
    SectionUpdate u;
    const SectionPaint *paint=ar_section_update(&u);
    if (!u.colors && !u.changes && !H.paint_retry) return;
    H.static_count=0;
    ar_section_lights(section_emitter);
    if (!H.paint_transfer) {
        SDL_GPUTransferBufferCreateInfo info={.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,.size=sizeof *paint};
        H.paint_transfer=SDL_CreateGPUTransferBuffer(H.dev,&info);
    }
    SectionPaint *p=H.paint_transfer ? SDL_MapGPUTransferBuffer(H.dev,H.paint_transfer,true) : NULL;
    if (!p) { H.paint_retry=true; return; }
    unsigned bytes=u.colors ? u.vertices*sizeof(uint32_t) : 0;
    if (H.paint_retry) {
        bytes=sizeof *paint;
        u.changes=0;
        H.paint_retry=false;
    }
    if (bytes) memcpy(p,paint,bytes);
    for (unsigned j=0;j<u.changes;++j) {
        unsigned k=u.changed[j];
        memcpy(p->tile[k],paint->tile[k],sizeof p->tile[k]);
    }
    SDL_UnmapGPUTransferBuffer(H.dev,H.paint_transfer);
    SDL_GPUCopyPass *cp=SDL_BeginGPUCopyPass(H.cmd);
    for (unsigned j=0;j<=u.changes;++j) {
        unsigned offset=j ? offsetof(SectionPaint,tile)+u.changed[j-1]*sizeof p->tile[0] : 0;
        unsigned size=j ? sizeof p->tile[0] : bytes;
        if (!size) continue;
        SDL_GPUTransferBufferLocation src={H.paint_transfer,offset};
        SDL_GPUBufferRegion dst={H.section,offset,size};
        SDL_UploadToGPUBuffer(cp,&src,&dst,false);
    }
    SDL_EndGPUCopyPass(cp);
    if (g_trace_lighting) LOGI("paint","%u %u %u",(unsigned)g_gpu_flip_counter,bytes,u.changes);
}

static void collect_panels(int page) {
    PanelUniform *out = &H.receivers[page].panels;
    out->count = 0;
    out->metric_y = stage6_get_frame()->metric_y;
    if (!g_contrast_lighting || g_disable_room_relight)
        return;
    const Stage6FrameState *s = stage6_get_frame();
    out->specular = !g_disable_light_specular && !g_disable_reflections;
    out->eye_z = s->eye_z;
    if (H.panel_epoch!=s->epoch || H.panel_frame>g_gpu_flip_counter) {
        memset(H.panels,0,sizeof H.panels);
        H.panel_epoch=s->epoch;
        H.panel_rooms=0;
    }
    bool advance=H.panel_frame!=g_gpu_flip_counter;
    H.panel_frame=g_gpu_flip_counter;
    uint32_t rooms=stage6_connected_rooms();
    bool opened=(rooms & H.panel_rooms) && (rooms & ~H.panel_rooms);
    if (advance) H.panel_rooms=rooms;
    if (H.section && advance) update_section_paint();
    if (H.section) for (unsigned i=0;i<H.static_count;i++) {
        const PanelLight *p=H.static_lamps+i;
        float delta[3];
        for (int j=0;j<3;j++)
            delta[j]=p->center[j]-s->view_to_world[j][3]-s->eye_z*s->view_to_world[j][2];
        if (panel_dot(delta,delta)<3400*3400 && stage6_light_reachable(p->center))
            remember_panel(p,H.static_image+i,H.static_id[i],true);
    }
    for (uint32_t i = 0; i < H.ndraws; i++) {
        const DrawCmd *d = H.draws+i;
        if (!d->cached || !shadow_caster(d) || d->sx/384 != page) continue;
        const HwVertex *v = H.verts+d->first;
        for (uint32_t j = 0; j+2 < d->count; j+=3, v+=3) {
            if ((v->info[0] >> 16) & (2u|4u|1024u|2048u)) continue;
            // The upload path already classified this exact cached
            // triangle. Only emitters need a second lookup for the seed.
            if (!(v->info[0] & (1u<<15))) continue;
            const PanelSeed *seed = texcache_panel((uint16_t)v->info[0],(uint16_t)v->info[1],v->info[3],d->cached);
            if (seed && seed->texels) track_panel(v,seed,-1);
        }
    }
    // Room connectivity, actual emission and distance determine membership.
    // A camera turn or another lamp getting brighter cannot evict a source.
    const float scale=s->world_to_gte_scale;
    for (int i=0; i<PANEL_CACHE; ++i) {
        PanelRecord *r=H.panels+i;
        if (!r->confirmations) continue;
        PanelLight *p=&r->light;
        float delta[3];
        for (int j=0;j<3;++j) {
            const float *row=s->view_to_world[j];
            delta[j]=p->center[j]-row[3]-s->eye_z*row[2];
        }
        float dist2=panel_dot(delta,delta);
        uint64_t missed=g_gpu_flip_counter-r->seen;
        // The MAP is enumerated even off-camera. Missing here really
        // means dark, disconnected or outside the fade distance.
        if ((r->mount && missed) || (r->confirmations<4 && missed>=20)) {
            *r=(PanelRecord){0};
            continue;
        }
        float fade=fminf(1, fmaxf(0,(3400*3400-dist2)/(3400*3400-2350*2350)));
        if (r->confirmations<4) fade*=1.0f-(float)missed/20;
        // First discovery of a painted light can happen mid-turn. Bring
        // it in once. A return to a known lamp never starts a new ramp.
        float age=r->mount ? 1 : fminf(1, (float)(g_gpu_flip_counter-r->first_seen+1)/9);
        p->weight=fade*fade*(3-2*fade)*age*age*(3-2*age);
        float power=fmaxf(p->rgb[0],fmaxf(p->rgb[1],p->rgb[2]));
        bool eligible=dist2<3400*3400 && power>0 && stage6_light_reachable(p->center);
        // Newly connected rooms fade in. Keep the first frame and short
        // pulses at full energy. Painted surfaces already have an age ramp.
        bool fresh=r->first_seen==g_gpu_flip_counter && !(r->mount && opened);
        r->level=panel_step(r->level,eligible,fresh,advance);
    }

    // Stable ordering also keeps shadow tiles aligned across split draws.
    int count=0;
    for (int i=0;i<PANEL_CACHE;++i) {
        PanelRecord *r=H.panels+i;
        if (!r->level) continue;
        H.receivers[page].world_lamp[count]=r->light;
        out->image[count]=r->image;
        PanelLight *l=&out->lights[count++];
        *l=r->light;
        float t=(float)r->level/PANEL_FADE_STEPS;
        l->weight*=t*t*(3-2*t)*stage6_panel_aperture(r->light.center);
        panel_to_view(l,s,&r->light);
        if (g_trace_lighting && r->mount)
            LOGI("mount","%u %u %.2f %.2f %.2f %.3f %.3f %.3f %.3f %d",
                (unsigned)g_gpu_flip_counter,r->mount,r->light.center[0],r->light.center[1],
                r->light.center[2],l->rgb[0],l->rgb[1],l->rgb[2],l->weight,r->image.rect[2]<0);
        if (g_trace_lighting)
            LOGI("panel", "%u %.0f %.0f %.0f %.0f %.2f %.2f %.2f %.2f %u %u %.1f %.1f",
                 (unsigned)g_gpu_flip_counter,l->center[0],l->center[1],l->center[2],
                 l->size,l->rgb[0],l->rgb[1],l->rgb[2],l->weight,
                 r->confirmations,(unsigned)(g_gpu_flip_counter-r->seen),l->half_width,l->half_height);
    }
    out->count=(float)count;
    // Recessed bulbs sit a few units behind the glowing cover.
    // Exclude the fixture itself from its shadow.
    out->shadow_near=g_dynamic_shadows && !g_disable_room_shadows ? 9*scale : 0;
    out->tan_half=2.5f;
    out->columns=PANEL_COLS;
    out->tile_size=PANEL_TILE;
}

/* A tile per oriented emitter, sharing a native VRAM lookup for all
 * cutouts. Draw the opaque world in one batch per tile. The guest can
 * switch pages before present so keep depth with its receiver. */
static SDL_GPUTexture *try_light_target(uint32_t w, uint32_t h, SDL_GPUTextureFormat format);

static float panel_ramp(float edge0, float edge1, float x) {
    float t=fminf(1, fmaxf(0, (x-edge0)/(edge1-edge0)));
    return t*t*(3-2*t);
}

// A single cycled upload serves all reflection variants. Use the same
// std430 offsets in the normal, bounded and temporal shaders.
static unsigned upload_panels(const PanelUniform *p,const FixedAtlas *cache) {
    const unsigned n=(unsigned)p->count;
    const unsigned capacity=sizeof p->lights+sizeof p->image;
    if (!H.panel_cache.storage) {
        SDL_GPUBufferCreateInfo bi={.usage=SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ,.size=capacity};
        SDL_GPUTransferBufferCreateInfo ti={.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,.size=capacity};
        H.panel_cache.storage=SDL_CreateGPUBuffer(H.dev,&bi);
        H.panel_cache.upload=SDL_CreateGPUTransferBuffer(H.dev,&ti);
        if (!H.panel_cache.storage || !H.panel_cache.upload) fatal("panel storage: %s",SDL_GetError());
    }
    if (!n) return 0;
    unsigned char *dst=SDL_MapGPUTransferBuffer(H.dev,H.panel_cache.upload,true);
    if (!dst) fatal("map panel storage: %s",SDL_GetError());
    // The sign distinguishes a display from a lamp without a scattered
    // load of the image table for every pixel of diffuse illumination.
    PanelLight *lights=(PanelLight *)dst;
    PanelImage *image=(PanelImage *)(dst+sizeof p->lights);
    PanelFrustum f=panel_frustum(p->rect,p->camera,p->metric_y,p->inv_fade);
    unsigned used=0;
    for (unsigned j=0;j<n;j++) {
        // The basis, aspect ramps and peak intensity are identical
        // across receivers. Preserve atlas order, even off camera.
        const PanelLight *l=&p->lights[j];
        float *normal=H.panel_cache.basis[used];
        panel_cross(normal,l->tangent,l->bitangent);
        if (cache->active && !panel_reaches(f,l,normal)) continue;
        unsigned i=used++;
        // .w maps the compacted contribution back to its full shadow tile.
        normal[3]=cache->active ? (float)cache->tile[j] : 0;
        image[i]=p->image[j];
        lights[i]=*l;
        float strip=1-fminf(l->half_width,l->half_height) /
                      fmaxf(1,fmaxf(l->half_width,l->half_height));
        float *v=H.panel_cache.shape[i];
        v[0]=panel_ramp(.76f,.95f,strip);
        v[1]=panel_ramp(.73f,.96f,strip);
        v[2]=fmaxf(l->rgb[0],fmaxf(l->rgb[1],l->rgb[2]));
        v[3]=strip;
        if (image[i].rect[2]<0) lights[i].size=-lights[i].size;
    }
    SDL_UnmapGPUTransferBuffer(H.dev,H.panel_cache.upload);
    if (!used) return 0;
    SDL_GPUCopyPass *cp=SDL_BeginGPUCopyPass(H.cmd);
    SDL_GPUTransferBufferLocation src={H.panel_cache.upload,0};
    SDL_GPUBufferRegion region={H.panel_cache.storage,0,used*sizeof(PanelLight)};
    SDL_UploadToGPUBuffer(cp,&src,&region,true);
    src.offset=region.offset=sizeof p->lights;
    region.size=used*sizeof(PanelImage);
    SDL_UploadToGPUBuffer(cp,&src,&region,false);
    SDL_EndGPUCopyPass(cp);
    return used;
}

// With many fixtures and simultaneous aperture shadows a small lower
// bound can pay for itself. Generate it once per immutable atlas. Moving
// casters can only increase the composed reverse-Z depth.
static bool panel_bounds_ready(int page, unsigned count) {
    if (count<=PANEL_PREFIX || H.panel_cache.unavailable) return false;
    unsigned areas=0;
    for (unsigned i=0;i<H.receivers[page].light_count;i++) {
        const PathLight *l=&H.receivers[page].source[i];
        areas+=l->axis[3]<=0 && l->rgb[3]<0;
    }
    if (areas<2) return false;
    if (H.panel_cache.ready) return true;
    if (!H.panel_cache.lower) {
        H.panel_cache.lower=try_light_target(PANEL_COLS*PANEL_TILE/8,H.panel_cache.rows*PANEL_TILE/8,
                                            SDL_GPU_TEXTUREFORMAT_R32_FLOAT);
        if (!H.panel_cache.lower) {
            H.panel_cache.unavailable=true;
            return false;
        }
    }
    SDL_GPUColorTargetInfo target={.texture=H.panel_cache.lower,
        .load_op=SDL_GPU_LOADOP_DONT_CARE,.store_op=SDL_GPU_STOREOP_STORE};
    SDL_GPURenderPass *rp=SDL_BeginGPURenderPass(H.cmd,&target,1,NULL);
    SDL_BindGPUGraphicsPipeline(rp,H.panel_cache.reduce);
    SDL_GPUTextureSamplerBinding atlas={H.panel_cache.depth,H.nearest};
    SDL_BindGPUFragmentSamplers(rp,0,&atlas,1);
    SDL_DrawGPUPrimitives(rp,3,1,0,0);
    SDL_EndGPURenderPass(rp);
    H.panel_cache.ready=true;
    return true;
}

// Keep a page-local immutable projection for each distinct light matrix.
// Appending a new tile never invalidates prior slots when a monitor blinks.
static bool fixed_shadows(FixedAtlas *a, SDL_GPUTextureCreateInfo *ci,
                          float views[][16], unsigned count) {
    unsigned rows=ci->height/PANEL_TILE;
    if (a->rows!=rows) {
        if (a->depth) SDL_ReleaseGPUTexture(H.dev,a->depth);
        *a=(FixedAtlas){.rows=rows, .depth=SDL_CreateGPUTexture(H.dev,ci)};
    }
    if (!a->depth) return false;
    PanelProjections *projections=&a->projections;
    unsigned first=panel_assign(projections,rows*PANEL_COLS,H.section_generation,views,count,a->tile);
    unsigned end=projections->count;
    if (first!=end) {
        SDL_GPUDepthStencilTargetInfo target={.texture=a->depth,
            .load_op=first ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR,
            .store_op=SDL_GPU_STOREOP_STORE,.clear_depth=0.f};
        SDL_GPURenderPass *rp=SDL_BeginGPURenderPass(H.cmd,NULL,0,&target);
        SDL_BindGPUGraphicsPipeline(rp,H.section_pipe);
        SDL_BindGPUVertexStorageBuffers(rp,0,&H.section,1);
        SDL_BindGPUFragmentStorageBuffers(rp,0,&H.section,1);
        for (unsigned i=first;i<end;i++) {
            SDL_GPUViewport vp={(i%PANEL_COLS)*PANEL_TILE,(i/PANEL_COLS)*PANEL_TILE,
                                PANEL_TILE,PANEL_TILE,0,1};
            SDL_SetGPUViewport(rp,&vp);
            SDL_PushGPUVertexUniformData(H.cmd,0,projections->view[i],sizeof views[i]);
            SDL_DrawGPUPrimitives(rp,3*H.section_stats.faces,1,0,0);
        }
        SDL_EndGPURenderPass(rp);
    }
    return true;
}

static void panel_shadows(int page, uint32_t at, bool reset) {
    H.receivers[page].bounded=false;
    FixedAtlas *fixed=&H.receivers[page].fixed;
    bool was_split=fixed->active;
    fixed->active=false;
    // The atlas belongs to one display page. Only an unmodified
    // depth attachment can keep the corresponding panel solution.
    bool cached=H.receivers[page].memo.valid;
    H.receivers[page].memo.valid=false;
    H.receivers[page].memo.stable=false;
    bool same_pose=poses[page].shadow;
    poses[page].shadow=false;
    PanelUniform *u=&H.receivers[page].panels;
    if (u->count<=0 || u->shadow_near<=0) return;
    unsigned rows=panel_rows((unsigned)u->count);
    if (fixed->depth && fixed->projections.generation!=H.section_generation) {
        SDL_ReleaseGPUTexture(H.dev,fixed->depth);
        *fixed=(FixedAtlas){0};
    }
    if (rows>H.panel_cache.rows) {
        if (H.panel_cache.depth) SDL_ReleaseGPUTexture(H.dev,H.panel_cache.depth);
        if (H.panel_cache.lower) SDL_ReleaseGPUTexture(H.dev,H.panel_cache.lower);
        H.panel_cache.depth=H.panel_cache.lower=NULL;
        H.panel_cache.rows=rows;
        H.panel_cache.count=0;
        H.panel_cache.ready=false;
        H.receivers[0].bounded=H.receivers[1].bounded=false;
        poses[0].shadow=poses[1].shadow=false;
        same_pose=false;
    }
    SDL_GPUTextureCreateInfo ci={
            .type=SDL_GPU_TEXTURETYPE_2D, .format=SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
            .usage=SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
            .width=PANEL_COLS*PANEL_TILE, .height=H.panel_cache.rows*PANEL_TILE,
            .layer_count_or_depth=1, .num_levels=1};
    if (H.receivers[page].depth_rows<H.panel_cache.rows) {
        if (H.receivers[page].panel_depth)
            SDL_ReleaseGPUTexture(H.dev,H.receivers[page].panel_depth);
        H.receivers[page].panel_depth=SDL_CreateGPUTexture(H.dev,&ci);
        if (!H.receivers[page].panel_depth) { u->shadow_near=0; return; }
        H.receivers[page].depth_rows=H.panel_cache.rows;
        same_pose=false;
        reset=true;
    }
    bool local=H.receivers[page].view.options[0]>0;
    bool world=local || (H.section && g_path_tracing);
    if (world) {
        if (!H.room_pipe) H.room_pipe=make_shadow_pipeline(SHADOW_ROOM);
        if (H.section && !H.section_pipe) H.section_pipe=make_shadow_pipeline(SHADOW_SECTION);
        reset=true;
    } else if (!H.panel_pipe) H.panel_pipe=make_shadow_pipeline(SHADOW_PANEL);
    float views[PANEL_CACHE][16];
    for (int i=0;i<(int)u->count;++i) {
        const PanelLight *l=world ? H.receivers[page].world_lamp+i : u->lights+i;
        float dir[3];
        panel_cross(dir,l->tangent,l->bitangent);
        float *matrix=views[i];
        memset(matrix,0,sizeof views[i]);
        for (int j=0; j<3; ++j) {
            float k=!world && j==1 ? u->metric_y : 1;
            matrix[4*j]=l->tangent[j]*k/u->tan_half;
            matrix[4*j+1]=-l->bitangent[j]*k/u->tan_half;
            matrix[4*j+3]=dir[j]*k;
            for (int r=0;r<4;++r) matrix[12+r]-=matrix[4*j+r]*l->center[j];
        }
        matrix[14]=world ? u->shadow_near/stage6_get_frame()->world_to_gte_scale : u->shadow_near;
    }
    // The shared base contains only the immutable MAP. A composed page
    // also needs identical live casters. The section vertex shader
    // consumes the section SSBO and the light matrix, never camera state.
    // Compare every bit including the slot order and projection scale.
    bool section=H.section && g_path_tracing;
    // At 97 lamps the combined page would copy at least 26 MiB of
    // static depth per update. Keep small scenes on the single sampler.
    bool split=section && g_rt_hardware && local && H.panel_cache.split && u->count>96;
    // Equality includes moving casters, cutout masks, the actual tile
    // projections and the section generation. Switching representations
    // invalidates the depth even when all actors are stationary.
    if (split && was_split && same_pose && fixed->count==(unsigned)u->count &&
        panel_projection_match(&fixed->projections,H.section_generation,views,fixed->count,fixed->tile)) {
        fixed->active=true;
        poses[page].shadow=true;
        H.receivers[page].memo.stable=true;
        H.receivers[page].memo.valid=cached;
        return;
    }
    if (was_split) same_pose=false;
    if (split && fixed_shadows(fixed,&ci,views,(unsigned)u->count)) {
        fixed->active=true;
        fixed->count=(unsigned)u->count;
        poses[page].shadow=true;
        section=false;
    } else if (section && g_rt_hardware) {
        if (!H.panel_cache.depth) H.panel_cache.depth=SDL_CreateGPUTexture(H.dev,&ci);
        if (H.panel_cache.depth) {
            unsigned count=(unsigned)u->count;
            size_t bytes=count*sizeof views[0];
            if (H.panel_cache.generation!=H.section_generation ||
                H.panel_cache.count!=count || memcmp(H.panel_cache.view,views,bytes)) {
                // Rebuild in place. Prior copies and reads of this static
                // atlas are ordered before the clear on the GPU queue.
                // Cycling can allocate another large depth target on the
                // first change of light membership during motion.
                SDL_GPUDepthStencilTargetInfo base={
                    .texture=H.panel_cache.depth, .clear_depth=0.0f,
                    .load_op=SDL_GPU_LOADOP_CLEAR,.store_op=SDL_GPU_STOREOP_STORE,.cycle=false};
                SDL_GPURenderPass *pass=SDL_BeginGPURenderPass(H.cmd,NULL,0,&base);
                SDL_BindGPUGraphicsPipeline(pass,H.section_pipe);
                SDL_BindGPUVertexStorageBuffers(pass,0,&H.section,1);
                SDL_BindGPUFragmentStorageBuffers(pass,0,&H.section,1);
                for (unsigned i=0;i<count;++i) {
                    SDL_GPUViewport vp={(i%PANEL_COLS)*PANEL_TILE,(i/PANEL_COLS)*PANEL_TILE,
                                        PANEL_TILE,PANEL_TILE,0,1};
                    SDL_SetGPUViewport(pass,&vp);
                    SDL_PushGPUVertexUniformData(H.cmd,0,views[i],sizeof views[i]);
                    SDL_DrawGPUPrimitives(pass,3*H.section_stats.faces,1,0,0);
                }
                SDL_EndGPURenderPass(pass);
                // Changing the static base invalidates both composed atlases.
                same_pose=false;
                poses[0].shadow=poses[1].shadow=false;
                H.receivers[0].bounded=H.receivers[1].bounded=false;
                H.panel_cache.ready=false;
                H.panel_cache.generation=H.section_generation;
                H.panel_cache.count=count;
                memcpy(H.panel_cache.view,views,bytes);
            }
            H.receivers[page].bounded=H.panel_cache.reduce && panel_bounds_ready(page,count);
            poses[page].shadow=local;
            if (local && same_pose) {
                H.receivers[page].memo.stable=true;
                H.receivers[page].memo.valid=cached;
                return;
            }
            // Start the displayed page from clean static depth, then draw
            // every moving caster using the original reverse-Z maximum.
            SDL_GPUTextureLocation from={.texture=H.panel_cache.depth};
            SDL_GPUTextureLocation to={.texture=H.receivers[page].panel_depth};
            SDL_GPUCopyPass *cp=SDL_BeginGPUCopyPass(H.cmd);
            unsigned used_rows=(count+PANEL_COLS-1)/PANEL_COLS;
            SDL_CopyGPUTextureToTexture(cp,&from,&to,ci.width,used_rows*PANEL_TILE,1,true);
            SDL_EndGPUCopyPass(cp);
            if (!local) return;
            reset=false;
            section=false;
        }
    }
    SDL_GPUDepthStencilTargetInfo dt={
        .texture=H.receivers[page].panel_depth, .clear_depth=0.0f,
        .load_op=reset ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD,
        .store_op=SDL_GPU_STOREOP_STORE, .cycle=reset};
    SDL_GPURenderPass *rp=SDL_BeginGPURenderPass(H.cmd,NULL,0,&dt);
    if (local) {
        SDL_BindGPUGraphicsPipeline(rp,H.room_pipe);
        SDL_BindGPUVertexStorageBuffers(rp,0,&H.receivers[page].tree,1);
    } else if (!world) {
        SDL_BindGPUGraphicsPipeline(rp,H.panel_pipe);
        SDL_GPUBufferBinding vb={H.vbuf,at};
        SDL_BindGPUVertexBuffers(rp,0,&vb,1);
        SDL_GPUTextureSamplerBinding tex={H.vram_read,H.nearest};
        SDL_BindGPUFragmentSamplers(rp,0,&tex,1);
        float params[4]={(float)H.S};
        SDL_PushGPUFragmentUniformData(H.cmd,0,params,sizeof params);
    }
    for (int i=0;i<(int)u->count;++i) {
        // Restrict live geometry only when the static depth is available.
        const CasterPose *p=poses+page;
        PanelSpan spans[2]={{0,H.receivers[page].ray_vertices/3}};
        unsigned ranges=1;
        if (local && (!reset || fixed->active) && !section && g_path_tracing && H.section &&
            g_rt_hardware && spans[0].count==p->count) {
            ranges=panel_spans(p->bounds,p->count,views[i],spans);
            if (!ranges) continue;
        }
        unsigned slot=fixed->active ? fixed->tile[i] : (unsigned)i;
        SDL_GPUViewport vp={(slot%PANEL_COLS)*PANEL_TILE,(slot/PANEL_COLS)*PANEL_TILE,
                            PANEL_TILE,PANEL_TILE,0,1};
        SDL_SetGPUViewport(rp,&vp);
        struct { float m[16]; uint32_t page_mask, pad[3]; } v={.page_mask=1u<<(29+page)};
        memcpy(v.m,views[i],sizeof v.m);
        SDL_PushGPUVertexUniformData(H.cmd,0,&v,world ? sizeof v.m : sizeof v);
        if (!world) SDL_DrawGPUPrimitives(rp,H.nverts,1,0,0);
        else if (local) {
            for (unsigned j=0;j<ranges;++j)
                SDL_DrawGPUPrimitives(rp,3*spans[j].count,1,3*spans[j].start,0);
        }
        if (section) {
            SDL_BindGPUGraphicsPipeline(rp,H.section_pipe);
            SDL_BindGPUVertexStorageBuffers(rp,0,&H.section,1);
            SDL_BindGPUFragmentStorageBuffers(rp,0,&H.section,1);
            SDL_DrawGPUPrimitives(rp,3*H.section_stats.faces,1,0,0);
            if (!local) continue;
            SDL_BindGPUGraphicsPipeline(rp,H.room_pipe);
            SDL_BindGPUVertexStorageBuffers(rp,0,&H.receivers[page].tree,1);
        }
    }
    SDL_EndGPURenderPass(rp);
}

/* Two 384-dot PSX pages. Keep the projection with the page that was drawn,
 * even when the guest is displaying the other page or reusing a field. */
static SDL_GPUTexture *light_target(uint32_t w, uint32_t h, SDL_GPUTextureFormat format);

// Produce a visibility bit for each live world light plus a temporally
// filtered penumbra and ambient visibility. Both textured trees use the
// same world origin. Skips the flashlight and cube passes on success.
static bool direct_rays(int page) {
    TraceView *view=&H.receivers[page].view;
    bool section=g_path_tracing && H.section;
    // Local RT and a section that is still loading both use shadow maps.
    // The paths for indirect lighting and reflections remain independent.
    if (!g_path_shadows || !section || !g_contrast_lighting || g_disable_room_relight ||
        !H.receivers[page].valid) return false;
    const SDL_GPUTextureFormat fmt=SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    if (!H.direct_pipe) {
        H.direct_pipe=make_display_pipeline(fmt,&k_direct_rt_frag);
        H.visibility_pipe=make_display_pipeline(fmt,&k_visibility_filter_frag);
        for (int i=0;i<2;i++) {
            H.soft[i]=light_target(576,360,fmt);
            H.visibility[i]=light_target(576,360,fmt);
        }
        H.direct=light_target(576,360,SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT);
    }
    unsigned flags=(section ? 1 : 0) | (stage6_get_frame()->has_shadow_caster ? 2 : 0);
    // Switching the beam invalidates its penumbra but not the room's AO.
    bool reuse=H.direct_count && (flags&1)==(H.direct_flags&1) && H.direct_frame<=g_gpu_flip_counter &&
               g_gpu_flip_counter-H.direct_frame<=2;
    PathView p={.cur=*view};
    memcpy(p.cur.cam,H.receivers[page].cam,sizeof p.cur.cam);
    p.cur.reuse[0]=(float)H.receivers[page].light_count;
    p.cur.reuse[1]=!g_disable_light_bounce;
    p.cur.reuse[2]=!g_disable_room_shadows;
    p.cur.reuse[3]=!g_disable_lamp_shadows;
    // The analytical highlight reaches twice the diffuse radius.
    p.cur.grid[2]=!g_disable_reflections && !g_disable_light_specular ? 4.0f : 1.0f;
    // Direct pass only. Magnitude is the highlight radius squared.
    // The sign controls extra near-blocker support in both shaders.
    if (!g_effects.contact_shadows) p.cur.grid[2]=-p.cur.grid[2];
    memcpy(p.source,H.receivers[page].source,H.receivers[page].light_count*sizeof(PathLight));
    // The direct pass does not use the reflection crop. Reuse its
    // uniform slot for lens displacement, in world units. A stationary
    // wall can have a moving penumbra even after perfect reprojection.
    if (flags&2) {
        for (unsigned i=0;i<H.receivers[page].light_count;i++) {
            if (p.source[i].axis[3]<=0) continue;
            for (int j=0;j<3;j++) {
                float pos=p.source[i].pos[j];
                if (reuse && (H.direct_flags&2))
                    p.old_rect[j]=pos-H.direct_lens[j];
                H.direct_lens[j]=pos;
            }
            p.old_rect[3]=sqrtf(panel_dot(p.old_rect,p.old_rect));
            break;
        }
    }
    memcpy(p.old_view,H.direct_view,sizeof p.old_view);
    memcpy(p.old_cam,H.direct_cam,sizeof p.old_cam);
    p.path[0]=section ? (float)H.section_stats.nodes : 0;
    p.path[1]=(float)((H.direct_count+((g_test_pt_phase || g_test_shadow_phase) ? 4u : 0u))%64);
    p.path[2]=reuse;
    p.path[3]=flags==H.direct_flags;
    // Zero denotes motion. While the camera is fixed the moving ray
    // pairs are replaced by one stationary stratum per frame. Stop
    // blending once all eight bits belong to that stationary pattern.
    bool still=reuse && !memcmp(H.direct_view,H.receivers[page].path_view,sizeof H.direct_view) &&
               !memcmp(H.direct_cam,p.cur.cam,sizeof H.direct_cam);
    H.direct_still=!reuse ? 8u : still ? SDL_min(H.direct_still+1,8u) : 0u;
    p.cur.grid[3]=still ? (float)H.direct_still : 0.0f;
    unsigned next=H.direct_count&1;
    SDL_GPUColorTargetInfo target[2]={
        {.texture=H.soft[next],.cycle=true,.load_op=SDL_GPU_LOADOP_DONT_CARE,.store_op=SDL_GPU_STOREOP_STORE},
        {.texture=H.direct,.cycle=true,.load_op=SDL_GPU_LOADOP_DONT_CARE,.store_op=SDL_GPU_STOREOP_STORE}};
    SDL_GPURenderPass *rp=SDL_BeginGPURenderPass(H.cmd,target,2,NULL);
    // BeginRenderPass records the pending moving mesh and sets its address.
    p.accel[0]=rq.scene[page];
    p.accel[1]=rq.solid|((uint64_t)rq.moving[page]<<32);
    SDL_BindGPUGraphicsPipeline(rp,H.direct_pipe);
    SDL_GPUTextureSamplerBinding tex[]={{H.receivers[page].color,H.nearest},
        {reuse ? H.soft[next^1] : H.receivers[page].scene,H.linear}};
    SDL_BindGPUFragmentSamplers(rp,0,tex,2);
    SDL_GPUBuffer *local=view->options[0]>0 ? H.receivers[page].tree : H.section;
    SDL_GPUBuffer *trees[]={local,section ? H.section : local};
    SDL_BindGPUFragmentStorageBuffers(rp,0,trees,2);
    SDL_PushGPUFragmentUniformData(H.cmd,0,&p,sizeof p);
    SDL_DrawGPUPrimitives(rp,3,1,0,0);
    SDL_EndGPURenderPass(rp);
    target[0].texture=H.visibility[next];
    rp=SDL_BeginGPURenderPass(H.cmd,target,1,NULL);
    SDL_BindGPUGraphicsPipeline(rp,H.visibility_pipe);
    SDL_PushGPUFragmentUniformData(H.cmd,0,&p,offsetof(PathView,source));
    SDL_GPUTextureSamplerBinding raw[]={{H.soft[next],H.nearest},{H.receivers[page].color,H.nearest},
        {reuse ? H.visibility[next^1] : H.receivers[page].scene,H.linear}};
    SDL_BindGPUFragmentSamplers(rp,0,raw,3);
    SDL_DrawGPUPrimitives(rp,3,1,0,0);
    SDL_EndGPURenderPass(rp);
    memcpy(H.direct_view,H.receivers[page].path_view,sizeof H.direct_view);
    memcpy(H.direct_cam,p.cur.cam,sizeof H.direct_cam);
    H.direct_frame=g_gpu_flip_counter;
    H.direct_flags=flags;
    H.direct_count++;
    return true;
}

static bool packed_page(const DisplayInfo *d) {
    unsigned page=(unsigned)d->x/384;
    return page<2 && H.world[page].packed &&
        (!ar_supported() || H.world[page].section==ar_section()) &&
        g_gpu_flip_counter-H.world[page].flip<=2;
}

static DrawCmd grouped[MAX_DRAWS];
static bool use_groups;

// Bound resource tracking per command buffer on dense Vulkan streams.
// Keep the same order, MSAA attachments and final presentation fence.
// Small batches cannot amortise extra pass and submission overhead.
static bool split_material_batch(unsigned samplers) {
    if (H.d3d12) return H.sampler_count>2000;
#ifdef __linux__
    const unsigned group=336;
    return g_rt_hardware && g_path_tracing && H.ndraws>=3*group &&
           H.sampler_count>=group*samplers;
#else
    (void)samplers;
    return false;
#endif
}

static void receiver_pass(uint32_t at, bool clear, bool coverage, bool liquid) {
    if ((!g_contrast_lighting && !g_lens_flares) || !g_camera.view_valid ||
        !ar_lighting_scene() || !H.receiver_pipe || !g_camera.h) return;

    for (int page = 0; page < 2; ++page) {
        if ((coverage || liquid) && (!H.receivers[page].valid || H.receivers[page].frame != g_gpu_flip_counter))
            continue;
        bool fresh = clear || !H.receivers[page].valid || H.receivers[page].frame != g_gpu_flip_counter;
        SDL_GPURenderPass *rp = NULL;
        SDL_GPUTexture *current = NULL, *material = NULL;
        bool resume=false, prepared=false;
        for (uint32_t i = 0; i < H.ndraws; i++) {
            const DrawCmd *d = (use_groups ? grouped : H.draws) + i;
            if (!d->count) continue;
            bool weapon = d->layer == LAYER_VIEWMODEL_3D && d->blend == -1;
            if (!(coverage ? weapon : liquid ? d->layer==LAYER_WATER : shadow_caster(d)) || d->sx / 384 != page || d->sy >= 240) continue;
            // The material sampler must fit in the same D3D12 sampler
            // heap as the albedo. Resume with both colour and depth.
            if (split_material_batch(2)) {
                if (rp) { SDL_EndGPURenderPass(rp); resume=true; }
                if (!SDL_SubmitGPUCommandBuffer(H.cmd))
                    fatal("submit receiver batch: %s", SDL_GetError());
                H.cmd=NULL;
                ensure_cmd();
                rp=NULL;
                current=material=NULL;
            }
            if (!rp) {
                if (!resume && !coverage && !liquid) {
                    // Panel discovery may replace the section and its material
                    // cache. Finish it before starting this frame's mesh.
                    if (fresh || !H.receivers[page].panels.count) collect_panels(page);
                    prepared=prepare_mesh(page);
                }
                bool reset = !resume && (coverage ? !H.receivers[page].masked : fresh);
                if (reset) H.receivers[page].masked = coverage;
                if (!coverage && (liquid || reset)) H.receivers[page].liquid=liquid;
                SDL_GPULoadOp op = reset ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
                SDL_GPUColorTargetInfo targets[] = {
                    {.texture = coverage ? H.receivers[page].coverage : H.receivers[page].color,
                     .load_op = op, .store_op = SDL_GPU_STOREOP_STORE, .cycle = reset},
                    {.texture = H.receivers[page].scene,
                     .load_op = op, .store_op = SDL_GPU_STOREOP_STORE, .cycle = reset}};
                SDL_GPUDepthStencilTargetInfo dt = {
                    .texture = H.receivers[page].depth, .load_op = op,
                    .store_op = SDL_GPU_STOREOP_STORE, .cycle = reset,
                    .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE,
                    .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE};
                rp = SDL_BeginGPURenderPass(H.cmd, targets, coverage ? 1 : 2, coverage ? NULL : &dt);
                // The Vulkan layer consumes pending geometry at pass
                // begin. Give it the old tree before the worker rewrites it.
                if (prepared && !resume) SDL_SignalSemaphore(mesh.start);
                SDL_BindGPUGraphicsPipeline(rp, coverage ? H.coverage_pipe : H.receiver_pipe);
                SDL_GPUBufferBinding vb = {H.vbuf, at};
                SDL_BindGPUVertexBuffers(rp, 0, &vb, 1);
                float origin[4] = {384.0f * page, 0, 384, 240};
                SDL_PushGPUVertexUniformData(H.cmd, 0, origin, sizeof origin);
                float params[4] = {(float)H.S, 0, 0, 0};
                SDL_PushGPUFragmentUniformData(H.cmd, 0, params, sizeof params);
                if (!coverage) {
                    float *cam = H.receivers[page].cam;
                    cam[0] = g_camera.pivot[0]; cam[1] = g_camera.pivot[1];
                    cam[2] = g_camera.h * g_ws_k; cam[3] = g_camera.h;
                    H.receivers[page].inv_fade = 1.0f / fmaxf(1, stage6_get_frame()->fog_start);
                    H.receivers[page].frame = g_gpu_flip_counter;
                    H.receivers[page].valid = true;
                }
            }
            SDL_GPUTexture *tex = d->cached ? d->cached : H.vram_read;
            if (tex != current || material != d->material) {
                SDL_GPUTextureSamplerBinding stb[] = {{tex, d->cached ? H.image_sampler : H.nearest},
                    {d->material ? d->material : H.vram_read, H.image_sampler}};
                SDL_BindGPUFragmentSamplers(rp, 0, stb, coverage ? 1 : 2);
                current = tex;
                material = d->material;
            }
            H.sampler_count+=coverage ? 1 : 2;
            SDL_DrawGPUPrimitives(rp, d->count, 1, d->first, 0);
        }
        if (rp) {
            SDL_EndGPURenderPass(rp);
            if (!coverage && !liquid) {
                collect_room(page,prepared);
                H.direct_page=page;
                panel_shadows(page,at,fresh);
            }
        }
    }
}

// A section path already samples the flashlight at its first hit.
// Do not add a second, raster-only bounce when switching direct shadows.
static bool raster_bounce(void) {
    return H.flux_pipe && !g_disable_light_bounce &&
           !(g_path_tracing && H.section && H.direct_page>=0);
}

static void shadow_pass(const Stage6FrameState *s6, uint32_t at, bool room, bool clear) {
    SDL_GPUDepthStencilTargetInfo sdt = {
        .texture = room ? H.room_depth : H.shadow_depth, .clear_depth = 0.0f,
        .load_op = clear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD,
        .store_op = SDL_GPU_STOREOP_STORE,
        .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE,
        .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE};
    bool bounce = !room && raster_bounce();
    SDL_GPUColorTargetInfo ct = {
        .texture = H.surface_map,
        .load_op = clear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD,
        .store_op = SDL_GPU_STOREOP_STORE};
    SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(H.cmd, bounce ? &ct : NULL, bounce ? 1 : 0, &sdt);
    SDL_BindGPUGraphicsPipeline(rp, bounce ? H.flux_pipe : H.shadow_pipe);
    SDL_GPUBufferBinding vb = {H.vbuf, at};
    SDL_BindGPUVertexBuffers(rp, 0, &vb, 1);
    float params[4] = {(float)H.S, 0, 0, 0};
    SDL_PushGPUFragmentUniformData(H.cmd, 0, params, sizeof params);
    SDL_GPUTexture *current = NULL;
    uint8_t masks[MAX_DRAWS];
    uint32_t count = room ? s6->room_count : 1;
    for (uint32_t j = 0; j < count; ++j) {
        const Stage6GpuLight *light = room ? &s6->lights[s6->room_index[j]] : NULL;
        for (uint32_t i = 0; i < H.ndraws; i++)
            masks[i] = room ? (uint8_t)cube_faces(&H.draws[i], light, s6->cube_axis) : shadow_caster(&H.draws[i]);
        for (uint32_t face = 0; face < (room ? 6u : 1u); ++face) {
            float matrix[16];
            SDL_GPUViewport vp = {0, 0, 2048.0f, 2048.0f, 0, 1};
            if (room) {
                stage6_build_cube_face(matrix, light, face);
                vp.w = vp.h = STAGE6_FACE_SIZE;
                vp.x = (float)((face % 3) * STAGE6_FACE_SIZE);
                vp.y = (float)((face / 3 + 2*j) * STAGE6_FACE_SIZE);
            }
            SDL_SetGPUViewport(rp, &vp);
            SDL_PushGPUVertexUniformData(H.cmd, 0, room ? matrix : s6->light_view_proj, sizeof matrix);
            for (uint32_t i = 0; i < H.ndraws; ++i) {
                if (!(masks[i] & (1u << face))) continue;
                DrawCmd *d = &H.draws[i];
                SDL_GPUTexture *tex = d->cached ? d->cached : H.vram_read;
                if (tex != current) {
                    SDL_GPUTextureSamplerBinding stb = {tex, H.nearest};
                    SDL_BindGPUFragmentSamplers(rp, 0, &stb, 1);
                    current = tex;
                }
                H.sampler_count++;
                SDL_DrawGPUPrimitives(rp, d->count, 1, d->first, 0);
            }
        }
    }
    SDL_EndGPURenderPass(rp);
}

/* A DEM file supplies one input/path record for several fields. The
 * next scene has already been submitted to the back page during that
 * wait. Keep its geometry just until the next flip. Never replay a
 * partial frame or keep a reference across texture eviction. */
enum { DEMO_VERTS = 16384, DEMO_BUCKETS = 8192 };
typedef struct {
    float x, y, z, sx, sy;
    uint8_t r, g, b;
    bool shaded;
} DemoPoint;

typedef struct {
    HwVertex verts[DEMO_VERTS];
    DemoPoint points[DEMO_VERTS];
    uint16_t faces[DEMO_BUCKETS], corners[DEMO_BUCKETS];
    uint16_t next[DEMO_VERTS], corner_next[DEMO_VERTS], root[DEMO_VERTS], source[DEMO_VERTS];
    uint8_t layer[DEMO_VERTS];
    float cost[DEMO_VERTS];
    bool poses;
    DrawCmd draws[4096];
    uint32_t nv, nd;
    CameraState from, to;
    uint64_t flip;
    int x;
    bool replay;
} DemoScene;
static DemoScene *scene;

static bool camera_delta(float m[3][4], float amount);

/* The ordering table is depth sorted. Draw index is NOT a persistent
 * identifier. Match textured faces by ordered atlas coordinates, then
 * reject implausible motion relative to the old camera and changes of
 * shape. All indices below are one-based (zero means no match). */
static unsigned face_bucket(const HwVertex *v) {
    unsigned h = (v->info[0] & 511u) ^ (v->info[1] << 9);
    for (int k = 0; k < 3; k++) {
        unsigned uv = (unsigned)(int)v[k].u + 257u*(unsigned)(int)v[k].v;
        h = (h ^ uv) * 16777619u;
    }
    return (h ^ (h >> 16)) & (DEMO_BUCKETS - 1);
}

static float distance2(const float *a, const float *b) {
    float x = a[0]-b[0], y = a[1]-b[1], z = a[2]-b[2];
    return x*x + y*y + z*z;
}

static bool demo_face(const HwVertex *v) {
    if (!(v->info[0] & (1u << 16))) return false;
    for (int k = 0; k < 3; k++)
        if (!v[k].view_pos[3] || v[k].view_pos[2] <= 0) return false;
    return true;
}

static void demo_match_face(uint32_t j, RenderLayer layer, float m[3][4]) {
    const HwVertex *v = H.verts + j;
    if (!demo_face(v)) return;
    bool weapon = layer == LAYER_VIEWMODEL_3D;
    float predicted[3][3];
    for (int k = 0; k < 3; k++) {
        const float *q = v[k].view_pos;
        for (int r = 0; r < 3; r++)
            predicted[k][r] = q[r] + (weapon ? 0 :
                m[r][0]*q[0] + m[r][1]*q[1] + m[r][2]*q[2] + m[r][3]);
    }
    float best = 1e30f;
    unsigned match = 0, tries = 0;
    for (unsigned id = scene->faces[face_bucket(v)]; id && tries++ < 48; id = scene->next[id-1]) {
        const HwVertex *p = scene->verts + id-1;
        if (scene->layer[id-1] != layer || ((p->info[0]^v->info[0]) & 511u) ||
            p->info[1] != v->info[1]) continue;
        float score = 0;
        int k = 0;
        for (; k < 3; k++) {
            if (v[k].u != p[k].u || v[k].v != p[k].v) break;
            const float *q = p[k].view_pos;
            float limit = weapon ? 360 : SDL_min(920.0f, 160.0f + 0.18f*q[2]);
            float error = distance2(predicted[k], q);
            if (error > limit*limit || q[2] < 0.4f*v[k].view_pos[2]) break;
            int n = (k+1)%3;
            float a = distance2(predicted[k], predicted[n]);
            float b = distance2(q, p[n].view_pos);
            if (b > 2.25f*a + 16 || a > 2.25f*b + 16) break;
            score += error;
        }
        if (k == 3 && score < best) {
            best = score;
            match = id;
        }
    }
    if (!match) return;
    for (int k = 0; k < 3; k++) {
        /* Vertex illumination belongs to the face, even when two
         * surfaces share a position. This also softens muzzle light
         * on surrounding walls without blending the flash sprite. */
        const HwVertex *prev = scene->verts + match-1+k;
        DemoPoint *point = scene->points + j+k;
        point->shaded = true;
        point->r = prev->r;
        point->g = prev->g;
        point->b = prev->b;
        unsigned root = scene->root[j+k];
        if (!scene->source[root] || best < scene->cost[root]) {
            scene->source[root] = match+k;
            scene->cost[root] = best;
        }
    }
}

static void demo_poses(uint32_t previous_draws, int page) {
    float m[3][4];
    scene->poses = previous_draws && camera_delta(m, 1);
    if (!scene->poses) return;
    memset(scene->faces, 0, sizeof scene->faces);
    memset(scene->corners, 0, sizeof scene->corners);
    memset(scene->points, 0, H.nverts * sizeof scene->points[0]);
    memset(scene->source, 0, H.nverts * sizeof scene->source[0]);
    /* Weld identical corners across materials, UV seams and newly
     * exposed faces. Don't pull the weapon along with the scenery. */
    for (uint32_t j = 0; j < H.nverts; j++) {
        const HwVertex *v = H.verts+j;
        const float *q = v->view_pos;
        scene->root[j] = j;
        if (!q[3]) continue;
        unsigned h = (unsigned)(int)q[0]*73856093u ^ (unsigned)(int)q[1]*19349663u ^
                     (unsigned)(int)q[2]*83492791u;
        h &= DEMO_BUCKETS-1;
        unsigned id = scene->corners[h];
        for (int probe = 0; id && probe < 16; probe++, id = scene->corner_next[id-1]) {
            if (!memcmp(q, H.verts[id-1].view_pos, 3*sizeof(float)) &&
                !((v->info[0] ^ H.verts[id-1].info[0]) & (1u << 28))) {
                scene->root[j] = id-1;
                break;
            }
        }
        if (scene->root[j] == j) {
            scene->corner_next[j] = scene->corners[h];
            scene->corners[h] = j+1;
        }
    }
    for (int pass = 0; pass < 2; pass++) {
        const DrawCmd *draws = pass ? H.draws : scene->draws;
        uint32_t nd = pass ? H.ndraws : previous_draws;
        uint32_t end = 0;
        for (uint32_t i = 0; i < nd; i++) {
            const DrawCmd *d = draws+i;
            if (d->layer >= LAYER_UI_2D) continue;
            uint32_t start = SDL_max(end, d->first);
            end = d->first + d->count;
            for (uint32_t j = start; j+2 < end; j += 3) {
                if (pass) demo_match_face(j, d->layer, m);
                else if (demo_face(scene->verts+j)) {
                    unsigned h = face_bucket(scene->verts+j);
                    scene->layer[j] = d->layer;
                    scene->next[j] = scene->faces[h];
                    scene->faces[h] = j+1;
                }
            }
        }
    }
    /* Retain only the old endpoint. The old draw buffers and texture
     * handles are about to be overwritten. Project in homogeneous space
     * so a close moving gun follows its real perspective and pivot. */
    for (uint32_t j = 0; j < H.nverts; j++) {
        unsigned id = scene->source[scene->root[j]];
        DemoPoint *point = scene->points+j;
        if (!id) continue;
        const HwVertex *p = scene->verts + id-1;
        point->x = p->view_pos[0];
        point->y = p->view_pos[1];
        point->z = p->view_pos[2];
        point->sx = p->x + (page - scene->x);
        point->sy = p->y;
    }
}

static void remember_scene(void) {
    if (!H.dev || !g_legacy_demo || !g_pgxp || !g_camera.view_valid || (scene && scene->replay))
        return;
    if (!scene) scene = calloc(1, sizeof *scene);
    if (!scene) return;
    if (scene->flip == g_gpu_flip_counter) {
        scene->nd = 0;
        return;
    }
    bool consecutive = scene->flip + 1 == g_gpu_flip_counter;
    scene->flip = g_gpu_flip_counter;
    scene->from = scene->to;
    scene->to = g_camera;
    uint32_t previous_draws = scene->nd;
    scene->nd = 0;
    /* Require the full 384x240 clear, followed by a single ordering table. */
    if (!consecutive || !scene->from.view_valid || scene->from.h != scene->to.h ||
        H.nverts < 9 || H.nverts > SDL_arraysize(scene->verts) ||
        H.ndraws > SDL_arraysize(scene->draws)) return;
    int x = (int)H.verts[0].x;
    if ((x != 0 && x != 384) || H.verts[0].y != 0 || H.verts[1].x != x + 384 ||
        H.verts[2].y != 240 || H.draws[0].count != 6) return;
    for (uint32_t i = 1; i < H.ndraws; i++) {
        const DrawCmd *d = H.draws + i;
        if (d->sx < x || d->sy < 0 || d->sx + d->sw > x + 384 || d->sy + d->sh > 240)
            return;
    }
    demo_poses(previous_draws, x);
    scene->x = x;
    scene->nv = H.nverts;
    scene->nd = H.ndraws;
    memcpy(scene->verts, H.verts, H.nverts * sizeof *H.verts);
    memcpy(scene->draws, H.draws, H.ndraws * sizeof *H.draws);
}

// The guest submits the room back to front. On a near encounter a
// single foreground batch can cover most of that shading. Move only
// opaque, depth-writing batches with strictly separated depth ranges.
// Never cross an intersecting range, cutout pass, decal tie or blend.
static void front_opaque(void) {
    float nearest[MAX_DRAWS];
    unsigned first=0, moved=0, distance=0;
    for (unsigned i=0;i<H.ndraws;i++) {
        const DrawCmd *d=H.draws+i;
        if (!d->depth || d->blend!=-1 || d->pass || d->image || d->layer!=LAYER_WORLD_3D) {
            first=i+1;
            continue;
        }
        const HwVertex *v=H.verts+d->first;
        float lo=1e30f, hi=0;
        for (unsigned j=0;j<d->count;j++) {
            // Below the near clamp, clip depth is no longer 1/w.
            if (!(v[j].w>0.017f)) { lo=0; break; }
            if (v[j].w<lo) lo=v[j].w;
            if (v[j].w>hi) hi=v[j].w;
        }
        if (!lo) { first=i+1; continue; }
        unsigned j=i;
        // A single actor spans many small batches. Leaving those in
        // place also pins every intersecting armour piece behind the
        // room. Bound the total shift distance on fragmented meshes.
        if (distance<131072) {
            while (j>first && hi*1.001f<nearest[j-1]) j--;
            if (j<i) {
                DrawCmd copy=*d;
                memmove(H.draws+j+1,H.draws+j,(i-j)*sizeof copy);
                memmove(nearest+j+1,nearest+j,(i-j)*sizeof *nearest);
                H.draws[j]=copy;
                moved++;
                distance+=i-j;
            }
        }
        nearest[j]=lo;
    }
    if (g_trace_lighting)
        LOGI("front","%u %u %u %u",(unsigned)g_gpu_flip_counter,H.ndraws,moved,distance);
}

// Every draw in this pass sets its own scissor. Resolving their union
// is sufficient, even if a polygon extends beyond the current page.
// The authoritative MSAA image must survive for subsequent blending.
static SDL_Rect resolve_bounds(void) {
    SDL_Rect empty={0};
    if (!H.region_resolve) return empty;
    int x0=VRAM_W, y0=VRAM_H, x1=0, y1=0;
    for (unsigned i=0;i<H.ndraws;i++) {
        const DrawCmd *d=H.draws+i;
        x0=SDL_min(x0,d->sx); y0=SDL_min(y0,d->sy);
        x1=SDL_max(x1,d->sx+d->sw); y1=SDL_max(y1,d->sy+d->sh);
    }
    if (x0<0 || y0<0 || x1>VRAM_W || y1>VRAM_H || x1<=x0 || y1<=y0 ||
        (x1-x0)*(y1-y0)>VRAM_W*VRAM_H/2) return empty;
    return (SDL_Rect){x0*H.S,y0*H.S,(x1-x0)*H.S,(y1-y0)*H.S};
}

// A perspective interpolant stays inside the convex hull of the three
// receiver probes. A shared BSP leaf therefore gives the exact light mask
// for the entire triangle. Straddling triangles retain the fragment walk.
static void cache_light_cells(const Stage6FrameState *s) {
    if (!s->cell_count || s->light_count<2) return;
    for (unsigned i=0;i<H.ndraws;i++) {
        const DrawCmd *d=H.draws+i;
        if (!d->cached || d->layer!=LAYER_WORLD_3D || d->image || d->pass) continue;
        for (unsigned k=d->first;k+2<d->first+d->count;k+=3) {
            const HwVertex *v=H.verts+k;
            float a[3][3];
            for (int j=0;j<3;j++) {
                const float *p=v[j].view_pos;
                float scale=1.0f-fminf(4.0f/sqrtf(fmaxf(panel_dot(p,p),1e-8f)),0.025f);
                for (int q=0;q<3;q++) {
                    const float *row=s->view_to_world[q];
                    a[j][q]=panel_dot(row,p)*scale+row[3];
                }
            }
            uint32_t mask;
            if (light_cell_mask(s->cells,s->cell_count,a,&mask)) {
                // Cached materials do not use the PS1 texture window.
                for (int j=0;j<3;j++) {
                    H.verts[k+j].info[0]|=1u<<31;
                    H.verts[k+j].info[2]=mask;
                }
            }
        }
    }
}

/* Only these batches share the coverage test in opaque_depth.frag.
 * In particular, keep the solid pass of STP materials in guest order. */
static bool prefill_draw(const DrawCmd *d) {
    return d->depth && d->layer == LAYER_WORLD_3D && d->cached &&
           d->blend == -1 && !d->pass && !d->image;
}

// Combine independent opaque pieces without changing the source order
// consumed by the CPU, shadow casters or depth prepass. A draw may pass
// only batches it cannot touch. Keep the original stream in the upload
// and append a packed range only for actual merges.
static unsigned group_opaque(void) {
    typedef struct { float x0,y0,x1,y1,z0,z1; unsigned tail; } Range;
    static Range range[MAX_DRAWS];
    static unsigned next[MAX_DRAWS];
    use_groups=false;
    if (!g_rt_hardware || !g_path_tracing || H.ndraws<160 || H.nverts>MAX_VERTS/2) return 0;
    unsigned first=0, merges=0;
    for (unsigned i=0;i<H.ndraws;i++) {
        const DrawCmd *d=H.draws+i;
        grouped[i]=*d;
        next[i]=0;
        if (!prefill_draw(d)) { first=i+1; continue; }
        Range r={1e30f,1e30f,-1e30f,-1e30f,1e30f,0,i};
        for (unsigned k=0;k<d->count;k++) {
            const HwVertex *v=H.verts+d->first+k;
            if (!(v->w>.017f && v->view_pos[3]>=.5f)) { first=i+1; break; }
            r.x0=SDL_min(r.x0,v->x); r.x1=SDL_max(r.x1,v->x);
            r.y0=SDL_min(r.y0,v->y); r.y1=SDL_max(r.y1,v->y);
            r.z0=SDL_min(r.z0,v->w); r.z1=SDL_max(r.z1,v->w);
        }
        range[i]=r;
        for (unsigned j=i;j>first && j+96>i;) {
            DrawCmd *a=grouped+--j;
            if (!a->count) continue;
            Range *p=range+j;
            if (a->cached==d->cached && a->material==d->material &&
                a->sx==d->sx && a->sy==d->sy && a->sw==d->sw && a->sh==d->sh) {
                next[p->tail]=i;
                p->tail=i;
                grouped[i].count=0;
                merges++;
                break;
            }
            bool clear=true;
            for (unsigned k=j;;k=next[k]) {
                const Range *part=range+k;
                if (!(r.x0>part->x1+.1f || r.x1+.1f<part->x0 || r.y0>part->y1+.1f ||
                      r.y1+.1f<part->y0 || r.z0>part->z1*1.001f || r.z1*1.001f<part->z0)) {
                    clear=false;
                    break;
                }
                if (!next[k]) break;
            }
            if (!clear) break;
        }
    }
    if (!merges) return 0;
    unsigned at=H.nverts;
    for (unsigned i=0;i<H.ndraws;i++) {
        if (!grouped[i].count || !next[i]) continue;
        grouped[i].first=at;
        for (unsigned j=i;;j=next[j]) {
            const DrawCmd *d=H.draws+j;
            if (at+d->count>MAX_VERTS) return 0;
            memcpy(H.verts+at,H.verts+d->first,d->count*sizeof(HwVertex));
            at+=d->count;
            if (!next[j]) break;
        }
        grouped[i].count=at-grouped[i].first;
    }
    use_groups=true;
    return at-H.nverts;
}

/* Match opaque_depth.frag's early return. The flat info field belongs
 * to each triangle, including those combined by push_draw. The VRAM
 * mask test still runs for every fragment, including solid tiles. */
static bool covered_draw(const DrawCmd *d) {
    for (uint32_t j = d->first; j < d->first + d->count; j += 3)
        if (!(H.verts[j].info[0] & 0x6000u)) return false;
    return true;
}

/* Same attachments, viewport, vertices and D32 depth range as the colour pass.
 * Visit spans back to front in the command list. Within a span only the
 * maximum depth matters. Keep one decoded binding for all cutouts and
 * let fully covered tiles reuse it. Never bridge a gap or change scissors.
 * The colour pass still resolves coplanar ties in its original order. */
static void prefill_world(SDL_GPURenderPass *rp) {
    Stage6VertUniform z = {.vram_size = {1024, 512}};
    SDL_PushGPUVertexUniformData(H.cmd, 0, &z, sizeof z);
    SDL_BindGPUGraphicsPipeline(rp, H.variants[H.samples].opaque_depth);
    SDL_Rect scissor = {0};
    SDL_GPUTexture *current = NULL;
    for (uint32_t i = H.ndraws; i > 0; --i) {
        const DrawCmd *d = &H.draws[i-1];
        if (!prefill_draw(d)) continue;
        SDL_Rect sc = {d->sx * H.S, d->sy * H.S, d->sw * H.S, d->sh * H.S};
        if (!SDL_RectsEqual(&sc, &scissor)) {
            SDL_SetGPUScissor(rp, &sc);
            scissor = sc;
        }
        uint32_t first = d->first;
        SDL_GPUTexture *cutout = covered_draw(d) ? NULL : d->cached;
        while (i > 1) {
            const DrawCmd *prev = &H.draws[i-2];
            if (prev->first + prev->count != first || !prefill_draw(prev) ||
                prev->sx != d->sx || prev->sy != d->sy ||
                prev->sw != d->sw || prev->sh != d->sh) break;
            if (!covered_draw(prev)) {
                if (cutout && cutout != prev->cached) break;
                cutout = prev->cached;
            }
            first = prev->first;
            --i;
        }
        if (!current || (cutout && current != cutout)) {
            current = cutout ? cutout : d->cached;
            SDL_GPUTextureSamplerBinding tex = {current, H.texture_sampler};
            SDL_BindGPUFragmentSamplers(rp, 1, &tex, 1);
        }
        SDL_DrawGPUPrimitives(rp, d->first + d->count - first, 1, first, 0);
    }
}

// Recover the rotation of a rigid part from its posed triangle. The
// projected Y scale is not a physical deformation. Undo it before
// fitting the two frames and put the covector back in shader space.
static bool skin_frame(float p[3][3],float frame[3][3]) {
    for (int k=0;k<3;k++) {
        frame[0][k]=p[1][k]-p[0][k];
        frame[1][k]=p[2][k]-p[0][k];
    }
    if (panel_unit(frame[0])<1e-4f || panel_unit(frame[1])<1e-4f) return false;
    panel_cross(frame[2],frame[0],frame[1]);
    if (panel_unit(frame[2])<.07f) return false;
    panel_cross(frame[1],frame[2],frame[0]);
    return true;
}

#include "../game/ar_skin_drips.inl"

static bool posed_skin(HwVertex *v,float out[3][3]) {
    float metric=stage6_get_frame()->metric_y;
    float pose[3][3],local[3][3],normals[3][3],source[3][3],target[3][3],edges[3];
    uint16_t uv[3];
    for (int c=0;c<3;c++) {
        if (v[c].view_pos[3]<.5f || !(v[c].info[0]&COAT_ORGANIC) ||
            !(v[c].u>=0 && v[c].u<=255 && v[c].v>=0 && v[c].v<=255) ||
            v[c].u!=floorf(v[c].u) || v[c].v!=floorf(v[c].v)) return false;
        uv[c]=(uint16_t)((unsigned)v[c].u+256*(unsigned)v[c].v);
        memcpy(pose[c],v[c].view_pos,sizeof pose[c]);
        pose[c][1]*=metric;
    }
    for (int c=0;c<3;c++) {
        float e[3];
        for (int k=0;k<3;k++) e[k]=pose[(c+1)%3][k]-pose[c][k];
        edges[c]=panel_dot(e,e);
    }
    unsigned zone;
    const SkinOutlet *outlet;
    if (!section_skin_face(v->info[0],v->info[1],uv,edges,local,normals,&zone,&outlet) ||
        !skin_frame(local,source) || !skin_frame(pose,target)) return false;
    if (outlet) drip_pose(outlet,v,local,source,target,edges);
    for (int c=0;c<3;c++) {
        // w was a validity flag. These positive values still mean valid.
        // Assign only after clipping, and uniformly across the triangle.
        v[c].view_pos[3]=(float)zone;
        float x=panel_dot(normals[c],source[0]),y=panel_dot(normals[c],source[1]);
        float z=panel_dot(normals[c],source[2]);
        for (int k=0;k<3;k++) out[c][k]=x*target[0][k]+y*target[1][k]+z*target[2][k];
        out[c][1]*=metric;
        panel_unit(out[c]);
    }
    return true;
}

// Share the coating normal across coincident skin vertices. Hard folds,
// silhouettes and the original face normals used by the shadow pass stay
// independent. The high half of the CLUT word is unused by the PS1.
static void skin_normals(void) {
    enum { SIZE=4096 };
    typedef struct { int x,y,z; float base[3], sum[3], model[3]; } Joint;
    static Joint joints[SIZE];
    static uint16_t entries[SIZE];
    unsigned used=0,liquid=0,skin=0,flipped=0;
    bool clear=true,matched=false;
    float posed[3][3];
    unsigned authored=0,profiles[8]={0},zones[8]={0};
    for (uint32_t i=0;i<H.nverts;i++) {
        if (i%3==0) matched=false;
        HwVertex *v=H.verts+i;
        if (v->info[0]&COAT_WATER) liquid++;
        if (!(v->info[0]&COAT_ORGANIC)) continue;
        ++skin;
        if (g_trace_lighting) {
            unsigned bits=v->info[0]&COAT_ORGANIC;
            profiles[(bits>>10)|((bits>>9)&1u)]++;
        }
        if (i%3==0 && i+2<H.nverts) matched=posed_skin(v,posed);
        if (matched) {
            ++authored;
            if (g_trace_lighting) ++zones[(unsigned)v->view_pos[3]&7];
        }
        if (clear) { memset(entries,0,sizeof entries); clear=false; }
        // The two triangles of a PSX strip have opposite winding.
        // Transport normals to a common hemisphere *before* joining,
        // otherwise a diagonal splits a curved highlight in two.
        float n[3]={v->normal[0],v->normal[1],v->normal[2]};
        if (panel_dot(n,v->view_pos)>0.f) {
            for (int k=0;k<3;k++) n[k]=-n[k];
            flipped++;
        }
        // Weight by the opening at this corner. A diagonal through a
        // quad then contributes the same angle as the two outer edges.
        // Preserve the original face normal for depth and shadow maps.
        float angle=1.f;
        unsigned first=i-i%3;
        if (first+2<H.nverts) {
            const HwVertex *a=&H.verts[first+(i+1)%3],*b=&H.verts[first+(i+2)%3];
            float u[3],w[3];
            for (int k=0;k<3;k++) {
                u[k]=a->view_pos[k]-v->view_pos[k];
                w[k]=b->view_pos[k]-v->view_pos[k];
            }
            float product=panel_dot(u,u)*panel_dot(w,w);
            if (product>1e-10f)
                angle=acosf(fmaxf(-1.f,fminf(1.f,panel_dot(u,w)/sqrtf(product))));
        }
        int x=(int)roundf(v->view_pos[0]*16),y=(int)roundf(v->view_pos[1]*16),z=(int)roundf(v->view_pos[2]*16);
        unsigned h=(x*73856093u ^ y*19349663u ^ z*83492791u)&(SIZE-1);
        v->info[1]&=0xffff;
        for (int j=0;j<12;j++,h=(h+1)&(SIZE-1)) {
            if (!entries[h]) {
                entries[h]=++used;
                Joint *p=&joints[used-1];
                p->x=x; p->y=y; p->z=z;
                memcpy(p->base,n,sizeof p->base);
                memset(p->sum,0,sizeof p->sum);
                memset(p->model,0,sizeof p->model);
            }
            Joint *p=&joints[entries[h]-1];
            if (p->x!=x || p->y!=y || p->z!=z || panel_dot(p->base,n)<-0.12f) continue;
            for (int k=0;k<3;k++) p->sum[k]+=angle*n[k];
            if (matched)
                for (int k=0;k<3;k++) p->model[k]+=angle*posed[i%3][k];
            v->info[1]|=(uint32_t)entries[h]<<16;
            break;
        }
    }
    if (g_trace_lighting && (skin || liquid))
        LOGI("coating","%u skin=%u groups=%u water=%u submerged=%u lights=%u flipped=%u authored=%u adult=%u egg=%u hugger=%u burster=%u queen=%u newborn=%u clone=%u",
             (unsigned)g_gpu_flip_counter,skin,used,liquid,!!ar_swimming(),stage6_get_frame()->light_count,flipped,authored,
             profiles[1],profiles[2],profiles[3],profiles[4],profiles[5],profiles[6],profiles[7]);
    if (g_trace_lighting && authored)
        LOGI("shell","%u base=%u ribs=%u talon=%u tail=%u dome=%u face=%u",
             (unsigned)g_gpu_flip_counter,zones[1],zones[2],zones[3],zones[4],zones[5],zones[6]+zones[7]);
    if (!skin) return;
    // Keep a little of the posed crease. A neighbouring clipped face
    // sharing the corner inherits the same normal, avoiding a seam.
    for (unsigned i=0;i<used;i++) {
        Joint *p=&joints[i];
        if (panel_unit(p->model)<1e-4f) continue;
        panel_unit(p->sum);
        float weight=.93f;
        for (int k=0;k<3;k++) p->sum[k]+=weight*(p->model[k]-p->sum[k]);
    }
    for (uint32_t i=0;i<H.nverts;i++) {
        HwVertex *v=H.verts+i;
        if (!(v->info[0]&COAT_ORGANIC)) continue;
        unsigned at=v->info[1]>>16;
        const float *n=at ? joints[at-1].sum : v->normal;
        float d=fabsf(n[0])+fabsf(n[1])+fabsf(n[2]);
        if (d<1e-5f) { v->info[0]&=~COAT_ORGANIC; continue; }
        float a=n[0]/d,b=n[1]/d;
        float u=n[2]<0 ? copysignf(1-fabsf(b),a) : a;
        float w=n[2]<0 ? copysignf(1-fabsf(a),b) : b;
        v->info[1]=(v->info[1]&0xffff) | ((unsigned)(128.5f+127*u)<<16) | ((unsigned)(128.5f+127*w)<<24);
    }
}

// The guest mattes its camera by subtracting white across both edges.
// Bloom and reflections are composited later. Derive the live aperture
// from the actual pair of quads, including replayed frames and pans.
static float camera_matte(const DrawCmd *d) {
    if (d->blend!=2 || d->image || d->count!=12 || d->sy!=0 || d->sw<320) return 0;
    const HwVertex *v=H.verts+d->first;
    float top=0, bottom=(float)d->sh;
    for (int i=0;i<12;i++) {
        if ((v[i].info[0]&(1u<<16)) || v[i].r!=255 || v[i].g!=255 || v[i].b!=255 ||
            (v[i].x!=d->sx && v[i].x!=d->sx+d->sw)) return 0;
        float y=v[i].y;
        if (y<d->sh*.5f) top=fmaxf(top,y);
        else bottom=fminf(bottom,y);
    }
    if (top<=0 || bottom<=top || top+bottom!=d->sh) return 0;
    // All eight corners must be present. A partial fade or one bright
    // strip should never mask the surrounding scene.
    unsigned corners=0;
    for (int i=0;i<12;i++) {
        float y=v[i].y;
        unsigned row=y==0 ? 0 : y==top ? 1 : y==bottom ? 2 : y==d->sh ? 3 : 4;
        corners|=1u<<(row*2+(v[i].x!=d->sx));
    }
    return corners==255 ? top/d->sh : 0;
}

// A narrow bevel on actual convex creases only. Pair the deindexed
// edges before the upload, while both geometric normals are intact.
// Each corner supplies distance to its opposite edge in bevel widths.
// The GPU interpolates three independent distances without extra vertices.
static uint32_t edge_key(const float p[3]) {
    uint32_t bits[3];
    memcpy(bits,p,sizeof bits);
    uint32_t u=bits[0]*73856093u+bits[1]*19349663u+bits[2]*83492791u;
    return u^(u>>16);
}

static float crease_width(const float *a,const float *b,const float *tip,const float *other) {
    float axis[3],side[3],height[3];
    for (int k=0;k<3;k++) {
        axis[k]=b[k]-a[k];
        side[k]=tip[k]-a[k];
    }
    if (panel_dot(side,other)>=0) return 0;
    panel_cross(height,axis,side);
    float h2=panel_dot(height,height)/fmaxf(1e-6f,panel_dot(axis,axis));
    return h2>1.f ? fmaxf(4.f,sqrtf(h2)/3.2f) : 0;
}

static void weapon_creases(void) {
    enum { BUCKETS=1024, MAX_EDGES=3072 };
    typedef struct { HwVertex *corner; const float *a,*b; uint16_t next; } Edge;
    static Edge edges[MAX_EDGES];
    uint16_t buckets[BUCKETS]={0};
    unsigned count=0,joins=0;
    for (unsigned i=0;i<H.ndraws;i++) {
        const DrawCmd *d=H.draws+i;
        if (d->layer!=LAYER_VIEWMODEL_3D || d->image || d->blend!=-1 || d->pass) continue;
        for (unsigned j=d->first;j+2<d->first+d->count;j+=3) {
            HwVertex *v=H.verts+j;
            if ((v->info[0]&COAT_ORGANIC) || ((v->info[0]>>16)&4103u)!=4097u ||
                v->view_pos[3]<.5f || v[1].view_pos[3]<.5f || v[2].view_pos[3]<.5f) continue;
            for (int k=0;k<3 && count<MAX_EDGES;k++) {
                HwVertex *tip=&v[k];
                const float *a=v[(k+1)%3].view_pos,*b=v[(k+2)%3].view_pos;
                unsigned hash=(edge_key(a)+edge_key(b))&(BUCKETS-1);
                for (unsigned at=buckets[hash];at;) {
                    const Edge *e=&edges[at-1];
                    at=e->next;
                    if (memcmp(a,e->b,12) || memcmp(b,e->a,12)) continue;
                    HwVertex *other=e->corner;
                    float alignment=panel_dot(tip->normal,other->normal);
                    if (alignment<-.18f || alignment>.93f) break;
                    float n[3],m[3];
                    float side=panel_dot(tip->normal,a)>0 ? -1.f : 1.f;
                    for (int l=0;l<3;l++) {
                        n[l]=tip->normal[l]*side;
                        m[l]=other->normal[l]*side;
                    }
                    float x=crease_width(a,b,tip->view_pos,m);
                    float y=crease_width(a,b,other->view_pos,n);
                    if (x && y) {
                        tip->view_pos[3]=1+x;
                        other->view_pos[3]=1+y;
                        ++joins;
                    }
                    break;
                }
                edges[count]=(Edge){tip,a,b,buckets[hash]};
                buckets[hash]=(uint16_t)++count;
            }
        }
    }
    if (g_trace_lighting && count)
        LOGI("bevel","%u %u %u",(unsigned)g_gpu_flip_counter,count,joins);
}

// A small, view-local set of finite light sources for the first-person
// model. Share emitter detection, colour, animation and door fades with
// world reflections. A viewmodel is not in the BVH and must never sample
// the screen behind its own silhouette.
enum { GUN_LIGHTS=5 };
typedef struct {
    Stage6FragUniform base;
    PanelLight lights[GUN_LIGHTS];
} ForwardLights;
_Static_assert(sizeof(ForwardLights)==sizeof(Stage6FragUniform)+64*GUN_LIGHTS,"forward light layout");

static int gun_lights(int page,const Stage6FrameState *s,PanelLight *out) {
    if ((unsigned)page>=2 || !H.receivers[page].valid ||
        H.receivers[page].frame!=g_gpu_flip_counter || H.panel_frame!=g_gpu_flip_counter)
        return 0;
    const PanelUniform *u=&H.receivers[page].panels;
    float score[GUN_LIGHTS+1]={0};
    int count=0;
    for (int i=0;i<(int)u->count;i++) {
        PanelLight l=u->lights[i];
        l.center[1]*=s->metric_y;
        l.center[2]-=s->eye_z;
        float normal[3];
        panel_cross(normal,l.tangent,l.bitangent);
        float d2=1+panel_dot(l.center,l.center);
        float front=-panel_dot(normal,l.center)/sqrtf(d2);
        float area=l.half_width*l.half_height;
        float brightness=fmaxf(l.rgb[0],fmaxf(l.rgb[1],l.rgb[2]));
        float rank=brightness*l.weight*fmaxf(front,0)*area/(area+d2);
        if (!(rank>1e-6f)) continue;
        int j=GUN_LIGHTS;
        if (rank<=score[j]) continue;
        while (j && rank>score[j-1]) {
            score[j]=score[j-1];
            if (j<GUN_LIGHTS) out[j]=out[j-1];
            --j;
        }
        score[j]=rank;
        if (j<GUN_LIGHTS) out[j]=l;
        if (count<GUN_LIGHTS) ++count;
    }
    // Fade through the selection threshold when two fixtures trade rank.
    for (int i=0;i<count;i++)
        out[i].weight*=fminf(1,4*(score[i]-score[GUN_LIGHTS])/score[i]);
    return count;
}

static RebornWake water_events;
_Static_assert(sizeof(RebornWake)==20*16,"match wake[20] in water shaders");
static uint64_t coating_frame=UINT64_MAX;
RebornEffects g_effects;

void render_set_effects(RebornEffects next) {
    if (same_effects(next,g_effects)) return;
    // Never apply the preceding material tags or temporal light history
    // after an overlay edit. Static acceleration structures stay resident.
    if (next.water_effects!=g_effects.water_effects) {
        section_water_reset();
        water_events=(RebornWake){0};
        for (int page=0;page<2;page++) {
            H.world[page].water=(RebornWaterSurface){0};
            H.receivers[page].liquid=false;
        }
    }
    if (next.enhanced_materials!=g_effects.enhanced_materials)
        memset(&drips,0,sizeof drips);
    coating_frame=UINT64_MAX;
    H.air.count=H.direct_count=H.path_count=H.probe_phase=0;
    H.receivers[0].valid=H.receivers[1].valid=false;
    g_effects=next;
}

// The same continuous wave at every shared vertex, independent of tile,
// camera and submission order. A displaced vertex is also a depth sample
// for the reflection receiver. Keep the original packet for repeat draws.
static float water_seconds(void) {
    return (float)(g_gpu_flip_counter%245760u)/60.0f;
}

static float swell_height(float x,float z,float seconds) {
#define SWELL(kx,kz,a,w,phase) + (float)(a)*sinf((float)(kx)*x+(float)(kz)*z+(float)(w)*seconds+(float)(phase))
    return 0.f WATER_MODES(SWELL);
#undef SWELL
}

// Lift the broad front on the existing water grid. The small ripples
// live in the shader. There is no extra mesh and no offset on the eye.
static float bow_height(float x,float y,float z) {
    const float *b=water_events.bow, *o=water_events.v[0];
    if (!(b[2]>0.f) || fabsf(y-o[3])>9.f) return 0.f;
    x-=o[1]; z-=o[2];
    float across=b[0]*z-b[1]*x, along=b[0]*x+b[1]*z;
    float r=along+.014f*across*across-42.f-b[3];
    float edge=1.f-across*across/(63.f*63.f);
    float crest=1.f-r*r/(34.f*34.f);
    if (edge<=0.f || crest<=0.f) return 0.f;
    return 1.65f*b[2]*crest*crest*edge;
}

static HwVertex water_point(const HwVertex *v,int i,int j,int n,
                            const Stage6FrameState *s,float cx,float cy) {
    float b=(float)i/n, c=(float)j/n, a=(float)(n-i-j)/n;
    HwVertex p=*v;
#define MIX3(f) (a*v[0].f+b*v[1].f+c*v[2].f)
    for (int k=0;k<3;k++) p.view_pos[k]=MIX3(view_pos[k]);
    p.u=MIX3(u); p.v=MIX3(v); p.w=MIX3(w);
    p.r=(uint8_t)(MIX3(r)+.5f); p.g=(uint8_t)(MIX3(g)+.5f); p.b=(uint8_t)(MIX3(b)+.5f);
#undef MIX3
    // Interpolate homogeneous coordinates to retain the PSX centre,
    // page origin and existing depth bias, including clipped triangles.
    float *q=p.view_pos, z=q[2], iz=1.f/z;
    float aw=a*v[0].view_pos[2],bw=b*v[1].view_pos[2],cw=c*v[2].view_pos[2];
    p.x=(aw*v[0].x+bw*v[1].x+cw*v[2].x)*iz;
    p.y=(aw*v[0].y+bw*v[1].y+cw*v[2].y)*iz;
    const float (*m)[4]=s->view_to_world;
    float xw=m[0][0]*q[0]+m[0][1]*q[1]+m[0][2]*z+m[0][3];
    float zw=m[2][0]*q[0]+m[2][1]*q[1]+m[2][2]*z+m[2][3];
    // Keep already clipped vertices on the clip plane.
    float f=fminf(1.f,fmaxf(0.f,(z/s->world_to_gte_scale-2.f)*.08333333f));
    float dy=swell_height(xw,zw,water_seconds());
    if (water_events.bow[2]>0.f && fabsf(xw-water_events.v[0][1])<80.f &&
        fabsf(zw-water_events.v[0][2])<80.f)
        dy+=bow_height(xw,panel_dot(m[1],q)+m[1][3],zw);
    dy*=f*f*(3.f-2.f*f);
    float dx=g_camera.view[0][1]*dy, up=g_camera.view[1][1]*dy, dz=g_camera.view[2][1]*dy;
    q[0]+=dx; q[1]+=up; q[2]+=dz;
    p.x+=(g_camera.h*g_ws_k*dx-(p.x-cx)*dz)/q[2];
    p.y+=(g_camera.h*up-(p.y-cy)*dz)/q[2];
    if(p.w!=1.f) p.w*=(q[2]+.064f)/(z+.064f);
    return p;
}

// Use the same edge subdivision on the entire batch to avoid T-junctions.
// Reserve the expanded range first. A mixed solid/STP draw keeps its
// original solid vertices and only the liquid pass references the mesh.
static void swell_mesh(const Stage6FrameState *s) {
    if(!g_camera.view_valid || !g_camera.h || !(s->world_to_gte_scale>0.f))return;
    unsigned count=0;
    for(unsigned i=0;i<H.ndraws;i++) if(H.draws[i].layer==LAYER_WATER)count+=H.draws[i].count;
    if(!count)return;
    int n=3;
    while(n && count>(MAX_VERTS-H.nverts)/(n*n))--n;
    if(!n)return;
    unsigned start=H.nverts;
    for(unsigned i=0;i<H.ndraws;i++){
        DrawCmd *d=H.draws+i;
        if(d->layer!=LAYER_WATER || d->count%3 || (unsigned)d->sx>=768)continue;
        float cx=384.f*(d->sx/384)+g_camera.pivot[0], cy=g_camera.pivot[1];
        unsigned first=H.nverts;
        for(unsigned k=d->first;k<d->first+d->count;k+=3){
            const HwVertex *v=H.verts+k;
            if(!(v[0].view_pos[2]>0 && v[1].view_pos[2]>0 && v[2].view_pos[2]>0) ||
               v[0].view_pos[3]<.5f || v[1].view_pos[3]<.5f || v[2].view_pos[3]<.5f){
                memcpy(H.verts+H.nverts,v,3*sizeof *v); H.nverts+=3;
                continue;
            }
            HwVertex grid[4][4];
            for(int u=0;u<=n;u++) for(int w=0;w<=n-u;w++)
                grid[u][w]=water_point(v,u,w,n,s,cx,cy);
            for(int u=0;u<n;u++) for(int w=0;w<n-u;w++){
                H.verts[H.nverts++]=grid[u][w];
                H.verts[H.nverts++]=grid[u+1][w];
                H.verts[H.nverts++]=grid[u][w+1];
                if(w+u+1<n){
                    H.verts[H.nverts++]=grid[u+1][w];
                    H.verts[H.nverts++]=grid[u+1][w+1];
                    H.verts[H.nverts++]=grid[u][w+1];
                }
            }
        }
        d->first=first;
        d->count=H.nverts-first;
    }
    if(g_trace_lighting) LOGI("swell","%u %u %u %d",(unsigned)g_gpu_flip_counter,count,H.nverts-start,n);
}

// Depth-tested spray goes through the water pipeline after its final
// sheet draw. The droplets never enter the reflection/depth receiver,
// opaque shadow pass, or the guest ordering table.
typedef struct { unsigned draw,first,count; } SprayBatch;
static SprayBatch water_spray(const Stage6FrameState *s) {
    SprayBatch batch={0};
    if (!water_events.v[0][0] || !g_camera.view_valid || !g_camera.h) return batch;
    for (unsigned i=0;i<H.ndraws;i++)
        if (H.draws[i].layer==LAYER_WATER) batch.draw=i;
    const DrawCmd *d=H.draws+batch.draw;
    if ((unsigned)d->sx>=768 || d->sy>=240) return batch;
    float cx=384.f*(d->sx/384)+g_camera.pivot[0], cy=g_camera.pivot[1];
    batch.first=H.nverts;
    for (int i=1;i<=(int)water_events.v[0][0];i++) {
        const float *p=water_events.v[i];
        float age=-1.f-p[3];
        if (age<0 || age>26 || s->view_to_world[1][3]<p[2]-5.f) continue;
        // A stable seed per hit, even for a burst aimed at the same spot.
        float seed=p[0]*.197f+p[1]*.315f+.83f*((g_gpu_flip_counter-(unsigned)age)%127u);
        float height=p[2]+swell_height(p[0],p[1],water_seconds())+bow_height(p[0],p[2],p[1]);
        for (int j=0;j<19 && H.nverts+6<=MAX_VERTS;j++) {
            float phi=seed+2.399963f*j;
            float t=age+.75f-(j%3)*.45f;
            if (t<=0) continue;
            float speed=1.95f+.98f*sinf(3.13f*phi)+.86f*(j%4);
            float rise=t*(speed-.242f*t);
            if (rise<0.f) continue;
            float radius=1.6f+t*(1.17f+.65f*cosf(phi*2.3f));
            float pos[3]={p[0]+radius*cosf(phi),height+rise,
                          p[1]+radius*sinf(phi)};
            float q[3];
            for (int k=0;k<3;k++) q[k]=panel_dot(g_camera.view[k],pos)+g_camera.view[k][3];
            if (q[2]<15.f*s->world_to_gte_scale) continue;
            float f=g_camera.h/q[2];
            float x=cx+f*g_ws_k*q[0],y=cy+f*q[1];
            if (x<d->sx-12 || x>d->sx+d->sw+12 || y<d->sy-12 || y>d->sy+d->sh+12) continue;
            float size=fminf(2.6f,f*s->world_to_gte_scale*(.42f+.136f*(j%5)));
            float lateral=g_camera.view[0][0]*cosf(phi)+g_camera.view[0][2]*sinf(phi);
            float slant=lateral/s->world_to_gte_scale*(speed-.484f*t)*.21f;
            float alpha=fminf(1.f,size*3.f)*fminf(1.f,rise*.55f);
            if (alpha<.035f) continue;
            float w=fmaxf(.22f,size)*g_ws_k;
            float h=fmaxf(.22f,size)*(.85f+.41f*fabsf(speed-.484f*t));
            for (int k=0;k<6;k++) {
                static const unsigned corner[]={0,1,2,2,1,3};
                float u=(corner[k]&1)?1.f:-1.f,v=(corner[k]&2)?1.f:-1.f;
                H.verts[H.nverts++]=(HwVertex){.x=x+(u-v*slant)*w,.y=y+v*h,
                    .view_pos={q[0],q[1],q[2],1.f},.normal={0,1,0},.w=q[2]/64.f+.001f,
                    .r=106,.g=154,.b=169,.a=(uint8_t)(alpha*184),.u=u,.v=v,.info={1024,0x5754}};
            }
        }
    }
    batch.count=H.nverts-batch.first;
    return batch;
}

static RebornWaterSurface water_view(const Stage6FrameState *s) {
    RebornWaterSurface w={0};
    if (!g_contrast_lighting || !g_modern_lighting || !ar_supported()) return w;
    bool swimming=ar_swimming()!=0;
    // No nearby interface (e.g. a fully flooded tunnel). Preserve the
    // original medium until a matching sheet can be established.
    w.depth=swimming ? 65536.f : 0.f;
    w.immersion=swimming;
    if (coating_frame!=g_gpu_flip_counter || !g_camera.view_valid ||
        !g_camera.h || !(g_ws_k>0.f)) return w;
    const float (*m)[4]=s->view_to_world;
    float eye[3]={m[0][3],m[1][3],m[2][3]}, height;
    if (!section_water_level(eye,&height)) return w;
    float depth=height+swell_height(eye[0],eye[2],water_seconds())-eye[1];
    // Ignore vertically stacked rooms beyond the camera/pivot transition.
    if ((!swimming && depth>144.f) || (swimming && depth< -144.f)) return w;
    w.plane=true;
    w.tinted=ar_water_tinted();
    w.height=height;
    w.depth=depth;
    float a=fminf(1.f,fmaxf(0.f,.5f+depth*.125f));
    w.immersion=a*a*(3.f-2.f*a);
    float scale=s->world_to_gte_scale;
    w.ray[0]=m[1][0]*scale/(g_camera.h*g_ws_k);
    w.ray[1]=m[1][1]*scale/g_camera.h;
    w.ray[2]=m[1][2]*scale-w.ray[0]*g_camera.pivot[0]-w.ray[1]*g_camera.pivot[1];
    return w;
}

static void flush_draws(void) {
    if (!H.ndraws) {
        H.nverts = 0;
        return;
    }
    if (g_modern_lighting && !H.variants[H.samples].s6_pipe[0][0]) init_lighting();
    ensure_cmd();
    remember_scene();
    H.draw_count += H.ndraws;
    H.warm_draws += H.ndraws;
    bool use_s6_any = false;
    bool has_world_3d = false, has_weapon = false, has_water = false, has_skin = false;
    unsigned world_pages=0;
    bool packed = wide_frame() && g_modern_lighting && ar_lighting_scene() &&
                  !ar_title_background() && !movie_inset();
    if (g_modern_lighting && H.light_ssbo && H.light_tb && H.variants[H.samples].s6_pipe[0][0]) {
        for (uint32_t i = 0; i < H.ndraws; i++) {
            DrawCmd *d = &H.draws[i];
            if (d->layer==LAYER_UI_2D && (unsigned)d->sx<768 &&
                H.world[d->sx/384].flip==g_gpu_flip_counter) {
                float matte=camera_matte(d);
                if (matte>0) H.world[d->sx/384].matte=matte;
            }
            if (!d->image && d->count && (H.verts[d->first].info[0]&COAT_ORGANIC)) has_skin=true;
            if (!d->image && (d->layer == LAYER_WORLD_3D || d->layer == LAYER_WATER || d->layer == LAYER_VIEWMODEL_3D)) {
                use_s6_any = true;
                if (d->layer==LAYER_WATER) has_water=true;
                if (d->layer==LAYER_WORLD_3D && (unsigned)d->sx<768 && d->sy<240) {
                    unsigned page=d->sx/384;
                    world_pages|=1u<<page;
                    if (H.world[page].flip!=g_gpu_flip_counter || H.world[page].packed!=packed) {
                        H.world[page].flip=g_gpu_flip_counter;
                        H.world[page].section=ar_supported() ? ar_section() : 0;
                        H.world[page].packed=packed;
                        H.world[page].matte=0;
                    }
                }
                if (d->layer != LAYER_VIEWMODEL_3D) has_world_3d = true;
                else has_weapon = true;
            }
        }
        if (use_s6_any) {
            if (g_contrast_lighting && !g_disable_room_relight)
                prepare_section(stage6_get_frame());
            stage6_sync_camera_lights(particle_geometry);
        }
    }
    // Only the blended pass owns these vertex ranges. The solid part
    // of a mixed PS1 sprite shares them. Tint once, after saving the
    // unmodified scene for repeats, before writing the transfer buffer.
    drips.count=0;
    if (g_contrast_lighting && (has_skin || (has_water && g_trace_lighting))) skin_normals();
    if (has_world_3d && g_effects.particle_lighting) {
        for (unsigned i=0;i<H.ndraws;i++) {
            const DrawCmd *d=H.draws+i;
            if (d->layer!=LAYER_TRANSPARENT_3D || d->pass!=2 || d->blend!=1) continue;
            for (unsigned k=d->first;k<d->first+d->count;k++) {
                HwVertex *v=H.verts+k;
                if (!ar_smoke(v->info[0],v->info[1]) || v->view_pos[2]<=0) continue;
                uint32_t rgb=v->r|(v->g<<8)|(v->b<<16);
                rgb=stage6_smoke_rgb(v->info[0],v->info[1],v->view_pos,rgb,false);
                v->r=rgb&255;
                v->g=(rgb>>8)&255;
                v->b=(rgb>>16)&255;
                // Keep the internal curl visible through several layers.
                // Density is carried by the same modulated sprite RGB.
                if (packed && ar_supported()) {
                    v->r=(5*v->r+4)/8;
                    v->g=(5*v->g+4)/8;
                    v->b=(5*v->b+4)/8;
                }
            }
        }
    }
    if (has_weapon && g_effects.enhanced_materials) weapon_creases();
    // Finish tagging the CPU copy after remember_scene. The upload
    // buffer may be write-combined, so never read it back to OR in flags.
    if (has_world_3d && g_contrast_lighting && g_path_tracing)
        cache_light_cells(stage6_get_frame());
    if (g_dynamic_shadows && g_contrast_lighting && !g_disable_room_shadows && !g_disable_room_relight) {
        HwVertex *batch = H.verts;
        for (uint32_t i=0; i<H.ndraws; ++i) {
            const DrawCmd *d=H.draws+i;
            if (!shadow_caster(d) || d->sy>=240 || (unsigned)d->sx>=768) continue;
            uint32_t mask=1u<<(29+d->sx/384);
            // Reject incomplete triangles as a unit. Sending just one
            // corner outside clip space can project a long false caster.
            for (uint32_t k=d->first; k+2<d->first+d->count; k+=3) {
                if (batch[k].view_pos[3]<0.5f || batch[k+1].view_pos[3]<0.5f ||
                    batch[k+2].view_pos[3]<0.5f) continue;
                for (int j=0; j<3; ++j) batch[k+j].info[0]|=mask;
            }
        }
    }
    SprayBatch spray={0};
    if (has_water && g_contrast_lighting) {
        swell_mesh(stage6_get_frame());
        spray=water_spray(stage6_get_frame());
    }
    if (has_world_3d && world_pages && g_effects.enhanced_materials && ar_supported())
        drip_draw(stage6_get_frame());
    unsigned extra=group_opaque();
    uint32_t bytes = (H.nverts+extra) * (uint32_t)sizeof(HwVertex), at;
    bool cycle;
    uint8_t *p = stage_map(H.vtb, &H.vtb_off, VTB_SIZE, bytes, 256, &at, &cycle);
    memcpy(p, H.verts, bytes);
    SDL_UnmapGPUTransferBuffer(H.dev, H.vtb);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(H.cmd);
    SDL_GPUTransferBufferLocation src = {H.vtb, at};
    SDL_GPUBufferRegion dst = {H.vbuf, at, bytes};
    SDL_UploadToGPUBuffer(cp, &src, &dst, cycle);
    if (use_s6_any) {
        const Stage6FrameState *s6 = stage6_get_frame();
        uint32_t lbytes = s6->cell_count
            ? (uint32_t)(sizeof s6->lights + s6->cell_count * sizeof s6->cells[0])
            : s6->light_count * (uint32_t)sizeof(Stage6GpuLight);
        void *lp = lbytes ? SDL_MapGPUTransferBuffer(H.dev, H.light_tb, true) : NULL;
        if (lp) {
            memcpy(lp, s6, lbytes);
            SDL_UnmapGPUTransferBuffer(H.dev, H.light_tb);
            SDL_GPUTransferBufferLocation lsrc = {H.light_tb, 0};
            SDL_GPUBufferRegion ldst = {H.light_ssbo, 0, lbytes};
            SDL_UploadToGPUBuffer(cp, &lsrc, &ldst, true);
        }
    }
    SDL_EndGPUCopyPass(cp);

    const Stage6FrameState *s6 = stage6_get_frame();
    RebornWaterSurface water={0};
    if (has_world_3d) {
        if (g_effects.water_effects) water=water_view(s6);
        for (int i=0;i<2;i++) if (world_pages&(1u<<i)) H.world[i].water=water;
        if (g_trace_lighting && has_water)
            LOGI("water","%u plane=%d y=%.1f depth=%.3f immersion=%.3f swim=%d tint=%d",
                (unsigned)g_gpu_flip_counter,water.plane,water.height,water.depth,
                water.immersion,!!ar_swimming(),water.tinted);
    }
    bool ray_direct=false;
    if (has_world_3d && H.shadow_pipe) {
        bool clear = H.shadow_clear || H.shadow_frame != g_gpu_flip_counter;
        H.shadow_frame = g_gpu_flip_counter;
        H.shadow_clear = false;
        H.direct_page=-1;
        receiver_pass(at, clear, false, false);
        ray_direct=H.direct_page>=0 && direct_rays(H.direct_page);
        if (H.direct_page>=0) {
            H.receivers[H.direct_page].traced=ray_direct;
            if (!ray_direct) H.direct_count=0;
            if (g_trace_lighting)
                LOGI("shadow","%u %u %d %d %d",(unsigned)g_gpu_flip_counter,
                     (unsigned)ar_level(),g_path_tracing && H.section,
                     ray_direct, s6->has_shadow_caster);
        }
        if (g_trace_lighting)
            LOGI("shadow_pass", "%u %u %u %u", (unsigned)g_gpu_flip_counter,
                 (unsigned)ray_direct, (unsigned)(!ray_direct && s6->has_shadow_caster),
                 ray_direct ? 0u : (unsigned)s6->room_count);
        if (!ray_direct && s6->has_shadow_caster) shadow_pass(s6, at, false, clear);
        if (!ray_direct && s6->room_count) shadow_pass(s6, at, true, clear);
    }
    // A viewmodel can arrive in a separate flush. Never let it replace
    // world geometry used for contact or screen-space ray tests.
    if (has_weapon && H.coverage_pipe) receiver_pass(at, false, true, false);
    // Register only the visible STP texels as secondary ray origins.
    // Never cast solid shadows from the transparent surface. Direct
    // visibility has already been computed for the submerged geometry.
    if (has_water && H.section && g_path_tracing && !g_disable_reflections)
        receiver_pass(at, false, false, true);

    // Overlap the receiver pass with recording long material batches.
    // The display fence and the number of frames in flight stay unchanged.
    if (ray_direct && g_rt_hardware && g_path_tracing && H.ndraws>=512) {
        if (!SDL_SubmitGPUCommandBuffer(H.cmd))
            fatal("submit receiver pass: %s",SDL_GetError());
        H.cmd=NULL;
        ensure_cmd();
    }
    SDL_GPUColorTargetInfo ct = vram_target();
    SDL_Rect region=resolve_bounds();
    if (region.w) {
        ct.store_op=SDL_GPU_STOREOP_STORE;
        ct.resolve_texture=NULL;
    }
    SDL_GPUDepthStencilTargetInfo dt = {
        .texture = H.depth, .clear_depth = 0.0f,
        .load_op = H.depth_clear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD,
        .store_op = SDL_GPU_STOREOP_STORE,
        .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE, .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE};
    SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(H.cmd, &ct, 1, H.depth ? &dt : NULL);
    H.depth_clear = false;
    SDL_GPUBufferBinding vb = {H.vbuf, at};
    SDL_BindGPUVertexBuffers(rp, 0, &vb, 1);
    SDL_GPUTextureSamplerBinding ts = {H.vram_read, H.nearest};
    SDL_BindGPUFragmentSamplers(rp, 0, &ts, 1);
    float vuni[4] = {1024.0f, 512.0f, 0, 0};
    SDL_PushGPUVertexUniformData(H.cmd, 0, vuni, sizeof vuni);
    /* Reversed D32F. A power-of-two scale preserves world precision.
     * Reserve a disjoint, closer range for opaque viewmodel triangles
     * so they occlude one another without clearing the world or
     * changing perspective interpolation. */
    const float world_max = 1.0f / 65536.0f;
    bool weapon_range = false;
    SDL_GPUViewport vp = {0, 0, 1024.0f * H.S, 512.0f * H.S, 0, world_max};
    SDL_SetGPUViewport(rp, &vp);
    bool prefill = ray_direct && g_path_tracing && H.variants[H.samples].opaque_depth;
    if (prefill) {
        prefill_world(rp);
        SDL_PushGPUVertexUniformData(H.cmd, 0, vuni, sizeof vuni);
    }
    if (use_groups) {
        unsigned dst=0;
        for (unsigned i=0;i<H.ndraws;i++) {
            if (!grouped[i].count) continue;
            if (spray.count && i==spray.draw) spray.draw=dst;
            H.draws[dst++]=grouped[i];
        }
        H.ndraws=dst;
        use_groups=false;
    }
    /* Keep vertex ranges contiguous for depth submission. The front-to-back
     * colour sort changes draw descriptors only, never the vertex stream. */
    if (has_world_3d && H.direct_page>=0 && g_path_tracing && H.section && H.ndraws>40) front_opaque();
    PipelineSet *set = &H.variants[H.samples];
    bool reflected = !g_disable_light_specular && !g_disable_reflections &&
                     set->reflect_visible && set->reflect_world;
    bool bound_visible = false;
    int cur_blend = -2;
    int cur_s6 = -1;
    int lamp_page=-1, lamp_count=0;
    ForwardLights forward={0};
    bool bound_traced_world = false;
    SDL_GPUTexture *current = NULL, *material = NULL;
    bool cur_depth = false;
    uint32_t cur_pass = 99;
    SDL_Rect scissor = {0};
    for (uint32_t i = 0; i < H.ndraws; i++) {
        DrawCmd *d = &H.draws[i];
        bool weapon = d->layer == LAYER_VIEWMODEL_3D;
        /* SDL 3.4.18 D3D12 checks whether the 2048-entry sampler
         * heap is already full, not whether the entire next table
         * fits. Start a fresh command buffer before a table straddles
         * the end. Preserve colour, MSAA samples, depth and both
         * finished shadow passes. No CPU wait or new scene flush. */
        if (split_material_batch(6)) {
            SDL_EndGPURenderPass(rp);
            if (!SDL_SubmitGPUCommandBuffer(H.cmd))
                fatal("submit draw batch: %s", SDL_GetError());
            H.cmd = NULL;
            ensure_cmd();
            dt.load_op = SDL_GPU_LOADOP_LOAD;
            // Keep a deferred regional resolve deferred across the split.
            if (H.d3d12) ct = vram_target();
            rp = SDL_BeginGPURenderPass(H.cmd, &ct, 1, H.depth ? &dt : NULL);
            SDL_BindGPUVertexBuffers(rp, 0, &vb, 1);
            SDL_SetGPUViewport(rp, &vp);
            scissor = (SDL_Rect){0};
            cur_blend = -2;
            cur_s6 = -1;
            cur_pass = 99;
            current = NULL;
        }
        H.sampler_count += d->image ? 1u : use_s6_any &&
            (d->layer == LAYER_WORLD_3D || weapon || d->layer==LAYER_DRIP || d->layer==LAYER_WATER) ? 6u : 2u;
        if (d->depth && weapon != weapon_range) {
            vp.min_depth = weapon ? 2 * world_max : 0;
            vp.max_depth = weapon ? 1 : world_max;
            SDL_SetGPUViewport(rp, &vp);
            weapon_range = weapon;
        }
        if (d->image) {
            SDL_BindGPUGraphicsPipeline(rp, H.variants[H.samples].image_pipe);
            SDL_PushGPUVertexUniformData(H.cmd, 0, vuni, sizeof vuni);
            SDL_GPUTextureSamplerBinding is = {H.images[d->image - 1], H.image_sampler};
            SDL_BindGPUFragmentSamplers(rp, 0, &is, 1);
            SDL_Rect isc = {d->sx * H.S, d->sy * H.S, d->sw * H.S, d->sh * H.S};
            scissor = isc;
            SDL_SetGPUScissor(rp, &isc);
            SDL_DrawGPUPrimitives(rp, d->count, 1, d->first, 0);
            SDL_BindGPUFragmentSamplers(rp, 0, &ts, 1);
            cur_blend = -2;
            cur_s6 = -1;
            continue;
        }
        int want_s6 = (use_s6_any && ((d->layer == LAYER_WORLD_3D) || d->layer == LAYER_VIEWMODEL_3D))
            ? ((d->layer == LAYER_WORLD_3D) ? 1 : 2) : 0;
        SDL_GPUTexture *texture = d->cached ? d->cached : H.vram_read;
        if (use_s6_any && (d->layer==LAYER_WATER || d->layer==LAYER_DRIP)) want_s6=3;
        bool traced_world = want_s6 == 1 && ray_direct && d->depth && d->blend == -1;
        bool visible = prefill && prefill_draw(d);
        if (traced_world != bound_traced_world || visible != bound_visible) {
            bound_visible = visible;
            bound_traced_world = traced_world;
            cur_blend = -2;
        }
        if ((want_s6 != 0) != (cur_s6 != 0) || texture != current || material != d->material || cur_blend == -2) {
            if (want_s6) {
                SDL_GPUTextureSamplerBinding bindings[6] = {
                    {H.vram_read, H.nearest},
                    {texture, H.texture_sampler},
                    {ray_direct ? H.visibility[(H.direct_count-1)&1] : H.shadow_depth, ray_direct ? H.linear : H.nearest},
                    {ray_direct ? H.direct : H.room_depth, H.nearest},
                    {H.surface_map ? H.surface_map : H.vram_read, H.nearest},
                    {d->material ? d->material : H.vram_read, H.image_sampler}
                };
                if (bound_traced_world) bindings[4] = bindings[5];
                SDL_BindGPUFragmentSamplers(rp, 0, bindings, bound_traced_world ? 5 : 6);
                SDL_BindGPUFragmentStorageBuffers(rp, 0, &H.light_ssbo, 1);
            } else {
                SDL_GPUTextureSamplerBinding bindings[2] = {
                    {H.vram_read, H.nearest},
                    {texture, H.texture_sampler}
                };
                SDL_BindGPUFragmentSamplers(rp, 0, bindings, 2);
            }
            current = texture;
            material = d->material;
        }
        if (want_s6 != cur_s6) {
            if (want_s6) {
                Stage6VertUniform svu;
                memset(&svu, 0, sizeof svu);
                memcpy(svu.light_view_proj, s6->light_view_proj, sizeof svu.light_view_proj);
                svu.vram_size[0] = 1024.0f;
                svu.vram_size[1] = 512.0f;
                memcpy(svu.view_to_world, s6->view_to_world, sizeof svu.view_to_world);
                svu.use_view_proj = 0u;
                SDL_PushGPUVertexUniformData(H.cmd, 0, &svu, sizeof svu);
            } else {
                SDL_PushGPUVertexUniformData(H.cmd, 0, vuni, sizeof vuni);
            }
            cur_s6 = want_s6;
            cur_blend = -2;
            cur_pass = 99;
        }
        int blend=d->blend;
        if (g_effects.particle_lighting && packed && ar_supported() && blend==1 && d->pass==2 &&
            d->layer==LAYER_TRANSPARENT_3D && ar_smoke(H.verts[d->first].info[0],H.verts[d->first].info[1]))
            blend=BLEND_MIST;
        if (blend != cur_blend || d->depth != cur_depth) {
            cur_depth = d->depth;
            SDL_GPUGraphicsPipeline *pipe = want_s6
                ? H.variants[H.samples].s6_pipe[cur_depth][d->blend + 1]
                : H.variants[H.samples].draw_pipe[cur_depth][blend + 1];
            if (want_s6==3) pipe=H.variants[H.samples].water[cur_depth];
            if (bound_traced_world) {
                if (reflected) pipe = bound_visible ? set->reflect_visible : set->reflect_world;
                else pipe = bound_visible ? set->traced_visible : set->traced_world;
            }
            SDL_BindGPUGraphicsPipeline(rp, pipe);
            if (blend==BLEND_MIST) {
                SDL_FColor k={.685f,.685f,.685f,1.f};
                SDL_SetGPUBlendConstants(rp,k);
            } else if (blend == 0) {
                SDL_FColor k = {0.5f, 0.5f, 0.5f, 0.5f};
                SDL_SetGPUBlendConstants(rp, k);
            } else if (d->blend == 3) {
                SDL_FColor k = {0.25f, 0.25f, 0.25f, 0.25f};
                SDL_SetGPUBlendConstants(rp, k);
            }
            cur_blend = blend;
        }
        if (d->pass != cur_pass) {
            if (want_s6) {
                Stage6FragUniform sfu;
                memset(&sfu, 0, sizeof sfu);
                sfu.metric_y = want_s6 != 2 ? s6->metric_y : 1.0f;
                sfu.eye_z = want_s6 != 2 ? s6->eye_z : 0;
                sfu.scale = (float)H.S;
                sfu.ambient_rgb[0] = s6->ambient_rgb[0];
                sfu.ambient_rgb[1] = s6->ambient_rgb[1];
                sfu.ambient_rgb[2] = s6->ambient_rgb[2];
                sfu.specular_strength = (want_s6 == 2) ? 0.44f : 0.50f;
                sfu.fog_rgb[0] = s6->fog_rgb[0];
                sfu.fog_rgb[1] = s6->fog_rgb[1];
                sfu.fog_rgb[2] = s6->fog_rgb[2];
                sfu.fog_start = s6->fog_start;
                sfu.fog_end = s6->fog_end;
                sfu.shadow_near_ratio = STAGE6_LAMP_NEAR / (STAGE6_LAMP_RANGE - STAGE6_LAMP_NEAR);
                memcpy(sfu.cube_axis, s6->cube_axis, sizeof sfu.cube_axis);
                if (g_contrast_lighting && want_s6==1 && ar_rig_emitter(sfu.fog_box)) {
                    sfu.pad0=1.f;
                    for(int j=0;j<3;j++)sfu.cube_axis[j][3]=s6->view_to_world[j][3];
                }
                sfu.lamp_tan_half = tanf(STAGE6_LAMP_FOV * 0.5f);
                sfu.shadow_texel_size = 1.0f / 2048.0f;
                sfu.light_count = s6->light_count;
                sfu.cell_count = want_s6!=2 || g_contrast_lighting ? s6->cell_count : 0;
                if (want_s6==2 && g_contrast_lighting) {
                    sfu.fluid[2]=s6->eye_z;
                    // Probe the player's pivot once per fragment. The muzzle
                    // can extend through walls when very close to a door.
                    for (int j=0;j<3;j++) sfu.cube_axis[j][3]=
                        s6->view_to_world[j][3]+s6->eye_z*s6->view_to_world[j][2];
                }
                sfu.flags = STAGE6_F_ENABLE_LIGHTING;
                if (g_effects.enhanced_materials) sfu.flags|=STAGE6_F_MATERIALS;
                if (packed && want_s6==1)
                    sfu.flags|=512u;
                if (g_contrast_lighting) sfu.flags |= STAGE6_F_CONTRAST;
                if (!g_disable_light_specular) sfu.flags |= STAGE6_F_ENABLE_SPECULAR;
                if (!g_disable_light_specular && !g_disable_reflections) sfu.flags |= STAGE6_F_REFLECTIONS;
                if (want_s6 == 1) {
                    sfu.flags |= STAGE6_F_ENABLE_FOG;
                    if (ray_direct) sfu.flags |= 256u;
                    else if (s6->has_shadow_caster) {
                        sfu.flags |= STAGE6_F_ENABLE_SHADOWS;
                        if (raster_bounce()) sfu.flags |= STAGE6_F_ENABLE_BOUNCE;
                    }
                }
                if (g_contrast_lighting && want_s6!=2 && ar_supported()) {
                    // Continuous phase, independent of the presentation clock.
                    sfu.fluid[0]=water_seconds();
                    if (water.plane) sfu.flags|=STAGE6_F_WATER_PLANE;
                    if (water.tinted) sfu.flags|=STAGE6_F_WATER_TINT;
                    sfu.fluid[1]=water.depth;
                    sfu.fluid[3]=water.height;
                    sfu.fluid[2]=1.f/fmaxf(1,s6->world_to_gte_scale);
                }
                sfu.pass = d->pass;
                if (want_s6==3) {
                    // This pass uses the same forward block as the weapon,
                    // with wake events in place of viewmodel lights.
                    ForwardLights sheet={.base=sfu};
                    memcpy(sheet.lights,&water_events,sizeof water_events);
                    SDL_PushGPUFragmentUniformData(H.cmd,0,&sheet,sizeof sheet);
                } else if (traced_world) {
                    SDL_PushGPUFragmentUniformData(H.cmd,0,&sfu,sizeof sfu);
                } else {
                    if (want_s6==2 && g_effects.enhanced_materials && (sfu.flags&STAGE6_F_REFLECTIONS)) {
                        int page=d->sx/384;
                        if (lamp_page!=page) {
                            lamp_page=page;
                            lamp_count=gun_lights(page,s6,forward.lights);
                            if (g_trace_lighting) {
                                const HwVertex *gun=H.verts+d->first;
                                LOGI("weapon_light","%u %d %d %u %u flags=%x xyz=%.1f,%.1f,%.1f valid=%.1f",
                                    (unsigned)g_gpu_flip_counter,page,lamp_count,s6->light_count,s6->cell_count,
                                    gun->info[0],gun->view_pos[0],gun->view_pos[1],gun->view_pos[2],gun->view_pos[3]);
                            }
                        }
                        sfu.fluid[3]=(float)lamp_count;
                    }
                    forward.base=sfu;
                    SDL_PushGPUFragmentUniformData(H.cmd,0,&forward,sizeof forward);
                }
            } else {
                uint32_t funi[4];
                float sc = (float)H.S;
                memcpy(&funi[0], &sc, 4);
                funi[1] = d->pass;
                funi[2] = funi[3] = 0;
                SDL_PushGPUFragmentUniformData(H.cmd, 0, funi, sizeof funi);
            }
            cur_pass = d->pass;
        }
        SDL_Rect sc = {d->sx * H.S, d->sy * H.S, d->sw * H.S, d->sh * H.S};
        if (sc.x != scissor.x || sc.y != scissor.y || sc.w != scissor.w || sc.h != scissor.h) {
            SDL_SetGPUScissor(rp, &sc);
            scissor = sc;
        }
        SDL_DrawGPUPrimitives(rp, d->count, 1, d->first, 0);
        if (spray.count && d==H.draws+spray.draw)
            SDL_DrawGPUPrimitives(rp,spray.count,1,spray.first,0);
    }
    SDL_EndGPURenderPass(rp);
    if (region.w) {
        SDL_GPUColorTargetInfo out={.texture=H.vram,.load_op=SDL_GPU_LOADOP_LOAD,
                                    .store_op=SDL_GPU_STOREOP_STORE};
        rp=SDL_BeginGPURenderPass(H.cmd,&out,1,NULL);
        SDL_BindGPUGraphicsPipeline(rp,H.region_pipe);
        SDL_SetGPUScissor(rp,&region);
        SDL_GPUTextureSamplerBinding source={H.msaa,H.nearest};
        SDL_BindGPUFragmentSamplers(rp,0,&source,1);
        SDL_DrawGPUPrimitives(rp,3,1,0,0);
        SDL_EndGPURenderPass(rp);
    }
    H.ndraws = 0;
    H.nverts = 0;
}

/* copy the dirty region of the render target into the sampling copy */
static void refresh_read(void) {
    if (!H.dirty)
        return;
    flush_draws();
    ensure_cmd();
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(H.cmd);
    int x = H.dirty_x1 * H.S, y = H.dirty_y1 * H.S;
    int w = (H.dirty_x2 - H.dirty_x1 + 1) * H.S, h = (H.dirty_y2 - H.dirty_y1 + 1) * H.S;
    SDL_GPUTextureLocation s = {.texture = H.vram, .x = (Uint32)x, .y = (Uint32)y};
    SDL_GPUTextureLocation d = {.texture = H.vram_read, .x = (Uint32)x, .y = (Uint32)y};
    SDL_CopyGPUTextureToTexture(cp, &s, &d, (Uint32)w, (Uint32)h, 1, false);
    SDL_EndGPUCopyPass(cp);
    H.dirty = false;
}

/* ------------------------------------------------------------------ */
/* primitive submission                                                */

/* Before a textured draw: if the texels/CLUT it samples were rendered to
 * since the last refresh, flush and refresh the sampling copy. The check
 * uses the primitive's UV bounding box (whole window if a texture window
 * is active). */
static void before_textured(const GpuState *s, uint16_t tpage, uint16_t clut,
                            int umin, int vmin, int umax, int vmax) {
    if (!H.dirty)
        return;
    if (s->tw_mask_x) umin = 0, umax = 255;
    if (s->tw_mask_y) vmin = 0, vmax = 255;
    if (umin < 0) umin = 0;
    if (vmin < 0) vmin = 0;
    if (umax > 255) umax = 255;
    if (vmax > 255) vmax = 255;
    int tx = (tpage & 0xF) * 64, ty = ((tpage >> 4) & 1) * 256;
    int depth = (tpage >> 7) & 3;
    int sh = depth == 0 ? 2 : (depth == 1 ? 1 : 0);
    bool hit = tx + (umax >> sh) >= VRAM_W ||
               dirty_overlaps(tx + (umin >> sh), ty + vmin, tx + (umax >> sh),
                              ty + vmax);
    if (!hit && depth < 2) {
        int cx = (clut & 0x3F) * 16, cy = (clut >> 6) & 0x1FF;
        int end = cx + (depth == 0 ? 15 : 255);
        hit = end >= VRAM_W || dirty_overlaps(cx, cy, end, cy);
    }
    if (hit)
        refresh_read();
}

static void push_draw(SDL_GPUTexture *cached, SDL_GPUTexture *material, RenderLayer layer, bool depth, int blend, uint32_t pass, uint32_t first, uint32_t count,
                      const GpuState *s) {
    int sx = s->area_x1, sy = s->area_y1;
    int sw = s->area_x2 - s->area_x1 + 1, sh = s->area_y2 - s->area_y1 + 1;
    if (sw <= 0 || sh <= 0)
        return;
    if (H.ndraws) {
        DrawCmd *l = &H.draws[H.ndraws - 1];
        if (!l->image && l->cached == cached && l->material == material && l->layer == layer && l->depth == depth && l->blend == blend && l->pass == pass && l->sx == sx && l->sy == sy &&
            l->sw == sw && l->sh == sh && l->first + l->count == first &&
            (!g_effects.particle_lighting || blend!=1 || pass!=2 || layer!=LAYER_TRANSPARENT_3D ||
             ar_smoke(H.verts[first].info[0],H.verts[first].info[1])==
             ar_smoke(H.verts[l->first].info[0],H.verts[l->first].info[1]))) {
            l->count += count;
            return;
        }
    }
    if (H.ndraws >= MAX_DRAWS)
        flush_draws();
    H.draws[H.ndraws++] = (DrawCmd){first, count, blend, pass, sx, sy, sw, sh, depth, layer, cached, material, 0};
}

static uint32_t make_info0(uint16_t tpage, uint32_t flags, const GpuState *s) {
    uint32_t f = 0;
    if (flags & PRIM_TEXTURED) f |= 1;
    if (flags & PRIM_RAW) f |= 2;
    if (flags & PRIM_WEAPON) f |= 4096; /* viewmodel coverage uses the draw projection */
    if (flags & PRIM_SEMI) f |= 4;
    if (s->set_mask) f |= 8;
    if (s->check_mask) f |= 16;
    if (s->dither && H.cfg.video.dithering && (flags & (PRIM_SHADED | PRIM_TEXTURED)) &&
        !(flags & PRIM_RAW)) f |= 32;
    if (H.cfg.video.true_color) f |= 64;
    return (tpage & 0x1FFu) | (f << 16);
}

static uint32_t texwin(const GpuState *s) {
    return (uint32_t)s->tw_mask_x | ((uint32_t)s->tw_mask_y << 5) |
           ((uint32_t)s->tw_off_x << 10) | ((uint32_t)s->tw_off_y << 15);
}

/* The clear happens at the start of a render pass. An earlier fill or
 * HUD draw in this batch does not use depth, so it can share the pass.
 * Flushing it alone resolves the entire multisample VRAM unnecessarily. */
static void queue_depth_clear(void) {
    for (uint32_t i = 0; i < H.ndraws; i++)
        if (H.draws[i].depth) {
            flush_draws();
            break;
        }
    H.depth_clear = true;
}

static SDL_GPUTexture *upload_material(const uint16_t *src, int w, int h);

/* Queue triangles (n vertices, multiple of 3) with PS1 semantics for the
 * semi-transparency passes. */
static void face_normal(HwVertex *v0) {
    HwVertex *v1 = v0+1, *v2 = v0+2;
    if (v0->view_pos[3] > 0.5f && v1->view_pos[3] > 0.5f && v2->view_pos[3] > 0.5f) {
        float e1x = v1->view_pos[0] - v0->view_pos[0];
        float e1y = v1->view_pos[1] - v0->view_pos[1];
        float e1z = v1->view_pos[2] - v0->view_pos[2];
        float e2x = v2->view_pos[0] - v0->view_pos[0];
        float e2y = v2->view_pos[1] - v0->view_pos[1];
        float e2z = v2->view_pos[2] - v0->view_pos[2];
        float nx = e1y * e2z - e1z * e2y;
        float ny = e1z * e2x - e1x * e2z;
        float nz = e1x * e2y - e1y * e2x;
        float nl = sqrtf(nx * nx + ny * ny + nz * nz);
        if (nl > 1e-4f) {
            nx /= nl; ny /= nl; nz /= nl;
            v0->normal[0] = v1->normal[0] = v2->normal[0] = nx;
            v0->normal[1] = v1->normal[1] = v2->normal[1] = ny;
            v0->normal[2] = v1->normal[2] = v2->normal[2] = nz;
        }
    } else {
        /* A missing camera vertex must invalidate the entire
         * triangle, or its shadow stretches toward the clip edge. */
        v0->view_pos[3] = v1->view_pos[3] = v2->view_pos[3] = 0;
    }
}

static void emit(const HwVertex *v, int n, uint32_t flags, uint16_t tpage,
                 const GpuState *s) {
    if (s->check_mask)
        refresh_read();
    RenderLayer layer = classify_layer(flags);
    H.layers[layer]++;
    bool depth = H.depth && g_pgxp && (flags & PRIM_DEPTH_OK) &&
                 (layer == LAYER_WORLD_3D || layer == LAYER_TRANSPARENT_3D ||
                  (layer == LAYER_VIEWMODEL_3D && !(flags & PRIM_SEMI)));
    if (H.ndraws + 2 > MAX_DRAWS)
        flush_draws();
    if (depth && g_trace_pgxp) g_pgxp_stats.depth++;
    if (depth && H.depth_frame != g_gpu_flip_counter) {
        queue_depth_clear();
        H.depth_frame = g_gpu_flip_counter;
    }
    if (H.nverts + (uint32_t)n * 2 > MAX_VERTS)
        flush_draws();
    /* bounding box; clipped near-camera geometry can lie far outside VRAM */
    float fx1 = 4096.0f, fy1 = 4096.0f, fx2 = -4096.0f, fy2 = -4096.0f;
    for (int i = 0; i < n; i++) {
        fx1 = fminf(fx1, v[i].x);
        fy1 = fminf(fy1, v[i].y);
        fx2 = fmaxf(fx2, v[i].x);
        fy2 = fmaxf(fy2, v[i].y);
    }
    int x1 = (int)fmaxf(fx1, -4096.0f), y1 = (int)fmaxf(fy1, -4096.0f);
    int x2 = (int)fminf(fx2, 4096.0f) + 1, y2 = (int)fminf(fy2, 4096.0f) + 1;
    if (x1 < s->area_x1) x1 = s->area_x1;
    if (y1 < s->area_y1) y1 = s->area_y1;
    if (x2 > s->area_x2) x2 = s->area_x2;
    if (y2 > s->area_y2) y2 = s->area_y2;
    if (x1 > x2 || y1 > y2) return; /* outside the draw scissor */
    unsigned passes = TEX_BOTH;
    const PanelSeed *source = NULL;
    SDL_GPUTexture *cached = NULL, *material = NULL;
    if ((flags & PRIM_TEXTURED) && (flags & (PRIM_WORLD | PRIM_WEAPON)) &&
        layer != LAYER_UI_2D && !s->tw_mask_x && !s->tw_mask_y) {
        int w = x2 - x1 + 1, h = y2 - y1 + 1;
        bool prominent = (flags & PRIM_WEAPON) || w >= 64 || h >= 64 || w*h >= 1024;
        bool relief = g_contrast_lighting && !(flags & (PRIM_RAW | PRIM_WS_SPRITE)) &&
                      (layer == LAYER_WORLD_3D || layer == LAYER_VIEWMODEL_3D);
        cached = texcache_lookup(g_vram, tpage, (uint16_t)v->info[1], v->info[3], prominent,
                                  &passes, relief ? upload_material : NULL, &material,
                                  g_contrast_lighting && layer == LAYER_WORLD_3D ? &source : NULL);
    }
    uint32_t first = H.nverts;
    memcpy(&H.verts[H.nverts], v, sizeof(HwVertex) * (size_t)n);
    /* Stage 6: compute camera-space geometric face normals from PGXP view_pos */
    if (g_modern_lighting && (layer == LAYER_WORLD_3D || layer == LAYER_VIEWMODEL_3D ||
                              layer == LAYER_TRANSPARENT_3D)) {
        for (int t = 0; t + 2 < n; t += 3)
            face_normal(H.verts + first + t);
    }
    RebornMaterialTag coating=0;
    if ((g_effects.enhanced_materials || g_effects.water_effects) &&
        g_contrast_lighting && g_modern_lighting && ar_supported() &&
        (flags&PRIM_TEXTURED) && !(flags&PRIM_WS_SPRITE) &&
        (layer==LAYER_WORLD_3D || layer==LAYER_TRANSPARENT_3D ||
         layer==LAYER_VIEWMODEL_3D) && v->view_pos[3]>.5f) {
        if (coating_frame!=g_gpu_flip_counter) {
            ar_section_coatings();
            if (g_effects.water_effects) ar_section_water_tick(ar_section(),g_gpu_flip_counter,&water_events);
            if (g_trace_lighting && water_events.v[0][0]) {
                unsigned n=(unsigned)water_events.v[0][0];
                const float *p=water_events.v[n];
                LOGI("wake","%u %u %.2f %.2f %.2f %.0f",(unsigned)g_gpu_flip_counter,n,p[0],p[2],p[1],p[3]);
            }
            coating_frame=g_gpu_flip_counter;
        }
        coating=layer==LAYER_VIEWMODEL_3D
            ? section_grab_coating(tpage,v->info[1],v->info[3])
            : section_coating(tpage,v->info[1],v->info[3]);
        if (coating==COAT_WATER && (!(flags&PRIM_SEMI) || (tpage&96)!=32)) coating=0;
        if (coating) for(int k=0;k<n;k++) H.verts[first+k].info[0]|=coating;
    }
    if (cached) {
        // Use the pre-light texture classification. The beam cannot turn
        // a white wall into a light or feed back into its own highlights.
        // TPage only occupies bits 0..8. Bits 29..31 already belong
        // to the panel atlas page masks and flashlight casters.
        uint32_t panel = source && source->texels ? 1u<<15 : 0;
        // Bits 13:14 encode a constant nearest alpha class. A mixed tile
        // or a single hole must retain the per-fragment classification.
        if (passes == (TEX_COVERED | TEX_SOLID)) panel |= 0x2000u;
        if (passes == (TEX_COVERED | TEX_BLEND)) panel |= 0x4000u;
        for (int i = 0; i < n; i++)
            H.verts[first + (uint32_t)i].info[0] |= panel | 1u << 23 | (material ? 1u << 25 : 0u) |
                (H.cfg.video.texture_filter == TEX_JINC ? 1u << 24 : 0u);
    }
    /* Full depth extends world depth to more primitives. It still
     * needs the same tie-breaks for blood, markings and trim. */
    if (depth && (flags & PRIM_SEMI) && (flags & PRIM_WORLD) && g_pgxp_world) {
        /* Decals can lie on a subdivided wall or floor. Give them a
         * small reverse-Z bias without changing screen coordinates or
         * the ratios of the perspective weights. Blended texels test
         * against solid geometry but never write depth themselves. */
        for (int i = 0; i < n; i++) H.verts[first + (uint32_t)i].w *= 1023.0f / 1024.0f;
    }
    H.nverts += (uint32_t)n;
    int mode = (tpage >> 5) & 3;
    if (!(flags & PRIM_SEMI)) {
        push_draw(cached, material, layer, depth, -1, 0, first, (uint32_t)n, s);
    } else if (flags & PRIM_TEXTURED) {
        /* Omit only passes whose shader would discard every texel.
         * This also lets adjacent particle triangles share a draw. */
        /* Pass one is solid even on a semi-transparent PS1 material.
         * Sprites and translucent pixels must never cast opaque shadows. */
        if (passes & TEX_SOLID) {
            RenderLayer solid = g_modern_lighting ? classify_layer(flags & ~PRIM_SEMI) : layer;
            push_draw(cached, material, solid, depth, -1, 1, first, (uint32_t)n, s);
        }
        if (passes & TEX_BLEND)
            push_draw(cached, material, coating==COAT_WATER ? LAYER_WATER : layer, depth, mode, 2, first, (uint32_t)n, s);
    } else {
        push_draw(cached, material, layer, depth, mode, 0, first, (uint32_t)n, s);
    }
    mark_dirty(x1, y1, x2, y2);
}

/* widescreen: squash non-GTE geometry back to its original proportions */
static inline float ws_x(const GpuState *s, uint32_t flags, float x) {
    if (flags & (PRIM_WS_2D | PRIM_WS_SPRITE))
        return s->ws_anchor + (x - s->ws_anchor) * g_ws_k;
    return x;
}

static void set_vertex(HwVertex *o, const GVtx *v, uint32_t info0,
                       uint16_t clut, uint32_t tw, bool shaded,
                       const GVtx *flat) {
    if (v->precise) {
        o->x = v->fx;
        o->y = v->fy;
    } else {
        o->x = (float)v->x + 0.5f;
        o->y = (float)v->y + 0.5f;
    }
    memcpy(o->view_pos, v->view_pos, sizeof o->view_pos);
    o->normal[0] = o->normal[1] = o->normal[2] = 0.0f;
    o->w = 1.0f;
    const GVtx *c = shaded ? v : flat;
    o->r = c->r;
    o->g = c->g;
    o->b = c->b;
    o->a = 255;
    o->u = v->grid ? v->grid_u : (float)v->u;
    o->v = v->grid ? v->grid_v : (float)v->v;
    o->info[0] = info0;
    o->info[1] = clut;
    o->info[2] = tw;
    o->info[3] = v->uv_rect;
}

/* Horizontal span limit for the hardware's oversized-primitive rejection.
 * With widescreen the GTE narrows 3D projections by k, so the limit must be
 * applied to the original (unscaled) span: otherwise near-camera polygons
 * that the PS1 discards would be drawn as long stretched "explosions". */
static inline int span_limit_x(uint32_t flags) {
    if (g_ws_enabled && !(flags & (PRIM_WS_2D | PRIM_WS_SPRITE | PRIM_WS_FULL)))
        return (int)(1024.0f * g_ws_k);
    return 1024;
}

/* PGXP: perspective depth for the vertex shader (any positive scale
 * works; keep w around 1..256) */
static inline float persp_w(float depth) {
    return depth * (1.0f / 64.0f) + 0.001f;
}

/* A vertex of a triangle being clipped: homogeneous position and the
 * attributes, all of which vary linearly in 3D. */
typedef struct {
    float x, y, w;
    float u, v, r, g, b, view_pos[4];
} ClipVtx;

static ClipVtx clip_lerp(const ClipVtx *a, const ClipVtx *b, float t) {
    ClipVtx o;
    o.x = a->x + (b->x - a->x) * t;
    o.y = a->y + (b->y - a->y) * t;
    o.w = a->w + (b->w - a->w) * t;
    o.u = a->u + (b->u - a->u) * t;
    o.v = a->v + (b->v - a->v) * t;
    o.r = a->r + (b->r - a->r) * t;
    o.g = a->g + (b->g - a->g) * t;
    for (int i = 0; i < 3; i++)
        o.view_pos[i] = a->view_pos[i] + (b->view_pos[i] - a->view_pos[i]) * t;
    o.view_pos[3] = a->view_pos[3] * b->view_pos[3];
    o.b = a->b + (b->b - a->b) * t;
    return o;
}

/* Sutherland-Hodgman against the near plane w = PGXP_NEAR: a triangle
 * becomes nothing, a triangle or a quad. */
static int clip_near(const ClipVtx in[3], ClipVtx out[4]) {
    int n = 0;
    for (int i = 0; i < 3; i++) {
        const ClipVtx *a = &in[i], *b = &in[(i + 1) % 3];
        bool ain = a->w >= PGXP_NEAR, bin = b->w >= PGXP_NEAR;
        if (ain)
            out[n++] = *a;
        if (ain != bin) {
            out[n] = clip_lerp(a, b, (PGXP_NEAR - a->w) / (b->w - a->w));
            out[n++].w = PGXP_NEAR;
        }
    }
    return n;
}

static inline uint8_t clip_color(float c) {
    return (uint8_t)(c < 0.0f ? 0 : c > 255.0f ? 255 : (int)(c + 0.5f));
}

static void grid_order(HwVertex v[3], uint16_t page, uint16_t clut);

/* A triangle whose vertices are all tracked GTE projections, at least one
 * of them at or behind the near plane or far off-screen. The GTE clamps
 * such vertices, so the PS1 (and the integer path below) draws them at
 * garbage positions with affine texturing: near walls at the screen edge
 * smear and bend. Clipped in homogeneous space, the visible part is an
 * exact projection, drawn with perspective-correct texturing. */
static void hw_triangle_clipped(const GpuState *s, const GVtx v[3],
                                uint32_t flags, uint16_t clut, uint16_t tpage,
                                uint32_t info0, uint32_t tw, bool surface) {
    bool shaded = flags & PRIM_SHADED;
    ClipVtx in[3], out[4];
    for (int i = 0; i < 3; i++) {
        const GVtx *c = shaded ? &v[i] : &v[0];
        in[i] = (ClipVtx){v[i].hx, v[i].hy, v[i].hw,
                          v[i].grid ? v[i].grid_u : (float)v[i].u,
                          v[i].grid ? v[i].grid_v : (float)v[i].v,
                          (float)c->r, (float)c->g, (float)c->b, {0}};
        memcpy(in[i].view_pos, v[i].view_pos, sizeof in[i].view_pos);
    }
    int n = clip_near(in, out);
    if (n < 3)
        return;
    HwVertex hv[6];
    int m = 0;
    for (int k = 1; k + 1 < n; k++) {
        const int idx[3] = {0, k, k + 1};
        for (int j = 0; j < 3; j++) {
            const ClipVtx *c = &out[idx[j]];
            HwVertex *o = &hv[m++];
            memcpy(o->view_pos, c->view_pos, sizeof o->view_pos);
            o->normal[0] = o->normal[1] = o->normal[2] = 0.0f;
            o->x = c->x / c->w;
            o->y = c->y / c->w;
            o->w = persp_w(c->w);
            o->r = clip_color(c->r);
            o->g = clip_color(c->g);
            o->b = clip_color(c->b);
            o->a = 255;
            o->u = c->u;
            o->v = c->v;
            o->info[0] = info0;
            o->info[1] = clut;
            o->info[2] = tw;
            o->info[3] = v->uv_rect;
        }
    }
    if (surface && (flags & (PRIM_SEMI | PRIM_TEXTURED)) == PRIM_TEXTURED)
        for (int k = 0; k < m; k += 3) grid_order(hv + k, tpage, clut);
    emit(hv, m, flags, tpage, s);
}

/* A GT4 and its backing can independently switch between a single quad
 * and a subdivided grid. Keep both in the same ordering domain, even
 * after clipping. Requiring a grid on both loses most small placards.
 * The guest draws both at exactly the same world depth. Perspective
 * interpolation on different subdivisions can reverse that tie from one
 * pixel to the next. Match the reciprocal-depth plane of the first grid
 * and use guest material order only for surfaces on the same plane. */
static void grid_order(HwVertex v[3], uint16_t page, uint16_t clut) {
    if (H.plane_frame != g_gpu_flip_counter) {
        H.plane_frame = g_gpu_flip_counter;
        H.plane_count = 0;
    }
    double x = v[0].x, y = v[0].y;
    double z = 1.0 / (v[0].w - 0.001);
    for (unsigned i = H.plane_count; i && H.plane_count - i < GRID_PLANES; i--) {
        GridPlane *p = &H.planes[(i-1) % GRID_PLANES];
        if (fabs((p->a*x + p->b*y + p->c) - z) > z * 0.00001) continue;
        int k;
        for (k = 1; k < 3; k++) {
            double q = p->a*v[k].x + p->b*v[k].y + p->c;
            if (fabs(q*(v[k].w - 0.001) - 1.0) > 0.00001) break;
        }
        if (k != 3) continue;
        if (p->page != page || p->clut != clut || p->rect != v->info[3]) {
            if (p->order < 32) p->order++;
            p->page = page;
            p->clut = clut;
            p->rect = v->info[3];
        }
        /* A common scale leaves UV ratios unchanged. */
        for (k = 0; k < 3; k++) v[k].w *= 1.0f - p->order / 65536.0f;
        return;
    }
    double dx = v[1].x-x, dy = v[1].y-y, ex = v[2].x-x, ey = v[2].y-y;
    double area = dx*ey - dy*ex;
    if (fabs(area) < 1.0) return;
    double dz = 1.0 / (v[1].w - 0.001) - z, ez = 1.0 / (v[2].w - 0.001) - z;
    double a = (dz*ey - dy*ez) / area, b = (dx*ez - dz*ex) / area;
    H.planes[H.plane_count++ % GRID_PLANES] =
        (GridPlane){a,b,z-a*x-b*y,page,clut,v->info[3],0};
}



static void hw_triangle(const GpuState *s, const GVtx v[3], uint32_t flags,
                        uint16_t clut, uint16_t tpage) {
    int lim = span_limit_x(flags);
    /* The PS1 rejects oversized triangles; that also discards garbage from
     * vertices behind the camera. Triangles whose vertices are all tracked
     * projections (PGXP) are exact and are drawn whole (clipped at the near
     * plane), with the GPU clipping them to the screen. */
    if (g_trace_pgxp) {
        g_pgxp_stats.precise[v[0].precise + v[1].precise + v[2].precise]++;
        int tagged = v[0].tracked + v[1].tracked + v[2].tracked;
        g_pgxp_stats.tracked[tagged]++;
        for (int k = 0; k < 3; k++) {
            if (v[k].tracked && !v[k].precise) {
                if (v[k].hw < PGXP_NEAR) g_pgxp_stats.behind++;
                else g_pgxp_stats.distant++;
            }
            if (!v[k].tracked && tagged)
                LOGI("lost", "%u %d %d %d %d %u %d", (unsigned)g_gpu_frame_counter+1,
                     v[k].x - s->off_x, v[k].y - s->off_y, v[k].u, v[k].v, flags, tagged);
        }
    }
    bool all_precise = v[0].precise && v[1].precise && v[2].precise;
    bool all_tracked = v[0].tracked && v[1].tracked && v[2].tracked;
    for (int i = 0; i < 3 && !all_tracked; i++) {
        int j = (i + 1) % 3;
        if (abs(v[i].x - v[j].x) >= lim || abs(v[i].y - v[j].y) >= 512) {
            if (g_trace_pgxp)
                g_pgxp_stats.span++;
            static unsigned long n;
            if (abs(v[i].x - v[j].x) < 1024 && abs(v[i].y - v[j].y) < 512 && (++n & 63) == 1)
                LOGD("render", "rejected widened near-camera triangle (span %d, total %lu)",
                     abs(v[i].x - v[j].x), n);
            return;
        }
    }
    if (!(flags & PRIM_TEXTURED) && hd_screen_is_active()) {
        int x0 = v[0].x, x1 = v[0].x, y0 = v[0].y, y1 = v[0].y;
        for (int i = 1; i < 3; i++) {
            if (v[i].x < x0) x0 = v[i].x;
            if (v[i].x > x1) x1 = v[i].x;
            if (v[i].y < y0) y0 = v[i].y;
            if (v[i].y > y1) y1 = v[i].y;
        }
        if ((int)v[0].g > (int)v[0].r + 24 && (int)v[0].g > (int)v[0].b + 24)
            hd_screen_note_bar_rect(x0, y0, x1 - x0, y1 - y0);
    }
    if (flags & PRIM_TEXTURED) {
        int umin = 255, vmin = 255, umax = 0, vmax = 0;
        for (int i = 0; i < 3; i++) {
            if (v[i].u < umin) umin = v[i].u;
            if (v[i].u > umax) umax = v[i].u;
            if (v[i].v < vmin) vmin = v[i].v;
            if (v[i].v > vmax) vmax = v[i].v;
        }
        before_textured(s, tpage, clut, umin, vmin, umax, vmax);
    }
    uint32_t info0 = make_info0(tpage, flags, s);
    uint32_t tw = texwin(s);
    /* Independently packed sprite axes can have an estimated Z.
     * Only the opt-in experimental path should write that into depth. */
    bool surface = g_pgxp_world && (flags & PRIM_WORLD) && !(flags & PRIM_WS_SPRITE);
    for (int i = 0; i < 3 && surface; i++)
        surface = v[i].view_pos[3] || v[i].grid;
    if (g_trace_pgxp && (flags & PRIM_SEMI) && (flags & PRIM_WORLD)) {
        g_pgxp_stats.semi++;
        if (all_tracked && surface) {
            g_pgxp_stats.semi_surface++;
            if (flags & PRIM_TEXTURED) g_pgxp_stats.semi_tex++;
        }
    }
    if (all_tracked && (g_pgxp_depth || surface ||
        (g_pgxp_world && (flags & PRIM_WEAPON) && !(flags & PRIM_SEMI))))
        flags |= PRIM_DEPTH_OK;
    if (all_tracked && !all_precise) {
        if (g_trace_pgxp)
            g_pgxp_stats.clipped++;
        hw_triangle_clipped(s, v, flags, clut, tpage, info0, tw, surface);
        return;
    }
    HwVertex hv[3];
    for (int i = 0; i < 3; i++) {
        set_vertex(&hv[i], &v[i], info0, clut, tw, flags & PRIM_SHADED, &v[0]);
        hv[i].x = ws_x(s, flags, hv[i].x);
        if (flags & PRIM_WS_FULL) {
            hv[i].x -= 0.5f;
            hv[i].y -= 0.5f;
        }
        if (all_precise)
            hv[i].w = persp_w(v[i].fz);
    }
    if (surface && all_tracked && !(flags & PRIM_SEMI)) {
        /* The arrow decal is coincident with its backing even when
         * either GT4 switches between 1, 4 and 16 quads. It must win
         * the tie independently of packet order and grid subdivision. */
        DepthTile tile = (flags & PRIM_TEXTURED) && !s->tw_mask_x && !s->tw_mask_y
            ? ar_depth_tile(tpage, v[0].uv_rect) : TILE_OTHER;
        if (tile == TILE_SIGN) {
            /* Outrank even the last of the 32 grid layers. */
            for (int k = 0; k < 3; k++) {
                hv[k].info[0] |= 1u << 27; /* Painted directional sign. */
                hv[k].w *= 1.0f - 33.0f / 65536.0f;
            }
        } else if (tile == TILE_OTHER && (flags & PRIM_TEXTURED)) {
            grid_order(hv, tpage, clut);
        }
        /* Mirrored 8x32 ladder strips overlap at their ends. Break
         * the tie in the same vertical direction on both faces. */
        if (all_precise && (tile == TILE_RAIL || tile == TILE_RAIL_SIDE)) {
            /* Use the long V edge (equal U) to determine orientation
             * on both triangles. A percentage tilt grows with distance
             * and pushes the far strip through its backing. Limit the
             * tie break to a few GTE units even on distant ladders. */
            int a = hv[0].u == hv[1].u ? 0 : 2;
            int b = hv[a].u == hv[1].u ? 1 : 0;
            bool upright = (hv[a].y - hv[b].y) * (hv[a].v - hv[b].v) > 0;
            float amount = tile == TILE_RAIL_SIDE ? 0.00032f : 0.00016f;
            float center = ((v[0].uv_rect >> 8) & 255) + 15.5f;
            for (int k = 0; k < 3; k++) {
                hv[k].info[0] |= 1u << 26; /* Thin, overlapping ladder trim. */
                float vdist = (hv[k].v - center) * (upright ? 1.0f : -1.0f);
                hv[k].w += vdist * amount * fminf(hv[k].w, 19.0f);
            }
        }
    }
    emit(hv, 3, flags, tpage, s);
}

static void hw_rect(const GpuState *s, const GVtx *v, int w, int h,
                    uint32_t flags, uint16_t clut) {
    if (!(flags & PRIM_TEXTURED) && hd_screen_is_active())
        hd_screen_note_bar_rect(v->x, v->y, w, h);
    uint16_t tpage = s->tpage;
    if (flags & PRIM_TEXTURED) {
        int u0 = v->u, v0 = v->v;
        int u1 = s->rect_flip_x ? u0 - w + 1 : u0 + w - 1;
        int v1 = s->rect_flip_y ? v0 - h + 1 : v0 + h - 1;
        bool wrap = u1 > 255 || u1 < 0 || v1 > 255 || v1 < 0;
        before_textured(s, tpage, clut, wrap ? 0 : (u0 < u1 ? u0 : u1),
                        wrap ? 0 : (v0 < v1 ? v0 : v1),
                        wrap ? 255 : (u0 > u1 ? u0 : u1),
                        wrap ? 255 : (v0 > v1 ? v0 : v1));
    }
    uint32_t info0 = make_info0(tpage, flags, s);
    uint32_t tw = texwin(s);
    float bias = (flags & PRIM_WS_FULL) ? 0.0f : 0.5f;
    float x0 = (float)v->x + bias, y0 = (float)v->y + bias;
    float x1 = x0 + (float)w, y1 = y0 + (float)h;
    x0 = ws_x(s, flags, x0);
    x1 = ws_x(s, flags, x1);
    float u0 = (float)v->u, v0 = (float)v->v;
    float u1 = s->rect_flip_x ? u0 - (float)w + 1.0f : u0 + (float)w;
    float v1 = s->rect_flip_y ? v0 - (float)h + 1.0f : v0 + (float)h;
    if (s->rect_flip_x) u0 += 1.0f;
    if (s->rect_flip_y) v0 += 1.0f;
    HwVertex q[6] = {0};
    const float px[6] = {x0, x1, x0, x1, x1, x0};
    const float py[6] = {y0, y0, y1, y0, y1, y1};
    const float pu[6] = {u0, u1, u0, u1, u1, u0};
    const float pv[6] = {v0, v0, v1, v0, v1, v1};
    for (int i = 0; i < 6; i++) {
        q[i].x = px[i];
        q[i].y = py[i];
        q[i].r = v->r, q[i].g = v->g, q[i].b = v->b, q[i].a = 255;
        q[i].u = pu[i];
        q[i].v = pv[i];
        q[i].info[0] = info0;
        q[i].info[1] = clut;
        q[i].info[2] = tw;
        q[i].info[3] = 0;
        q[i].w = 1.0f;
    }
    emit(q, 6, flags, tpage, s);
}

static void hw_line(const GpuState *s, const GVtx *a, const GVtx *b,
                    uint32_t flags) {
    int dx = b->x - a->x, dy = b->y - a->y;
    if (abs(dx) >= span_limit_x(flags) || abs(dy) >= 512)
        return;
    /* expand into a one-pixel wide quad */
    float ax = ws_x(s, flags, (float)a->x + 0.5f), ay = (float)a->y + 0.5f;
    float bx = ws_x(s, flags, (float)b->x + 0.5f), by = (float)b->y + 0.5f;
    float ox, oy;
    if (abs(dx) >= abs(dy)) {
        ox = 0.0f, oy = 0.5f;
        if (dx >= 0) bx += 1.0f; else ax += 1.0f;
    } else {
        ox = 0.5f, oy = 0.0f;
        if (dy >= 0) by += 1.0f; else ay += 1.0f;
    }
    uint32_t info0 = make_info0(s->tpage, flags & ~(uint32_t)PRIM_TEXTURED, s);
    bool shaded = flags & PRIM_SHADED;
    HwVertex q[6] = {0};
    const GVtx *cv[6] = {a, b, a, b, b, a};
    const float px[6] = {ax - ox, bx - ox, ax + ox, bx - ox, bx + ox, ax + ox};
    const float py[6] = {ay - oy, by - oy, ay + oy, by - oy, by + oy, ay + oy};
    for (int i = 0; i < 6; i++) {
        const GVtx *c = shaded ? cv[i] : a;
        q[i].x = px[i];
        q[i].y = py[i];
        q[i].r = c->r, q[i].g = c->g, q[i].b = c->b, q[i].a = 255;
        q[i].u = q[i].v = 0;
        q[i].info[0] = info0;
        q[i].info[1] = 0;
        q[i].info[2] = 0;
        q[i].info[3] = 0;
        q[i].w = 1.0f;
    }
    emit(q, 6, flags & ~(uint32_t)PRIM_TEXTURED, s->tpage, s);
}

/* ------------------------------------------------------------------ */
/* VRAM operations                                                     */

extern const GpuBackend g_gpu_sw;

/* draw a native-resolution rectangle of the upload texture into vram and
 * mirror it into vram_read */
static void blit_upload(int x, int y, int w, int h, bool setmask, bool from_copy) {
    ensure_cmd();
    BlitVertex q[6];
    float x0 = (float)x, y0 = (float)y, x1 = (float)(x + w), y1 = (float)(y + h);
    const float px[6] = {x0, x1, x0, x1, x1, x0};
    const float py[6] = {y0, y0, y1, y0, y1, y1};
    for (int i = 0; i < 6; i++) {
        q[i].x = px[i];
        q[i].y = py[i];
        q[i].u = from_copy ? (px[i] - x0) * (float)H.S : px[i];
        q[i].v = from_copy ? (py[i] - y0) * (float)H.S : py[i];
    }
    uint32_t at;
    bool cycle;
    uint8_t *p = stage_map(H.vtb, &H.vtb_off, VTB_SIZE, sizeof q, 256, &at, &cycle);
    memcpy(p, q, sizeof q);
    SDL_UnmapGPUTransferBuffer(H.dev, H.vtb);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(H.cmd);
    SDL_GPUTransferBufferLocation src = {H.vtb, at};
    SDL_GPUBufferRegion dst = {H.vbuf, at, sizeof q};
    SDL_UploadToGPUBuffer(cp, &src, &dst, cycle);
    SDL_EndGPUCopyPass(cp);

    SDL_GPUColorTargetInfo ct = vram_target();
    /* A plain VRAM copy samples the already resolved source in H.tmp.
     * Every covered MSAA sample receives the same texel. Keep writing
     * those samples for subsequent blends, but update the single-sample
     * atlas from the same snapshot instead of resolving all 1024x512
     * scaled pixels again (even for a two-pixel copy). A forced mask
     * changes alpha in the shader and still needs the ordinary resolve. */
    bool copy_resolved = H.msaa && from_copy && !setmask;
    if (copy_resolved) {
        ct.resolve_texture = NULL;
        ct.store_op = SDL_GPU_STOREOP_STORE;
    }
    SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(H.cmd, &ct, 1, NULL);
    SDL_BindGPUGraphicsPipeline(rp, H.variants[H.samples].blit_pipe);
    SDL_GPUBufferBinding vb = {H.vbuf, at};
    SDL_BindGPUVertexBuffers(rp, 0, &vb, 1);
    SDL_GPUTextureSamplerBinding ts = {from_copy ? H.tmp : H.upload, H.nearest};
    SDL_BindGPUFragmentSamplers(rp, 0, &ts, 1);
    float vuni[4] = {1024.0f, 512.0f, 0, 0};
    SDL_PushGPUVertexUniformData(H.cmd, 0, vuni, sizeof vuni);
    float buni[4] = {setmask ? 1.0f : 0.0f, 0, 0, 0};
    SDL_PushGPUFragmentUniformData(H.cmd, 0, buni, sizeof buni);
    SDL_GPUViewport vp = {0, 0, 1024.0f * H.S, 512.0f * H.S, 0, 1};
    SDL_SetGPUViewport(rp, &vp);
    H.sampler_count++;
    SDL_DrawGPUPrimitives(rp, 6, 1, 0, 0);
    SDL_EndGPURenderPass(rp);

    cp = SDL_BeginGPUCopyPass(H.cmd);
    SDL_GPUTextureLocation s = {.texture = H.vram, .x = (Uint32)(x * H.S), .y = (Uint32)(y * H.S)};
    SDL_GPUTextureLocation d = {.texture = H.vram_read, .x = (Uint32)(x * H.S), .y = (Uint32)(y * H.S)};
    if (copy_resolved) {
        SDL_GPUTextureLocation snapshot = {.texture = H.tmp};
        SDL_CopyGPUTextureToTexture(cp, &snapshot, &s, (Uint32)(w * H.S), (Uint32)(h * H.S), 1, false);
        s = snapshot;
    }
    SDL_CopyGPUTextureToTexture(cp, &s, &d, (Uint32)(w * H.S), (Uint32)(h * H.S), 1, false);
    SDL_EndGPUCopyPass(cp);
}

/* upload a native rect (no wrap) from g_vram into the GPU textures */
static void upload_rect(int x, int y, int w, int h, bool setmask) {
    if (w <= 0 || h <= 0)
        return;
    texcache_write(x, y, w, h, false);
    ensure_cmd();
    uint32_t at;
    /* 512: D3D12's texture upload offset alignment */
    uint8_t *p = stage_map(H.tex_tb, &H.tex_off, TEX_TB_SIZE, (uint32_t)(w * h * 4), 512, &at, NULL);
    for (int j = 0; j < h; j++) {
        const uint16_t *row = &g_vram[(y + j) * VRAM_W + x];
        uint8_t *o = p + (size_t)j * (size_t)w * 4;
        for (int i = 0; i < w; i++)
            rgba_from16(row[i], o + i * 4);
    }
    SDL_UnmapGPUTransferBuffer(H.dev, H.tex_tb);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(H.cmd);
    SDL_GPUTextureTransferInfo ti = {H.tex_tb, at, (Uint32)w, (Uint32)h};
    SDL_GPUTextureRegion r = {.texture = H.upload, .x = (Uint32)x, .y = (Uint32)y,
                              .w = (Uint32)w, .h = (Uint32)h, .d = 1};
    SDL_UploadToGPUTexture(cp, &ti, &r, false);
    SDL_EndGPUCopyPass(cp);
    blit_upload(x, y, w, h, setmask, false);
}

static void upload_wrapped(int x, int y, int w, int h, bool setmask) {
    int w1 = x + w > VRAM_W ? VRAM_W - x : w;
    int h1 = y + h > VRAM_H ? VRAM_H - y : h;
    upload_rect(x, y, w1, h1, setmask);
    if (w1 < w)
        upload_rect(0, y, w - w1, h1, setmask);
    if (h1 < h) {
        upload_rect(x, 0, w1, h - h1, setmask);
        if (w1 < w)
            upload_rect(0, 0, w - w1, h - h1, setmask);
    }
}

static void hw_vram_sync(int x, int y, int w, int h);

static void hw_vram_write(const GpuState *s, int x, int y, int w, int h,
                          const uint16_t *data) {
    flush_draws();
    if (s->check_mask)
        hw_vram_sync(0, 0, VRAM_W, VRAM_H);
    /* keep the CPU shadow current, then upload from it */
    g_gpu_sw.vram_write(s, x, y, w, h, data);
    upload_wrapped(x, y, w, h, false);
    hd_screen_note_vram_write(x, y, w, h);
}

static void hw_fill(int x, int y, int w, int h, uint16_t color) {
    if (hd_screen_is_active())
        hd_screen_note_bar_rect(x, y, w, h);
    if (w >= 256 && h >= 128) {
        if (H.depth) queue_depth_clear();
        H.plane_count = 0;
        H.shadow_clear = true;
    }
    g_gpu_sw.fill(x, y, w, h, color);
    /* a fill ignores draw area and mask: queue an untextured quad */
    GpuState full = {0};
    full.area_x2 = 1023;
    full.area_y2 = 511;
    uint8_t c[4];
    rgba_from16(color, c);
    int pieces[4][4];
    int n = 0;
    int w1 = x + w > VRAM_W ? VRAM_W - x : w;
    int h1 = y + h > VRAM_H ? VRAM_H - y : h;
    pieces[n][0] = x, pieces[n][1] = y, pieces[n][2] = w1, pieces[n][3] = h1, n++;
    if (w1 < w) { pieces[n][0] = 0, pieces[n][1] = y, pieces[n][2] = w - w1, pieces[n][3] = h1, n++; }
    if (h1 < h) {
        pieces[n][0] = x, pieces[n][1] = 0, pieces[n][2] = w1, pieces[n][3] = h - h1, n++;
        if (w1 < w) { pieces[n][0] = 0, pieces[n][1] = 0, pieces[n][2] = w - w1, pieces[n][3] = h - h1, n++; }
    }
    for (int k = 0; k < n; k++) {
        float x0 = (float)pieces[k][0], y0 = (float)pieces[k][1];
        float x1 = x0 + (float)pieces[k][2], y1 = y0 + (float)pieces[k][3];
        HwVertex q[6] = {0};
        const float px[6] = {x0, x1, x0, x1, x1, x0};
        const float py[6] = {y0, y0, y1, y0, y1, y1};
        for (int i = 0; i < 6; i++) {
            memset(&q[i], 0, sizeof q[i]);
            q[i].x = px[i];
            q[i].y = py[i];
            q[i].r = c[0], q[i].g = c[1], q[i].b = c[2], q[i].a = 255;
            q[i].w = 1.0f;
        }
        /* Fills have exact integer bounds. The generic triangle padding
         * would mark two extra columns on the next texture page dirty,
         * forcing a VRAM readback in the middle of every other scene.
         * That lights the room before its moving casters are submitted. */
        full.area_x1 = pieces[k][0];
        full.area_y1 = pieces[k][1];
        full.area_x2 = pieces[k][0] + pieces[k][2] - 1;
        full.area_y2 = pieces[k][1] + pieces[k][3] - 1;
        emit(q, 6, 0, 0, &full);
    }
}

static void hw_vram_copy(const GpuState *s, int sx, int sy, int dx, int dy,
                         int w, int h) {
    flush_draws();
    bool wrapped = sx + w > VRAM_W || sy + h > VRAM_H ||
                   dx + w > VRAM_W || dy + h > VRAM_H;
    if (wrapped || s->check_mask)
        hw_vram_sync(0, 0, VRAM_W, VRAM_H);
    g_gpu_sw.vram_copy(s, sx, sy, dx, dy, w, h);
    if (wrapped || s->check_mask) {
        upload_wrapped(dx, dy, w, h, false);
        return;
    }
    texcache_copy(sx, sy, w, h, dx, dy);
    if (w > H.tmp_w || h > H.tmp_h) {
        if (H.tmp)
            SDL_ReleaseGPUTexture(H.dev, H.tmp);
        if (w > H.tmp_w) H.tmp_w = w;
        if (h > H.tmp_h) H.tmp_h = h;
        H.tmp = make_texture(H.tmp_w * H.S, H.tmp_h * H.S, SDL_GPU_TEXTUREUSAGE_SAMPLER);
    }
    ensure_cmd();
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(H.cmd);
    SDL_GPUTextureLocation a = {.texture = H.vram, .x = (Uint32)(sx * H.S), .y = (Uint32)(sy * H.S)};
    SDL_GPUTextureLocation t = {.texture = H.tmp, .x = 0, .y = 0};
    SDL_CopyGPUTextureToTexture(cp, &a, &t, (Uint32)(w * H.S), (Uint32)(h * H.S), 1, false);
    if (H.msaa || s->set_mask) {
        SDL_EndGPUCopyPass(cp);
        blit_upload(dx, dy, w, h, s->set_mask, true);
        return;
    }
    SDL_GPUTextureLocation d = {.texture = H.vram, .x = (Uint32)(dx * H.S), .y = (Uint32)(dy * H.S)};
    SDL_CopyGPUTextureToTexture(cp, &t, &d, (Uint32)(w * H.S), (Uint32)(h * H.S), 1, false);
    SDL_GPUTextureLocation r = {.texture = H.vram_read, .x = (Uint32)(dx * H.S), .y = (Uint32)(dy * H.S)};
    SDL_CopyGPUTextureToTexture(cp, &t, &r, (Uint32)(w * H.S), (Uint32)(h * H.S), 1, false);
    SDL_EndGPUCopyPass(cp);
}

/* read back a VRAM region into the CPU shadow (for GPUREAD transfers) */
static void hw_vram_sync(int x, int y, int w, int h) {
    flush_draws();
    if (x + w > VRAM_W) w = VRAM_W - x;
    if (y + h > VRAM_H) h = VRAM_H - y;
    if (w <= 0 || h <= 0)
        return;
    /* Bound transient readback even at 8x. */
    int rows = (16 * 1024 * 1024) / (4 * w * H.S * H.S);
    if (h > rows) {
        while (h > 0) {
            hw_vram_sync(x, y, w, h < rows ? h : rows);
            y += rows;
            h -= rows;
        }
        return;
    }
    ensure_download(w * H.S, h * H.S);
    ensure_cmd();
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(H.cmd);
    SDL_GPUTextureRegion r = {.texture = H.vram, .x = (Uint32)(x * H.S), .y = (Uint32)(y * H.S),
                              .w = (Uint32)(w * H.S), .h = (Uint32)(h * H.S), .d = 1};
    SDL_GPUTextureTransferInfo ti = {H.dl_tb, 0, (Uint32)(w * H.S), (Uint32)(h * H.S)};
    SDL_DownloadFromGPUTexture(cp, &r, &ti);
    SDL_EndGPUCopyPass(cp);
    SDL_GPUFence *f = SDL_SubmitGPUCommandBufferAndAcquireFence(H.cmd);
    H.cmd = NULL;
    SDL_WaitForGPUFences(H.dev, true, &f, 1);
    SDL_ReleaseGPUFence(H.dev, f);
    const uint8_t *p = SDL_MapGPUTransferBuffer(H.dev, H.dl_tb, false);
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            g_vram[(y + j) * VRAM_W + x + i] =
                from_rgba(p + ((size_t)(j * H.S) * (size_t)(w * H.S) + (size_t)(i * H.S)) * 4);
    SDL_UnmapGPUTransferBuffer(H.dev, H.dl_tb);
}

/* a save state replaced g_vram: drop queued drawing and upload all of it
 * (at native resolution; the game redraws its frame right away) */
static void hw_vram_reload(void) {
    free(scene);
    scene = NULL;
    H.ndraws = 0;
    H.nverts = 0;
    H.depth_clear = true;
    H.plane_count = 0;
    H.shadow_clear = true;
    H.loading_fields=0;
    H.map=H.air.count=H.direct_count=H.path_count=H.probe_phase=0;
    memset(H.world,0,sizeof H.world);
    H.receivers[0].valid=H.receivers[1].valid=false;
    upload_rect(0, 0, VRAM_W, VRAM_H, false);
    H.dirty = false;
#ifdef __linux__
    // A save may resume just as a door opens. Prime nearby models while
    // playback is still stopped, before platform_state_loaded resets time.
    if (g_legacy_60 && g_rt_hardware && g_path_tracing && g_contrast_lighting &&
        ar_supported() && legacy_gameplay() && ar_phase()==2) {
        ModelCursor local={0};
        TextureKey key;
        ar_section_prioritize_models(&local,true);
        texcache_restoring(true);
        for (unsigned i=0;i<2400 && texcache_spare();++i) {
            if (!ar_section_next_texture(&local,&key,false) || local.group>=local.resident_count) break;
            texcache_prefetch(g_vram,key,upload_material);
        }
        texcache_restoring(false);
    }
#endif
}

static void hw_image_quad(const GpuState *s, int image, const float xy[8], const float uv[8],
                          uint32_t flags, const uint8_t rgba[4]) {
    int sw = s->area_x2 - s->area_x1 + 1, sh = s->area_y2 - s->area_y1 + 1;
    if (image < 0 || image >= H.nimages || sw <= 0 || sh <= 0)
        return;
    if (H.nverts + 6 > MAX_VERTS || H.ndraws >= MAX_DRAWS)
        flush_draws();
    static const int order[6] = {0, 1, 2, 1, 2, 3};
    uint32_t first = H.nverts;
    for (int i = 0; i < 6; i++) {
        int k = order[i];
        H.verts[H.nverts++] = (HwVertex){.x = ws_x(s, flags, xy[k * 2]), .y = xy[k * 2 + 1],
                                         .r = rgba[0], .g = rgba[1], .b = rgba[2], .a = rgba[3],
                                         .u = uv[k * 2], .v = uv[k * 2 + 1], .w = 1.0f};
    }
    H.draws[H.ndraws++] = (DrawCmd){first, 6, -1, 0, s->area_x1, s->area_y1, sw, sh, false, LAYER_UI_2D, NULL, NULL, image + 1};
    mark_dirty(s->area_x1, s->area_y1, s->area_x2, s->area_y2);
}

/* Each 4x input texel can be expanded sixteen times, including
 * repeated palette colours. Precompute the exact premultiplied bytes
 * once per cache initialisation, preserving STP and transparent zero. */
static uint8_t cache_rgba[65536][4];

static void init_cache_rgba(void) {
    for (unsigned p = 0; p < 65536; p++) {
        uint8_t *o = cache_rgba[p];
        rgba_from16((uint16_t)p, o);
        if (p && !(p & 0x8000)) {
            o[3] = 128;
            for (int c = 0; c < 3; c++) o[c] = (uint8_t)((o[c]+1)/2);
        }
    }
}

/* D3D12 generates mips with a sampled blit for each destination
 * level. Include those hidden draws in the same descriptor budget as
 * shadow and colour passes. In particular, restoring a save can upload
 * both colour and relief pyramids before the first six-sampler draw. */
static void generate_mips(SDL_GPUTexture *texture, Uint32 levels) {
    if (levels < 2) return;
    if (H.d3d12) H.sampler_count += levels - 1;
    SDL_GenerateMipmapsForGPUTexture(H.cmd, texture);
}

static SDL_GPUTexture *upload_tile(const uint16_t *src, int w, int h, bool relief) {
    Uint32 levels = 1;
    if (relief || H.cfg.video.mipmaps || H.cfg.video.anisotropy)
        for (int m = w > h ? w : h; m > 1; m /= 2) levels++;
    SDL_GPUTextureCreateInfo ti = {.type = SDL_GPU_TEXTURETYPE_2D,
        .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
        .width = (Uint32)w, .height = (Uint32)h, .layer_count_or_depth = 1, .num_levels = levels};
    SDL_GPUTexture *texture = SDL_CreateGPUTexture(H.dev, &ti);
    if (!texture) return NULL;
    ensure_cmd();
    uint32_t at, pitch = (uint32_t)(w+63) & ~63u;
    uint8_t *dst = stage_map(H.tex_tb, &H.tex_off, TEX_TB_SIZE, pitch*(uint32_t)h*4, 512, &at, NULL);
    if (relief) {
        relief_tile(src, w, h, dst, (int)pitch);
    } else {
        for (int y = 0; y < h; y++) {
            uint8_t *row = dst + (uint32_t)y * pitch * 4;
            for (int x = 0; x < w; x++)
                memcpy(row + 4 * x, cache_rgba[*src++], 4);
        }
    }
    SDL_UnmapGPUTransferBuffer(H.dev, H.tex_tb);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(H.cmd);
    SDL_GPUTextureTransferInfo source = {H.tex_tb, at, pitch, (Uint32)h};
    SDL_GPUTextureRegion r = {.texture = texture, .w = (Uint32)w, .h = (Uint32)h, .d = 1};
    SDL_UploadToGPUTexture(cp, &source, &r, false);
    SDL_EndGPUCopyPass(cp);
    generate_mips(texture, levels);
    return texture;
}

static SDL_GPUTexture *cache_upload(const uint16_t *src, int w, int h) {
    return upload_tile(src, w, h, false);
}

static SDL_GPUTexture *upload_material(const uint16_t *src, int w, int h) {
    return upload_tile(src, w, h, true);
}

static void cache_release(SDL_GPUTexture *texture) {
    /* Submit any references while the handle is still live. SDL defers
     * destruction until GPU work using that texture completes. */
    for (uint32_t i = 0; i < H.ndraws; i++)
        if (H.draws[i].cached == texture || H.draws[i].material == texture) { flush_draws(); break; }
    if (scene) {
        for (uint32_t i = 0; i < scene->nd; i++)
            if (scene->draws[i].cached == texture || scene->draws[i].material == texture) {
                scene->nd = 0;
                break;
            }
    }
    SDL_ReleaseGPUTexture(H.dev, texture);
}

int render_add_image(const void *rgba, int w, int h, int pitch) {
    if (!H.dev || H.cfg.software || H.nimages >= MAX_IMAGES || w <= 0 || h <= 0)
        return -1;
    Uint32 levels = 1;
    for (int m = w > h ? w : h; m > 1; m /= 2)
        levels++;
    SDL_GPUTextureCreateInfo ti = {.type = SDL_GPU_TEXTURETYPE_2D,
                                   .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                   .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
                                   .width = (Uint32)w, .height = (Uint32)h,
                                   .layer_count_or_depth = 1, .num_levels = levels};
    SDL_GPUTexture *t = SDL_CreateGPUTexture(H.dev, &ti);
    SDL_GPUTransferBufferCreateInfo bi = {.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
                                          .size = (Uint32)(w * h * 4)};
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(H.dev, &bi);
    if (!t || !tb) {
        LOGW("render", "replacement image: %s", SDL_GetError());
        if (t) SDL_ReleaseGPUTexture(H.dev, t);
        if (tb) SDL_ReleaseGPUTransferBuffer(H.dev, tb);
        return -1;
    }
    uint8_t *dst = SDL_MapGPUTransferBuffer(H.dev, tb, false);
    for (int y = 0; y < h; y++)
        memcpy(dst + y * w * 4, (const uint8_t *)rgba + y * pitch, (size_t)w * 4);
    SDL_UnmapGPUTransferBuffer(H.dev, tb);
    ensure_cmd();
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(H.cmd);
    SDL_GPUTextureTransferInfo src = {tb, 0, (Uint32)w, (Uint32)h};
    SDL_GPUTextureRegion r = {.texture = t, .w = (Uint32)w, .h = (Uint32)h, .d = 1};
    SDL_UploadToGPUTexture(cp, &src, &r, false);
    SDL_EndGPUCopyPass(cp);
    generate_mips(t, levels);
    SDL_ReleaseGPUTransferBuffer(H.dev, tb);
    H.images[H.nimages] = t;
    return H.nimages++;
}

/* Move only world vertices from the next eye towards the previous one.
 * Both GTE matrices include nonuniform scale. Use the actual inverse so
 * even a stationary camera with rounded Q12 coefficients has zero drift. */
static bool camera_delta(float m[3][4], float amount) {
    const float (*a)[4] = scene->from.view, (*b)[4] = scene->to.view;
    float inv[3][3];
    for (int i = 0; i < 3; i++) {
        const float *u = b[(i+1)%3], *v = b[(i+2)%3];
        for (int j = 0; j < 3; j++)
            inv[j][i] = u[(j+1)%3]*v[(j+2)%3] - u[(j+2)%3]*v[(j+1)%3];
    }
    float det = b[0][0]*inv[0][0] + b[0][1]*inv[1][0] + b[0][2]*inv[2][0];
    if (fabsf(det) < 0.001f) return false;
    for (int i = 0; i < 3; i++) {
        float offset = a[i][3] - b[i][3];
        for (int j = 0; j < 3; j++) {
            float d = 0;
            for (int k = 0; k < 3; k++) d += (a[i][k]-b[i][k]) * inv[k][j];
            d /= det;
            if (fabsf(d) > 0.4f) return false; /* cut */
            m[i][j] = amount * d;
            offset -= d * b[j][3];
        }
        if (fabsf(offset) > 1024) return false;
        m[i][3] = amount * offset;
    }
    return true;
}

static void demo_field(void) {
    if (!g_legacy_demo) {
        if (!scene) return;
        free(scene);
        scene = NULL;
        return;
    }
    if (!scene || !scene->nd || scene->flip != g_gpu_flip_counter ||
        H.ndraws || !g_demo_phase) return;
    DisplayInfo d;
    gpu_display_info(&d);
    float m[3][4];
    if (d.y || d.x != 384 - scene->x || !camera_delta(m, 1.0f - g_demo_phase)) return;

    int dx = d.x - scene->x;
    float cx = d.x + scene->to.pivot[0], cy = scene->to.pivot[1];
    float h = scene->to.h;
    memcpy(H.verts, scene->verts, scene->nv * sizeof *H.verts);
    memcpy(H.draws, scene->draws, scene->nd * sizeof *H.draws);
    for (uint32_t i = 0; i < scene->nv; i++) H.verts[i].x += dx;
    uint32_t end = 0, moved = 0, animated[3] = {0};
    for (uint32_t i = 0; i < scene->nd; i++) {
        DrawCmd *cmd = &H.draws[i];
        cmd->sx += dx;
        if (cmd->layer >= LAYER_UI_2D) continue;
        /* Solid and blended passes may share the same vertices. */
        for (uint32_t j = SDL_max(cmd->first, end); j < cmd->first + cmd->count; j++) {
            HwVertex *v = &H.verts[j];
            float *q = v->view_pos;
            if (!q[3] || q[2] <= 0) continue;
            bool weapon = cmd->layer == LAYER_VIEWMODEL_3D;
            const DemoPoint *p = scene->points+j;
            bool matched = scene->poses && p->z > 0;
            if (weapon && !matched) continue;
            float diff[3] = {0};
            if (!weapon)
                for (int r = 0; r < 3; r++)
                    diff[r] = m[r][0]*q[0] + m[r][1]*q[1] + m[r][2]*q[2] + m[r][3];
            float t = 1.0f - g_demo_phase;
            if (scene->poses && p->shaded) {
                v->r = (uint8_t)(v->r + t*(p->r-v->r) + 0.5f);
                v->g = (uint8_t)(v->g + t*(p->g-v->g) + 0.5f);
                v->b = (uint8_t)(v->b + t*(p->b-v->b) + 0.5f);
            }
            if (matched && !weapon) {
                /* Leave stationary architecture on the analytic camera
                 * transform instead of blending rounding error. */
                float residual[] = {t*(p->x-q[0]), t*(p->y-q[1]), t*(p->z-q[2])};
                matched = distance2(diff, residual) > 4*t*t;
            }
            float z;
            if (matched) {
                diff[0] = t*(p->x-q[0]);
                diff[1] = t*(p->y-q[1]);
                diff[2] = t*(p->z-q[2]);
                z = q[2] + diff[2];
                float weight = t*p->z/z;
                float sx = p->sx + dx - v->x, sy = p->sy - v->y;
                v->x += weight*sx;
                v->y += weight*sy;
                if (sx*sx + sy*sy > 0.01f) animated[cmd->layer]++;
            } else {
                z = q[2] + diff[2];
                if (z <= 0.25f * q[2]) return;
                v->x += (h*g_ws_k*diff[0] - (v->x-cx)*diff[2]) / z;
                v->y += (h*diff[1] - (v->y-cy)*diff[2]) / z;
            }
            if (v->w != 1.0f) v->w *= persp_w(z) / persp_w(q[2]);
            for (int r = 0; r < 3; r++) q[r] += diff[r];
            moved++;
        }
        if (g_modern_lighting)
            for (uint32_t j = SDL_max(cmd->first, end); j+2 < cmd->first+cmd->count; j += 3)
                face_normal(H.verts+j);
        end = cmd->first + cmd->count;
    }
    if (!moved) return;
    H.nverts = scene->nv;
    H.ndraws = scene->nd;
    H.depth_clear = H.shadow_clear = true;
    /* Use the very same intermediate view for the room lights and BSP
     * transform. Keep the next recorded camera intact for the guest. */
    CameraState saved = g_camera;
    g_camera = scene->to;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 4; j++)
            g_camera.view[i][j] += (1.0f - g_demo_phase) *
                (scene->from.view[i][j] - scene->to.view[i][j]);
    scene->replay = true;
    flush_draws();
    scene->replay = false;
    g_camera = saved;
    g_demo_fields++;
    if (g_trace_hud_layout)
        LOGI("field", "%llu %.3f %u %u %u %u", (unsigned long long)g_gpu_frame_counter,
             g_demo_phase, moved, animated[0], animated[1], animated[2]);
}

// Hide texture analysis behind the transition. The guest still
// rewrites materials before first draw, so the geometry and cutout
// split must be finalized only once the world is actually visible.
static void warm_section(void) {
    if (!g_legacy_60 || !g_modern_lighting || !g_path_tracing || !g_contrast_lighting ||
        !g_rt_hardware || g_disable_room_relight || !ar_supported() ||
        ar_demo_state()) {
        H.loading_fields=0;
        return;
    }
    unsigned phase=ar_phase();
    if (phase==1) {
        if (H.loading_fields<4) ++H.loading_fields;
        return;
    }
    if (!H.loading_fields) return;
    DisplayInfo d;
    gpu_display_info(&d);
    // Allow texture/CLUT transfers under the 512px loading card to
    // finish. The first world-sized page is still blank or a dialog.
    if (phase==2 && d.w==512 && !d.rgb24) return;
    unsigned loaded=H.loading_fields;
    H.loading_fields=0;
    unsigned id=ar_section();
    if (loaded<4 || phase!=2 || !ar_campaign_section(id) || H.section_id==id ||
        !ar_map()) return;
    for (uint32_t i=0;i<H.ndraws;++i)
        if (H.draws[i].layer!=LAYER_UI_2D) return;
    if (d.rgb24 || d.w!=368 || d.h!=240) return;
    ar_section_prewarm();
}

static void hw_end_frame(void) {
    demo_field();
    warm_section();
    bool paced=g_legacy_60 && legacy_gameplay();
    // Optional materials compete with the CPU for MMPX and the GPU for
    // mip generation. Reserve that work for quiet frames. Keep the primary
    // actor scan independent of this gate and of trace counter resets.
    unsigned workload=H.warm_draws+H.ndraws;
    bool quiet=workload<512;
    H.warm_draws=0;
    if (paced && H.section && g_path_tracing && g_contrast_lighting && ar_supported()) {
        TextureKey key;
        unsigned scans=32;
#ifdef __linux__
        // Preserve the primary model sweep before an encounter. When
        // several lights are active during a dense draw, cap its mip
        // uploads too so their cost doesn't coincide with shadow rays.
        unsigned limit=0;
        bool lit_batch=H.direct_page>=0 && H.receivers[H.direct_page].light_count>=4;
        // During a close encounter one burst of shots can end before
        // the cost of tracing the actors drops. Keep the same pace for
        // complex moving geometry so a light switching off cannot release
        // a full batch of speculative mip chains on the next frame.
        bool busy_pose=H.direct_page>=0 && rq.moving[H.direct_page]>=2048;
        if (g_rt_hardware && (quiet || lit_batch || busy_pose)) {
            if (workload>=256) limit=1;
            // A small draw list can still light the entire screen. While
            // moving through dense light banks, spread optional mip chains
            // across frames. Keep warming even on a continuous traversal.
            else if (!H.steady_frames && !g_disable_reflections && H.direct_page>=0 &&
                     H.receivers[H.direct_page].panels.count>64) limit=2;
        }
        const unsigned before=limit ? texcache_stats().uploads : 0;
        // Defer speculative model uploads when visible surfaces already
        // saturate a Deck core. Keep the cursor on the first unseen face.
        if (workload>=1024) scans=0;
        // Moving through dense clusters of aperture lights already
        // saturates the GPU. Avoid speculative mip generation in that
        // window. Visible textures still take the normal synchronous path.
        if (g_rt_hardware && H.direct_page>=0 && H.receivers[H.direct_page].bounded &&
            !H.steady_frames && !g_disable_reflections) scans=0;
#endif
        for (unsigned j=0;j<scans && texcache_spare();j++) {
            bool variants=quiet && texcache_variant_space();
            // Interleave room materials with model keys. Waiting for all
            // optional skins first can leave even a nearby doorway cold.
            bool room=variants && !H.warm.dense_prop && H.warm.surface<H.section_stats.materials;
            // A full tile can use the entire pixel allowance on its own,
            // so service model keys first on every field.
            if ((room && (j&3)==3) || !ar_section_next_texture(&H.warm,&key,variants)) {
                if (!variants || H.warm.surface>=H.section_stats.materials) break;
                key=H.section_stats.surface[H.warm.surface++];
            }
            texcache_prefetch(g_vram,key,upload_material);
#ifdef __linux__
            if (limit && texcache_stats().uploads-before>=limit) break;
#endif
        }
    }
    texcache_frame(paced);
}

const GpuBackend g_gpu_hw = {
    .name = "hardware",
    .triangle = hw_triangle,
    .rect = hw_rect,
    .line = hw_line,
    .fill = hw_fill,
    .vram_write = hw_vram_write,
    .vram_copy = hw_vram_copy,
    .vram_sync = hw_vram_sync,
    .end_frame = hw_end_frame,
    .vram_reload = hw_vram_reload,
    .image_quad = hw_image_quad,
};

/* ------------------------------------------------------------------ */
/* presentation                                                        */

/* FMV (24-bit) stays 4:3; everything else uses the configured display
 * aspect (widescreen), including 2K 16:9 static splash replacements */
static float display_aspect(const DisplayInfo *d) {
    if (H.hold_aspect)
        return H.held_aspect;
    if (hd_screen_is_active())
        return g_ws_aspect;
    return (g_ws_wide_display && !d->rgb24) ? g_ws_aspect : 4.0f / 3.0f;
}

static void init_hd_overlay(void) {
    if (H.cfg.software || !hd_text_needs_gpu()) return;
    SDL_GPUTextureFormat wf = H.win ? H.ui_format : SDL_GPU_TEXTUREFORMAT_INVALID;
    if (!hd_text_gpu_init(H.dev, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, wf, H.image_sampler))
        fatal("HD overlay: %s", SDL_GetError());
}


static SDL_GPUTexture *trace_section(int page, const TraceView *v) {
    const SDL_GPUTextureFormat fmt=SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    if (!H.path_pipe) {
        H.path_pipe=make_display_pipeline(fmt,&k_path_trace_frag);
        H.resolve_pipe=make_display_pipeline(fmt,&k_path_resolve_frag);
        H.path_samples=light_target(240,270,fmt);
    }
    for (int i=0;i<2;i++)
        if (!H.history[i]) H.history[i]=light_target(480,270,fmt);
    unsigned flags=(unsigned)v->options[2]+2*(unsigned)v->options[3];
    bool reuse=H.path_count && flags==H.path_flags && H.path_frame<=g_gpu_flip_counter &&
               g_gpu_flip_counter-H.path_frame<=2;
    PathView p={.cur=*v};
    unsigned lights=H.receivers[page].light_count;
    p.cur.reuse[0]=(float)lights;
    p.cur.reuse[1]=g_disable_dynamic_rear;
    memcpy(p.source,H.receivers[page].source,lights*sizeof(PathLight));
    memcpy(p.old_view,H.prev_view,sizeof p.old_view);
    memcpy(p.old_rect,H.prev_rect,sizeof p.old_rect);
    memcpy(p.old_cam,H.prev_cam,sizeof p.old_cam);
    if (!reuse) H.path_count=0;
    bool same=reuse && !memcmp(H.prev_view,H.receivers[page].path_view,sizeof H.prev_view) &&
              !memcmp(v->rect,H.prev_rect,sizeof H.prev_rect) &&
              !memcmp(v->cam,H.prev_cam,sizeof H.prev_cam);
    // A stationary hatch can keep converging. Shorten history for
    // door hits only between pages with differing wing positions.
    p.cur.grid[2]=reuse && memcmp(H.prev_travel,H.receivers[page].travel,sizeof H.prev_travel);
    memcpy(H.prev_travel,H.receivers[page].travel,sizeof H.prev_travel);
    p.cur.grid[3]=same;
    // Opening a portal or toggling the beam also changes indirect
    // lighting on static faces. Relax convergence for half a sample
    // cycle without discarding history or changing the ray phase.
    bool beam=false;
    for (unsigned i=0;i<lights;i++) beam |= p.source[i].axis[3]>0.0f;
    if (!reuse) H.reactive_frames=0;
    else if (p.cur.grid[2] || beam!=H.had_beam) H.reactive_frames=8;
    else if (H.reactive_frames) H.reactive_frames--;
    H.had_beam=beam;
    if (!same || H.reactive_frames) H.steady_frames=0;
    else if (H.steady_frames<64) H.steady_frames++;
    p.cur.reuse[2]=(float)H.steady_frames;
    p.cur.reuse[3]=(float)H.reactive_frames;
    if (g_trace_lighting)
        LOGI("settle","%u %u %u",(unsigned)g_gpu_flip_counter,H.path_count,H.steady_frames);
    p.path[0]=(float)H.section_stats.nodes;
    p.path[1]=(float)((H.path_count+(g_test_pt_phase ? 8u : 0u))%64);
    p.path[2]=fminf(0.977f,(float)H.path_count/(1+H.path_count));
    if (g_effects.water_effects) {
        p.wake=water_events;
        p.liquid[0]=water_seconds();
        p.liquid[1]=H.world[page].water.immersion;
    }
    p.path[3]=g_disable_path_rear ? -131072 : 131072;
    unsigned next=H.path_count&1;
    SDL_GPUColorTargetInfo target={.texture=H.path_samples,.cycle=true,
        .load_op=SDL_GPU_LOADOP_DONT_CARE,.store_op=SDL_GPU_STOREOP_STORE};
    SDL_GPURenderPass *rp=SDL_BeginGPURenderPass(H.cmd,&target,1,NULL);
    // BeginRenderPass records the pending moving mesh and sets its address.
    p.accel[0]=rq.scene[page];
    p.accel[1]=rq.solid|((uint64_t)rq.moving[page]<<32);
    SDL_BindGPUGraphicsPipeline(rp,H.path_pipe);
    SDL_GPUTextureSamplerBinding tex[]={{H.receivers[page].color,H.nearest},
        {H.receivers[page].scene,H.linear},{reuse ? H.history[next^1] : H.receivers[page].scene,H.linear}};
    SDL_BindGPUFragmentSamplers(rp,0,tex,2);
    // No PGXP mesh is necessary for the immutable section pass. SDL
    // still expects a valid binding for the skipped local traversal.
    SDL_GPUBuffer *trees[]={v->options[0]>0 || v->grid[0]>0 ? H.receivers[page].tree : H.section,H.section};
    SDL_BindGPUFragmentStorageBuffers(rp,0,trees,2);
    SDL_PushGPUFragmentUniformData(H.cmd,0,&p,sizeof p);
    SDL_DrawGPUPrimitives(rp,3,1,0,0);
    SDL_EndGPURenderPass(rp);
    target.texture=H.history[next];
    rp=SDL_BeginGPURenderPass(H.cmd,&target,1,NULL);
    SDL_BindGPUGraphicsPipeline(rp,H.resolve_pipe);
    tex[1]=(SDL_GPUTextureSamplerBinding){H.path_samples,H.nearest};
    SDL_BindGPUFragmentSamplers(rp,0,tex,3);
    SDL_PushGPUFragmentUniformData(H.cmd,0,&p,offsetof(PathView,source));
    SDL_DrawGPUPrimitives(rp,3,1,0,0);
    SDL_EndGPURenderPass(rp);
    memcpy(H.prev_view,H.receivers[page].path_view,sizeof H.prev_view);
    memcpy(H.prev_rect,v->rect,sizeof H.prev_rect);
    memcpy(H.prev_cam,v->cam,sizeof H.prev_cam);
    H.path_frame=g_gpu_flip_counter;
    H.path_flags=flags;
    H.path_count++;
    return H.history[next];
}

static SDL_GPUTexture *trace_room(int page, const float *params) {
    TraceView *v=&H.receivers[page].view;
    if (!g_ray_tracing || !g_contrast_lighting || g_disable_room_relight) return NULL;
    bool section=g_path_tracing && H.section &&
                 H.section_generation==H.receivers[page].section_generation;
    if (!section && !v->options[0]) return NULL;
    bool glossy=!g_disable_traced_reflections && !g_disable_light_specular;
    if (!glossy && g_disable_light_bounce) return NULL;
    memcpy(v->rect,params,sizeof v->rect);
    memcpy(v->cam,params+4,sizeof v->cam);
    v->options[2]=glossy;
    v->options[3]=!g_disable_light_bounce;
    if (section) return trace_section(page,v);
    // The local fallback only reuses irradiance at fixed world positions.
    H.path_count=0;
    if (!H.trace_pipe) {
        SDL_GPUTextureCreateInfo ci={
            .type=SDL_GPU_TEXTURETYPE_2D, .format=SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
            .usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
            .width=15*6, .height=9*15, .layer_count_or_depth=1, .num_levels=1};
        H.probes=SDL_CreateGPUTexture(H.dev,&ci);
        H.probe_history=SDL_CreateGPUTexture(H.dev,&ci);
        ci.width=512;
        ci.height=288;
        H.radiance=SDL_CreateGPUTexture(H.dev,&ci);
        H.probe_pipe=make_display_pipeline(ci.format,&k_room_probe_frag);
        H.trace_pipe=make_display_pipeline(ci.format,&k_room_trace_frag);
    }
    if (!H.probes || !H.probe_history || !H.radiance) return NULL;
    // Refresh a quarter of the grid per presentation. Scrolling the
    // volume invalidates just the incoming slices. Restores, scene cuts
    // and interrupted sequences require a complete refresh.
    bool reuse=H.probe_phase && H.probe_epoch==H.panel_epoch &&
               g_gpu_flip_counter>=H.probe_frame && g_gpu_flip_counter-H.probe_frame<=2;
    if (!g_disable_light_bounce) {
        SDL_GPUTexture *swap=H.probes;
        H.probes=H.probe_history;
        H.probe_history=swap;
        for (int j=0;j<3;j++) {
            v->reuse[j]=(v->grid[j]-H.probe_grid[j])/v->grid[3];
            H.probe_grid[j]=v->grid[j];
        }
        v->reuse[3]=reuse ? (float)(H.probe_phase&3) : -1;
        H.probe_frame=g_gpu_flip_counter;
        H.probe_epoch=H.panel_epoch;
        H.probe_phase++;
    } else H.probe_phase=0;
    // Positions and geometry always belong to the displayed PSX page.
    for (int pass=g_disable_light_bounce ? 1 : 0;pass<2;++pass) {
        SDL_GPUColorTargetInfo ct={.texture=pass ? H.radiance : H.probes, .cycle=true,
            .load_op=SDL_GPU_LOADOP_DONT_CARE,.store_op=SDL_GPU_STOREOP_STORE};
        SDL_GPURenderPass *rp=SDL_BeginGPURenderPass(H.cmd,&ct,1,NULL);
        SDL_BindGPUGraphicsPipeline(rp,pass ? H.trace_pipe : H.probe_pipe);
        if (pass) {
            SDL_GPUTextureSamplerBinding ts[]={
                {H.receivers[page].color,H.nearest}, {H.receivers[page].scene,H.linear},
                {g_disable_light_bounce ? H.receivers[page].scene : H.probes,H.nearest}};
            SDL_BindGPUFragmentSamplers(rp,0,ts,3);
        } else {
            SDL_GPUTextureSamplerBinding last={reuse ? H.probe_history : H.receivers[page].scene,H.nearest};
            SDL_BindGPUFragmentSamplers(rp,0,&last,1);
        }
        SDL_BindGPUFragmentStorageBuffers(rp,0,&H.receivers[page].tree,1);
        SDL_PushGPUFragmentUniformData(H.cmd,0,v,sizeof *v);
        SDL_DrawGPUPrimitives(rp,3,1,0,0);
        SDL_EndGPURenderPass(rp);
    }
    return H.radiance;
}

static void ensure_optics(void) {
    SDL_GPUTextureFormat fmt = H.receiver_pipe ? SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT
                                               : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    if (!H.glow_pipe) {
        H.glow_pipe = make_display_pipeline(fmt, &k_glow_frag);
        for (int i = 0; i < 4; ++i)
            H.glow[i] = light_target(384 >> i, 216 >> i, fmt);
        H.optics_pipe = make_display_pipeline(fmt, &k_optics_frag);
        H.optics = light_target(768, 432, fmt);
    }
    if (g_lens_flares && !H.streaks)
        H.streaks = light_target(192, 216, fmt);
    if (H.receiver_pipe && g_contrast_lighting && !H.reflection_pipe) {
        H.reflection = light_target(768, 432, fmt);
        H.filtered = light_target(768, 432, fmt);
        H.reflection_pipe = make_display_pipeline(fmt, &k_reflection_frag);
        H.filter_pipe = make_display_pipeline(fmt, &k_reflection_filter_frag);
        if (g_rt_hardware) {
            H.panel_cache.reduce=make_display_pipeline(SDL_GPU_TEXTUREFORMAT_R32_FLOAT,&k_panel_min_frag);
            H.panel_cache.bounded=make_display_pipeline(fmt,&k_panel_bounded_frag);
            H.panel_cache.split=make_display_pipeline(fmt,&k_panel_split_frag);
            H.panel_store=make_display_pipeline(fmt,&k_panel_store_frag);
            H.panel_load=make_display_pipeline(fmt,&k_panel_load_frag);
            H.split_store=make_display_pipeline(fmt,&k_panel_split_store_frag);
            H.split_load=make_display_pipeline(fmt,&k_panel_split_load_frag);
        }
    }
}

// Keep low-intensity gradients between the light passes. Quantizing the
// halo repeatedly leaves distinct intensity steps on dark metal.
static SDL_GPUTexture *try_light_target(uint32_t w, uint32_t h, SDL_GPUTextureFormat format) {
    SDL_GPUTextureCreateInfo ci={
        .type=SDL_GPU_TEXTURETYPE_2D, .format=format,
        .usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width=w, .height=h, .layer_count_or_depth=1, .num_levels=1};
    return SDL_CreateGPUTexture(H.dev,&ci);
}

static SDL_GPUTexture *light_target(uint32_t w, uint32_t h, SDL_GPUTextureFormat format) {
    SDL_GPUTexture *tex=try_light_target(w,h,format);
    if (!tex) fatal("light target: %s",SDL_GetError());
    return tex;
}

static void release_panel_memo(PanelMemo *m) {
    if (m->sum) SDL_ReleaseGPUTexture(H.dev,m->sum);
    if (m->direct) SDL_ReleaseGPUTexture(H.dev,m->direct);
    if (m->surface) SDL_ReleaseGPUTexture(H.dev,m->surface);
    *m=(PanelMemo){0};
}

static bool panel_memo_ready(PanelMemo *m) {
    if (m->sum) return true;
    m->sum=try_light_target(768,432,SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT);
    m->direct=try_light_target(768,432,SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT);
    m->surface=try_light_target(768,432,SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT);
    if (m->sum && m->direct && m->surface) return true;
    release_panel_memo(m);
    m->unavailable=true;
    return false;
}

// The receiver, moving hierarchy and lights all belong to the displayed
// page. No reads of simulation state during post processing.
static SDL_GPUTexture *render_air(int page,const float *params) {
    TraceView view=H.receivers[page].view;
    bool section=g_path_tracing && H.section &&
                 H.receivers[page].section_generation==H.section_generation;
    bool hardware=section && g_rt_hardware;
    if ((!section && (!view.options[0] || !H.receivers[page].tree)) ||
        H.world[page].water.immersion>=1.f) return NULL;
    unsigned high=g_effects.volumetric_lighting==2;
    unsigned limit=high ? AIR_HIGH : AIR_LOW;
    const AirField *medium=&H.receivers[page].medium;
    AirSelection sel={0};
    float eye[3];
    for (int j=0;j<3;j++) eye[j]=view.world[j][3]+view.options[1]*view.world[j][2];
    for (unsigned i=0;i<H.receivers[page].light_count;i++) {
        const PathLight *l=H.receivers[page].source+i;
        unsigned flags=H.receivers[page].light_flags[i];
        if (!(flags&STAGE6_LIGHT_ACTIVE) || l->pos[3]<=0) continue;
        if ((flags&STAGE6_LIGHT_SPOT) && !air_beam_active(medium)) continue;
        float power=fmaxf(l->rgb[0],fmaxf(l->rgb[1],l->rgb[2]));
        float delta[3];
        for (int j=0;j<3;j++) delta[j]=l->pos[j]-eye[j];
        if (flags&STAGE6_LIGHT_SEGMENT) {
            float t=fminf(1.f,fmaxf(0,-panel_dot(delta,l->axis)/fmaxf(.001f,panel_dot(l->axis,l->axis))));
            for (int j=0;j<3;j++) delta[j]+=t*l->axis[j];
        }
        float r=l->pos[3],d2=panel_dot(delta,delta);
        if (power<.003f || d2>(2800+r)*(2800+r)) continue;
        float score=power*r*r/(d2+r*r);
        if (flags&STAGE6_LIGHT_SPOT) score+=16;
        else if (flags&STAGE6_LIGHT_RECESS) score+=.65f;
        else if (flags&STAGE6_LIGHT_EFFECT) score+=.8f;
        air_offer(&sel,limit,i,score);
    }
    PathView p={.cur=view};
    unsigned lights=sel.count;
    for (unsigned i=0;i<lights;i++) p.source[i]=H.receivers[page].source[sel.index[i]];
    // Keep the closest luminous panels in spare slots. Use the actual
    // aperture / fade weight so closing a door cannot leave a bright shaft.
    AirSelection lamps={0};
    const PanelUniform *panels=&H.receivers[page].panels;
    if (high && lights<limit) {
        for (unsigned i=0;i<(unsigned)panels->count;i++) {
            const PanelLight *l=H.receivers[page].world_lamp+i;
            float delta[3];
            for(int j=0;j<3;j++) delta[j]=l->center[j]-eye[j];
            float score=panels->lights[i].weight*fmaxf(l->rgb[0],fmaxf(l->rgb[1],l->rgb[2]));
            air_offer(&lamps,limit-lights,i,score/(1+panel_dot(delta,delta)/250000.f));
        }
        for (unsigned j=0;j<lamps.count;j++) {
            unsigned i=lamps.index[j];
            const PanelLight *panel=H.receivers[page].world_lamp+i;
            PathLight *l=&p.source[lights++];
            memcpy(l->pos,panel->center,sizeof panel->center);
            l->pos[3]=fminf(480,100+2*panel->size);
            for(int k=0;k<3;k++) l->rgb[k]=panel->rgb[k]*panels->lights[i].weight*.32f;
        }
    }
    if (!lights) return NULL;
    SDL_GPUTextureFormat fmt=SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    if (!H.air.march[hardware])
        H.air.march[hardware]=make_display_pipeline(fmt,hardware ? &k_rq_air_frag : &k_air_frag);
    if (!H.air.filter) {
        H.air.filter=make_display_pipeline(fmt,&k_air_filter_frag);
        H.air.resolved=light_target(640,360,fmt);
    }
    if (!H.air.depth[high][0]) {
        unsigned w=high ? 256 : 160,h=high ? 144 : 90;
        for (int j=0;j<2;j++) {
            H.air.light[high][j]=light_target(w,h,fmt);
            H.air.depth[high][j]=light_target(w,h,SDL_GPU_TEXTUREFORMAT_R16_FLOAT);
        }
    }
    unsigned mode=high+2*section+4*hardware;
    bool reuse=H.air.count && mode==H.air.mode && H.air.generation==H.section_generation &&
               H.air.frame<=g_gpu_flip_counter && g_gpu_flip_counter-H.air.frame<=2;
    bool still=reuse && !memcmp(H.air.view,H.receivers[page].path_view,sizeof H.air.view) &&
               !memcmp(params,H.air.rect,sizeof H.air.rect) && !memcmp(params+4,H.air.cam,sizeof H.air.cam);
    if (!reuse) H.air.count=0;
    unsigned next=H.air.count&1;
    memcpy(p.cur.rect,params,sizeof p.cur.rect);
    memcpy(p.cur.cam,params+4,sizeof p.cur.cam);
    memcpy(p.old_view,H.air.view,sizeof p.old_view);
    memcpy(p.old_rect,H.air.rect,sizeof p.old_rect);
    memcpy(p.old_cam,H.air.cam,sizeof p.old_cam);
    p.cur.grid[0]=(float)medium->count;
    p.cur.grid[1]=medium->seconds;
    p.cur.grid[2]=(float)(high+1);
    p.cur.grid[3]=g_effects.volumetric_fog;
    p.cur.reuse[0]=(float)lights;
    p.path[0]=section ? (float)H.section_stats.nodes : 0;
    p.path[1]=still;
    p.path[2]=reuse ? (still ? .66f : .40f) : 0;
    // Same std140 prefix and TLAS as PathView, different per-pass tail.
    _Static_assert(sizeof(AirPuff)==32 && sizeof(AirProfile)==16,"air uniform layout");
    memcpy(&p.liquid,&medium->profile,sizeof medium->profile);
    memcpy(&p.wake,medium->puff,medium->count*sizeof(AirPuff));
    SDL_GPUColorTargetInfo targets[]={
        {.texture=H.air.light[high][next],.cycle=true,.load_op=SDL_GPU_LOADOP_DONT_CARE,.store_op=SDL_GPU_STOREOP_STORE},
        {.texture=H.air.depth[high][next],.cycle=true,.load_op=SDL_GPU_LOADOP_DONT_CARE,.store_op=SDL_GPU_STOREOP_STORE}};
    SDL_GPURenderPass *rp=SDL_BeginGPURenderPass(H.cmd,targets,2,NULL);
    p.accel[0]=rq.scene[page];
    p.accel[1]=rq.solid|((uint64_t)rq.moving[page]<<32);
    SDL_BindGPUGraphicsPipeline(rp,H.air.march[hardware]);
    SDL_GPUTexture *surface=H.receivers[page].color;
    SDL_GPUTextureSamplerBinding ts[]={{surface,H.nearest},
        {reuse ? H.air.light[high][next^1] : surface,H.linear},
        {reuse ? H.air.depth[high][next^1] : surface,H.nearest}};
    SDL_BindGPUFragmentSamplers(rp,0,ts,3);
    SDL_GPUBuffer *local=view.options[0]>0 ? H.receivers[page].tree : H.section;
    SDL_GPUBuffer *trees[]={local,section ? H.section : local};
    SDL_BindGPUFragmentStorageBuffers(rp,0,trees,2);
    SDL_PushGPUFragmentUniformData(H.cmd,0,&p,sizeof p);
    SDL_DrawGPUPrimitives(rp,3,1,0,0);
    SDL_EndGPURenderPass(rp);
    ts[1]=(SDL_GPUTextureSamplerBinding){targets[0].texture,H.nearest};
    ts[2]=(SDL_GPUTextureSamplerBinding){targets[1].texture,H.nearest};
    targets[0].texture=H.air.resolved;
    rp=SDL_BeginGPURenderPass(H.cmd,targets,1,NULL);
    SDL_BindGPUGraphicsPipeline(rp,H.air.filter);
    SDL_BindGPUFragmentSamplers(rp,0,ts,3);
    SDL_PushGPUFragmentUniformData(H.cmd,0,params,8*sizeof(float));
    SDL_DrawGPUPrimitives(rp,3,1,0,0);
    SDL_EndGPURenderPass(rp);
    memcpy(H.air.view,H.receivers[page].path_view,sizeof H.air.view);
    memcpy(H.air.rect,p.cur.rect,sizeof H.air.rect);
    memcpy(H.air.cam,p.cur.cam,sizeof H.air.cam);
    H.air.frame=g_gpu_flip_counter;
    H.air.generation=H.section_generation;
    H.air.mode=mode;
    H.air.count++;
    if (g_trace_lighting) LOGI("air","%u %u %u %u %d %d",(unsigned)H.air.frame,
                              high+1,lights,medium->count,hardware,reuse);
    return H.air.resolved;
}

static bool prepare_glow(const DisplayInfo *d, SDL_GPUTexture **coverage,
                         SDL_GPUTexture **reflection, bool *optics, SDL_GPUTexture **air) {
    if (!g_modern_lighting || (!g_contrast_lighting && !g_lens_flares) || !d->enabled || d->rgb24 || movie_inset() ||
        hd_screen_is_active() || !ar_lighting_scene())
        return false;
    int page = d->x / 384;
    bool surface = page >= 0 && page < 2 && d->x % 384 + d->w <= 384 && d->y + d->h <= 240 &&
        H.receivers[page].valid && g_gpu_flip_counter - H.receivers[page].frame <= 2;
    if (ar_title_background() && (!surface || !H.section ||
        H.section_id!=ar_section() ||
        H.receivers[page].section_generation!=H.section_generation)) return false;
    *coverage = surface && H.receivers[page].masked ? H.receivers[page].coverage : NULL;
    ensure_optics();
    // These are transient passes on one queue. Keep each target on its
    // own allocation, including the first display after a state upload.
    // The following pass immediately samples the current result.
    for (int i = 0; i < 4; ++i) {
        SDL_GPUColorTargetInfo ct = {.texture = H.glow[i], .cycle = false,
            .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE};
        SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(H.cmd, &ct, 1, NULL);
        SDL_BindGPUGraphicsPipeline(rp, H.glow_pipe);
        SDL_GPUTextureSamplerBinding ts[] = {
            {i ? H.glow[i-1] : H.vram, H.linear},
            {*coverage ? *coverage : H.vram, H.linear},
            {surface ? H.receivers[page].scene : H.vram, H.linear}};
        SDL_BindGPUFragmentSamplers(rp, 0, ts, 3);
        float s = i ? 0.0f : (float)H.S;
        float rect[8] = {d->x*s, d->y*s, d->w*s, d->h*s,
                         (float)(d->x % 384), (float)d->y, surface ? (ar_title_background() ? -(float)d->w : (float)d->w) : 0, *coverage ? (float)d->h : -(float)d->h};
        SDL_PushGPUFragmentUniformData(H.cmd, 0, rect, sizeof rect);
        SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);
        SDL_EndGPURenderPass(rp);
    }
    if (g_lens_flares) {
        SDL_GPUColorTargetInfo ct = {.texture = H.streaks, .cycle = false,
            .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE};
        SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(H.cmd, &ct, 1, NULL);
        SDL_BindGPUGraphicsPipeline(rp, H.glow_pipe);
        SDL_GPUTextureSamplerBinding ts[] = {
            {H.glow[0], H.linear}, {H.glow[2], H.linear}, {H.vram, H.linear}};
        SDL_BindGPUFragmentSamplers(rp, 0, ts, 3);
        float filter[8] = {0, 0, -1, 0};
        SDL_PushGPUFragmentUniformData(H.cmd, 0, filter, sizeof filter);
        SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);
        SDL_EndGPURenderPass(rp);
    }
    SDL_GPUColorTargetInfo ct = {.texture = H.optics, .cycle = false,
        .load_op = SDL_GPU_LOADOP_CLEAR, .store_op = SDL_GPU_STOREOP_STORE};
    SDL_GPURenderPass *rp;
    float params[28+sizeof(RebornWake)/sizeof(float)] = {(float)(d->x % 384), (float)d->y, (float)d->w, (float)d->h,
                        0, 0, 0, 0, surface && g_contrast_lighting ? H.receivers[page].inv_fade : 0, (float)g_lens_flares,
                        surface ? H.receivers[page].panels.metric_y : 1, (float)!g_disable_light_bounce};
    if (surface) memcpy(params + 4, H.receivers[page].cam, 4 * sizeof(float));
    if (surface && g_effects.water_effects && ar_supported() &&
        (H.receivers[page].liquid || H.world[page].water.depth>0.f)) {
        const Stage6FrameState *s=stage6_get_frame();
        memcpy(params+12,s->view_to_world,sizeof s->view_to_world);
        memcpy(params+28,&water_events,sizeof water_events);
        params[24]=water_seconds();
        params[25]=H.world[page].water.depth;
        params[27]=H.receivers[page].liquid;
        if (s->light_count && (s->lights[0].flags&4)) params[26]=s->lights[0].intensity;
    }
    float fade=params[8];
    if (!g_effects.contact_shadows || (g_ray_tracing && surface && H.receivers[page].traced))
        params[8]=0; // world AO and diffuse tracing replace screen contact
    // Mirror optics.frag main. A dry, traced frame with no diffraction
    // has zero RGB and no displacement. Do not write or read the old
    // target in this case, including on the first frame out of water.
    *optics=params[8]>0 || params[9]>0 || params[25]>0 || params[27]>0;
    if (*optics) {
        rp = SDL_BeginGPURenderPass(H.cmd, &ct, 1, NULL);
        SDL_BindGPUGraphicsPipeline(rp, H.optics_pipe);
        SDL_GPUTextureSamplerBinding ts[] = {
            {g_lens_flares ? H.streaks : H.glow[0], H.linear},
            {H.glow[2], H.linear},
            {surface ? H.receivers[page].color : H.glow[0], H.nearest},
            {surface ? H.receivers[page].scene : H.glow[0], H.linear}};
        SDL_BindGPUFragmentSamplers(rp, 0, ts, 4);
        SDL_PushGPUFragmentUniformData(H.cmd, 0, params, sizeof params);
        SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);
        SDL_EndGPURenderPass(rp);
    }
    params[8]=fade;
    if (surface && g_effects.volumetric_lighting && g_contrast_lighting && !g_disable_room_relight)
        *air=render_air(page,params);
    if (!*air) H.air.count=0;
    SDL_GPUTexture *traced = surface ? trace_room(page,params) : NULL;
    if (surface && g_contrast_lighting && !g_disable_room_relight &&
        (H.receivers[page].panels.count > 0 || traced)) {
        ct.texture = H.reflection;
        PanelUniform *panels = &H.receivers[page].panels;
        SDL_GPUTextureSamplerBinding rays[] = {
            {H.receivers[page].color, H.nearest},
            {H.receivers[page].scene, H.linear},
            {panels->count && panels->shadow_near>0 ? H.receivers[page].panel_depth : H.receivers[page].color, H.nearest},
            {traced ? traced : H.receivers[page].color,H.nearest},
            {NULL,H.nearest},{NULL,H.nearest},{NULL,H.nearest},{NULL,H.nearest}};
        // Section paths have already had a temporal and spatial resolve.
        panels->traced=traced ? (traced==H.radiance ? 1.0f : 2.0f) : 0.0f;
        panels->reserved[0]=(float)wide_frame();
        if (params[27]) panels->wake=water_events;
        panels->reserved[1]=params[24];
        if (params[27]) memcpy(panels->world,params+12,sizeof panels->world);
        panels->specular=!g_disable_reflections && !g_disable_light_specular;
        memcpy(panels->rect, params, sizeof panels->rect);
        memcpy(panels->camera, params+4, sizeof panels->camera);
        panels->inv_fade = params[8];
        SDL_GPUGraphicsPipeline *program=H.reflection_pipe;
        SDL_GPUColorTargetInfo targets[4]={ct,ct,ct,ct};
        int samplers=4;
        PanelMemo *memo=&H.receivers[page].memo;
        bool split=H.receivers[page].fixed.active;
        SDL_GPUGraphicsPipeline *load=split ? H.split_load : H.panel_load;
        SDL_GPUGraphicsPipeline *store=split ? H.split_store : H.panel_store;
        // Learn the key immediately. Wait for a repeated shadow pose before
        // writing the three history targets, especially during combat.
        if (load && !memo->unavailable && poses[page].shadow &&
            panels->count>PANEL_PREFIX && panels->shadow_near>0) {
            // Keep in sync with the two memo variants in reflection.frag.
            unsigned keep=split ? (unsigned)panels->count : (unsigned)panels->count*3/4;
            if (keep<PANEL_PREFIX) keep=PANEL_PREFIX;
            if (!memo->observed || !panel_prefix_matches(&memo->key,panels,keep)) {
                memcpy(&memo->key,panels,offsetof(PanelUniform,reserved));
                memcpy(memo->key.lights,panels->lights,keep*sizeof(PanelLight));
                memcpy(memo->key.image,panels->image,keep*sizeof(PanelImage));
                memo->observed=true;
                memo->valid=false;
            } else if (memo->valid) {
                program=load;
                samplers=7;
                rays[4].texture=memo->sum;
                rays[5].texture=memo->direct;
                rays[6].texture=memo->surface;
            } else if (memo->stable && panel_memo_ready(memo)) {
                program=store;
                targets[1].texture=memo->sum;
                targets[2].texture=memo->direct;
                targets[3].texture=memo->surface;
                memo->valid=true;
            }
        } else {
            memo->observed=memo->valid=false;
        }
        unsigned used=upload_panels(panels,&H.receivers[page].fixed);
        if (split) {
            if (program==H.reflection_pipe) program=H.panel_cache.split;
            rays[samplers++].texture=H.receivers[page].fixed.depth;
        } else if (program==H.reflection_pipe && H.receivers[page].bounded) {
            program=H.panel_cache.bounded;
            rays[4].texture=H.panel_cache.lower;
            samplers=5;
        }
        rp=SDL_BeginGPURenderPass(H.cmd,targets,program==store ? 4 : 1,NULL);
        SDL_BindGPUGraphicsPipeline(rp,program);
        SDL_BindGPUFragmentSamplers(rp,0,rays,samplers);
        SDL_BindGPUFragmentStorageBuffers(rp,0,&H.panel_cache.storage,1);
        float inventory=panels->count;
        panels->count=(float)used;
        SDL_PushGPUFragmentUniformData(H.cmd,0,panels,offsetof(PanelUniform,lights));
        panels->count=inventory;
        SDL_PushGPUFragmentUniformData(H.cmd,1,H.panel_cache.shape,sizeof H.panel_cache.shape);
        SDL_PushGPUFragmentUniformData(H.cmd,2,H.panel_cache.basis,sizeof H.panel_cache.basis);
        SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);
        SDL_EndGPURenderPass(rp);

        ct.texture = H.filtered;
        rp = SDL_BeginGPURenderPass(H.cmd, &ct, 1, NULL);
        SDL_BindGPUGraphicsPipeline(rp, H.filter_pipe);
        SDL_GPUTextureSamplerBinding src[] = {{H.reflection,H.nearest},{H.receivers[page].color,H.nearest}};
        SDL_BindGPUFragmentSamplers(rp, 0, src, 2);
        SDL_PushGPUFragmentUniformData(H.cmd,0,params,8*sizeof(float));
        SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);
        SDL_EndGPURenderPass(rp);
        *reflection = H.filtered;
    }
    return true;
}

typedef struct {
    SDL_GPUTexture *coverage, *reflection, *air;
    bool glow, optics;
} SceneLight;

static SDL_GPUTexture *color_texture(SDL_GPUTextureFormat fmt, Uint32 w, Uint32 h) {
    SDL_GPUTextureCreateInfo ci={.type=SDL_GPU_TEXTURETYPE_2D,.format=fmt,
        .usage=SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width=w,.height=h,.layer_count_or_depth=1,.num_levels=1};
    return SDL_CreateGPUTexture(H.dev,&ci);
}

static bool color_targets(Uint32 w,Uint32 h) {
    const SDL_GPUTextureFormat fp=SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    if(w!=H.color_w || h!=H.color_h) release_color_targets();
    if (!H.linear_frame) {
        H.linear_frame=color_texture(fp,w,h);
        H.ui_frame=color_texture(H.ui_format,w,h);
        if(H.cfg.hdr_proof) H.proof=color_texture(fp,w,h);
        if (!H.linear_frame || !H.ui_frame || (H.cfg.hdr_proof && !H.proof)) {
            release_color_targets();
            return false;
        }
        H.color_w=w; H.color_h=h;
    }
    if(!H.linear_pipe) H.linear_pipe=make_display_pipeline(fp,&k_disp_frag);
    H.ui_drawn=H.movie_frame=false;
    return true;
}

static SDL_GPURenderPass *begin_interface(void) {
    SDL_GPUColorTargetInfo target={.texture=H.ui_frame,.load_op=SDL_GPU_LOADOP_CLEAR,
        .store_op=SDL_GPU_STOREOP_STORE,.clear_color={0,0,0,0}};
    H.ui_drawn=true;
    return SDL_BeginGPURenderPass(H.cmd,&target,1,NULL);
}

static void encode_output(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *dst, OutputMode mode) {
    bool proof=dst==H.proof;
    bool offscreen=dst==H.offscreen;
    SDL_GPUGraphicsPipeline **pipe=proof ? &H.proof_pipe : offscreen ? &H.off_preview_pipe :
                                   mode==COLOR_SDR ? &H.preview_pipe : &H.output_pipe;
    SDL_GPUTextureFormat fmt=proof ? SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT :
                             offscreen ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM :
                             mode==COLOR_SDR ? H.ui_format : H.output_format;
    if (!*pipe) *pipe=make_display_pipeline(fmt,&k_output_frag);
    SDL_GPUColorTargetInfo ct={.texture=dst,.load_op=SDL_GPU_LOADOP_DONT_CARE,
                              .store_op=SDL_GPU_STOREOP_STORE};
    SDL_GPURenderPass *rp=SDL_BeginGPURenderPass(cmd,&ct,1,NULL);
    SDL_BindGPUGraphicsPipeline(rp,*pipe);
    SDL_GPUTextureSamplerBinding textures[]={{H.linear_frame,H.nearest},
        {H.ui_drawn ? H.ui_frame : H.linear_frame,H.nearest}};
    SDL_BindGPUFragmentSamplers(rp,0,textures,2);
    DisplayColor *c=&H.cfg.color;
    float unit=80.0f; // scRGB, Windows
#ifdef __APPLE__
    unit=(float)c->paper; // EDR uses diffuse white at 1.0
#endif
    struct {float levels[4]; Uint32 flags[4]; float trim[4];} u={
        {c->peak,c->paper,c->hud,unit},{mode,H.ui_drawn,H.calibration,H.movie_frame},
        {exp2f(c->black*0.05f),exp2f(c->exposure*0.1f),0.01f*c->knee}};
    SDL_PushGPUFragmentUniformData(cmd,0,&u,sizeof u);
    SDL_DrawGPUPrimitives(rp,3,1,0,0);
    SDL_EndGPURenderPass(rp);
}

static void display_pass(SDL_GPUTexture *target, SDL_GPUGraphicsPipeline *pipe,
                         int tw, int th, const SceneLight *ready) {
    DisplayInfo d;
    gpu_display_info(&d);
    float dw = (float)tw, dh = (float)th;
    bool linear=target==H.linear_frame;
    if (linear) H.movie_frame=(d.rgb24 || movie_inset());
    bool hd_ready = false;
    if (d.enabled) {
        if (!ready) {
            init_hd_overlay();
            hd_screen_update(g_vram, d.x, d.y, d.w, d.h, d.rgb24,
                             g_ws_enabled && g_ws_aspect > 1.45f);
        }
        if (d.rgb24 && movie_present(H.cmd,target,tw,th)) return;
        float aspect = display_aspect(&d);
        if (g_ws_enabled && d.rgb24 && d.w == 320 && d.h == 240 && movie_wide()) {
            d.y += 40;
            d.h = 160;
            aspect = 2.0f;
        }
        if (g_pgxp && g_pgxp_cpu && !g_ws_enabled && !H.cfg.software)
            gpu_active_area(&d);
        dh = dw / aspect;
        if (dh > (float)th) {
            dh = (float)th;
            dw = dh * aspect;
        }
        if (!H.calibration && hd_text_has_frame_draws()) {
            // A queued HUD can be suppressed by a scene transition.
            // Only allocate a compositing pass for actual geometry.
            hd_ready = hd_text_prepare(H.dev, H.cmd, dw, dh, d.w, d.h,
                                       g_ws_wide_display && !d.rgb24);
        }
    }
    SDL_GPUTexture *coverage=ready ? ready->coverage : NULL;
    SDL_GPUTexture *reflection=ready ? ready->reflection : NULL;
    SDL_GPUTexture *air=ready ? ready->air : NULL;
    bool optics=ready && ready->optics;
    bool glow=ready ? ready->glow : prepare_glow(&d, &coverage, &reflection, &optics, &air);
    SDL_GPUColorTargetInfo ct = {.texture = target,
                                 .clear_color = {0, 0, 0, 1},
                                 .load_op = SDL_GPU_LOADOP_CLEAR,
                                 .store_op = SDL_GPU_STOREOP_STORE};
    SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(H.cmd, &ct, 1, NULL);
    if (d.enabled) {
        SDL_GPUViewport vp = {((float)tw - dw) / 2, ((float)th - dh) / 2, dw, dh, 0, 1};
        if (ar_supported() && g_hd_text_enabled && !d.rgb24 &&
            (hd_text_calibration() || (g_ws_wide_display && !hd_screen_is_active()))) {
            float x, y;
            gpu_calibration_offset(&x, &y);
            vp.x += dw*x;
            vp.y += dh*y;
        }
        SDL_SetGPUViewport(rp, &vp);
        SDL_BindGPUGraphicsPipeline(rp, pipe);
        SDL_GPUTextureSamplerBinding ts[] = {
            {H.vram, H.linear},
            {glow ? H.glow[1] : H.vram, H.linear},
            {glow ? H.glow[3] : H.vram, H.linear},
            {optics ? H.optics : H.vram, H.linear},
            {coverage ? coverage : H.vram, H.linear},
            {reflection ? reflection : H.vram, H.linear},
            {air ? air : H.vram, H.linear}};
        SDL_BindGPUFragmentSamplers(rp, 0, ts, 7);
        RenderLayer source = d.rgb24 ? LAYER_FMV : LAYER_UI_2D;
        if (source == LAYER_FMV) H.layers[source]++;
        int mode = source == LAYER_FMV ? H.cfg.video.fmv_scaler : H.cfg.video.scaler;
        if (!d.rgb24 && !mode && H.cfg.smooth)
            mode = SCALE_LINEAR;
        /* A local switch must not change the halo of every other lamp. */
        float gain = glow && g_contrast_lighting ? 1.0f : 0.0f;
        struct { float rect[4]; float scale; uint32_t rgb24, filter, down; float size[3]; uint32_t fx; float levels[4], gain[4], warp[64][2], water_ray[4]; } u = {
            {(float)d.x, (float)d.y, (float)d.w, (float)d.h},
            (float)H.S, d.rgb24 ? 1u : 0u, (unsigned)mode, (unsigned)H.cfg.video.downsample,
            {dw, dh, gain}, (glow ? 1u : 0u) | (coverage ? 2u : 0u) | (reflection ? 4u : 0u) |
                            (gain && g_color_grading ? 8u : 0u) | (glow && ar_title_background() ? 16u : 0u),{0},{0},{{0}},{0}};
        DisplayColor *color=&H.cfg.color;
        u.levels[0]=color->peak; u.levels[1]=color->paper;
        u.levels[2]=0.01f*color->knee; u.levels[3]=exp2f(0.05f*color->black);
        u.gain[0]=exp2f(0.1f*color->exposure);
        if(optics) u.fx|=262144u;
        if(air) u.fx|=524288u;
        if(optics && reflection && d.x/384<2 && H.receivers[d.x/384].liquid) u.fx|=65536u;
        // Sample the game's own per-line water displacement, using
        // pairs of offsets per vec4. No procedural second camera wave.
        if (glow && g_effects.water_effects && g_pgxp_world &&
            g_pgxp_cpu && ar_supported() && !d.rgb24 && !ar_title_background()) {
            const RebornWaterSurface *w=(unsigned)d.x<768 && g_gpu_flip_counter-H.world[d.x/384].flip<=2 ?
                &H.world[d.x/384].water : NULL;
            if ((!w || w->depth>0.f) && ar_water_warp(u.warp)) {
                u.fx|=131072u;
                if (w && w->plane) {
                    memcpy(u.water_ray,w->ray,sizeof w->ray);
                    u.water_ray[3]=w->depth;
                }

            }
        }
        if(linear && !H.movie_frame) u.fx|=64u;
        if(!d.rgb24 && !movie_inset() && !hd_screen_is_active() && ar_lighting_scene() &&
           g_modern_lighting && !ar_title_background() && (!linear || packed_page(&d))) u.fx|=128u;
        if ((u.fx&128u) && (unsigned)d.x<768 && g_gpu_flip_counter-H.world[d.x/384].flip<=2)
            u.gain[1]=H.world[d.x/384].matte;
        if (g_trace_lighting)
            LOGI("colour","flip=%u level=%04x state=%u map=%x live=%d cam=%d page=%d movie=%d hd=%d hdr=%d scene=%d",
                 (unsigned)g_gpu_flip_counter, ar_supported() ? ar_section() : 0,
                 ar_supported() ? ar_phase() : 0,
                 ar_demo_state(), stage4_is_gameplay_live(), g_camera.view_valid,
                 d.x, d.rgb24 || movie_inset(), hd_screen_is_active(), !!(u.fx&64u), !!(u.fx&128u));
        if(auriga_shot) u.fx|=32u|((uint32_t)(255.f*auriga_fade())<<8);
        SDL_PushGPUFragmentUniformData(H.cmd, 0, &u, sizeof u);
        SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);
        if (movie_inset() && g_ws_enabled && !movie_external()) {
            /* Autodoc writes 192x160 into a 368x240 scene. Correct only the
             * scanner, keeping the surrounding live view and weapon. */
            float h = dh*2.f/3.f, w = h*1.2f;
            vp = (SDL_GPUViewport){(tw-w)*.5f,(th-h)*.5f,w,h,0,1};
            SDL_SetGPUViewport(rp,&vp);
            u.rect[0]+=96; u.rect[1]+=40;
            u.rect[2]=192; u.rect[3]=160;
            u.size[0]=w; u.size[1]=h;
            u.filter=H.cfg.video.fmv_scaler;
            SDL_PushGPUFragmentUniformData(H.cmd,0,&u,sizeof u);
            SDL_DrawGPUPrimitives(rp,3,1,0,0);
        }
        if (hd_ready) {
            if (linear) {
                SDL_EndGPURenderPass(rp);
                rp=begin_interface();
                SDL_SetGPUViewport(rp,&vp);
            }
            hd_text_draw(rp, H.cmd, dw, dh, pipe == H.disp_off_pipe || (linear && !H.win));
        }
    }
    SDL_EndGPURenderPass(rp);
    if (movie_inset() && movie_external()) movie_present(H.cmd,target,tw,th);
}

static void color_frame(SDL_GPUTexture *dst,int w,int h,const SceneLight *ready,bool preview) {
    if (!color_targets(w,h)) {
        if (H.cfg.probe_wide) fatal("Cannot allocate graphics sample targets");
        // Do not feed SDR codes to a wide swapchain on allocation failure.
        LOGW("display","No room for HDR targets, falling back to SDR");
        H.cfg.color.mode=COLOR_SDR;
        H.refresh_color=true;
        SDL_GPUColorTargetInfo ct={.texture=dst,.load_op=SDL_GPU_LOADOP_CLEAR,
            .store_op=SDL_GPU_STOREOP_STORE,.clear_color={0,0,0,1}};
        SDL_EndGPURenderPass(SDL_BeginGPURenderPass(H.cmd,&ct,1,NULL));
        return;
    }
    display_pass(H.linear_frame,H.linear_pipe,w,h,ready);
    // Save thumbnails and F12 capture the game without a paused F2 menu.
    if(H.overlay && dst!=H.offscreen) {
        if (!H.ui_drawn) SDL_EndGPURenderPass(begin_interface());
        H.overlay(H.cmd,H.ui_frame,w,h);
    }
    if (H.cfg.hdr_proof) encode_output(H.cmd,H.proof,COLOR_AUTO);
    encode_output(H.cmd,dst,preview ? COLOR_SDR : H.output);
}

static void upload_full_vram(void) {
    /* software renderer: mirror the whole of g_vram into the texture */
    upload_rect(0, 0, VRAM_W, VRAM_H, false);
}

/* bring the VRAM texture up to date before reading the display area */
static void present_prepare(void) {
    if (H.cfg.software)
        upload_full_vram();
    else
        flush_draws();
    ensure_cmd();
}

/* Submit the frame's command buffer, then wait until the frame submitted
 * two frames ago has finished on the GPU. Presenting to a window already
 * blocks on the swapchain, but without one (headless runs, minimised
 * window, fast forward) nothing else stops the emulator from queueing
 * frames faster than the GPU draws them; each queued frame keeps its
 * cycled transfer buffers alive, and memory use grows without bound. */
static void submit_frame(void) {
    Uint64 begin = H.cfg.trace_perf ? SDL_GetTicksNS() : 0;
    SDL_GPUFence *f = SDL_SubmitGPUCommandBufferAndAcquireFence(H.cmd);
    H.cmd = NULL;
    Uint64 queued = H.cfg.trace_perf ? SDL_GetTicksNS() : 0;
    SDL_GPUFence **slot = &H.inflight[H.inflight_pos];
    if (*slot) {
        SDL_WaitForGPUFences(H.dev, true, slot, 1);
        SDL_ReleaseGPUFence(H.dev, *slot);
    }
    if (H.cfg.trace_perf) {
        H.timing.submit_us = (unsigned)((queued - begin) / 1000);
        H.timing.fence_us = (unsigned)((SDL_GetTicksNS() - queued) / 1000);
    }
    *slot = f;
    H.inflight_pos = (H.inflight_pos + 1) % 2;
}

static void ensure_offscreen(int w, int h) {
    if (H.offscreen && H.off_w == w && H.off_h == h) return;
    if (H.offscreen)
        SDL_ReleaseGPUTexture(H.dev, H.offscreen);
    H.offscreen = make_texture(w, h, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET |
                                     SDL_GPU_TEXTUREUSAGE_SAMPLER);
    H.off_w = w;
    H.off_h = h;
}

/* Include the full display shader in a paced test without reading back
 * pixels, acquiring a real window or interfering with the player's input. */
void render_benchmark(void) { render_probe(1920, 1080); }

int render_msaa(void) { return H.samples == SDL_GPU_SAMPLECOUNT_1 ? 0 : 1 << H.samples; }

void render_probe(int w, int h) {
    if (!H.dev) fatal("Benchmark needs hardware rendering");
    present_prepare();
    ensure_offscreen(w, h);
    if (!H.offscreen) fatal("Cannot allocate graphics sample target");
    if (H.cfg.probe_wide) color_frame(H.offscreen, w, h, NULL, true);
    else display_pass(H.offscreen, H.disp_off_pipe, w, h, NULL);
    submit_frame();
}

static void present_split(Uint64 *at, unsigned *us) {
    if (!H.cfg.trace_perf) return;
    Uint64 now = SDL_GetTicksNS();
    *us = (unsigned)((now - *at) / 1000);
    *at = now;
}

void render_present(void) {
    if (!H.dev)
        return;
    if(H.refresh_color && !H.cfg.headless && !set_present_mode(H.cfg.vsync))
        LOGW("display","Cannot refresh output mode: %s",SDL_GetError());
    Uint64 at = H.cfg.trace_perf ? SDL_GetTicksNS() : 0;
    present_prepare();
    if (auriga_show && !auriga_shot && !H.capture_wanted) {
        // During fast-forward don't wait on the display at every emulated
        // refresh. The load interval is outside the recorded workload.
        static unsigned last_chapter=~0u, step;
        static bool first_load=true;
        if(last_chapter!=auriga_chapter){
            first_load=last_chapter==~0u;
            last_chapter=auriga_chapter;
            step=0;
        }
        if(H.win && !H.cfg.headless && !H.cfg.software && (step++ % 32)==0){
            init_hd_overlay();
            SDL_GPUTexture *sw=NULL;
            Uint32 w=0,h=0;
            if(SDL_WaitAndAcquireGPUSwapchainTexture(H.cmd,H.win,&sw,&w,&h) && sw) {
                bool wide=wide_frame();
                if(wide && !color_targets(w,h)) {submit_frame();return;}
                float progress=fminf(1.f,(float)step/(first_load ? 2060 : 1100));
                hd_text_chapter(H.dev,H.cmd,(float)w,(float)h,progress);
                SDL_GPUColorTargetInfo target={
                    .texture=wide ? H.linear_frame : sw, .load_op=SDL_GPU_LOADOP_CLEAR,
                    .store_op=SDL_GPU_STOREOP_STORE, .clear_color={0,0,0,1}
                };
                SDL_GPURenderPass *rp=SDL_BeginGPURenderPass(H.cmd,&target,1,NULL);
                if(wide) {
                    SDL_EndGPURenderPass(rp);
                    rp=begin_interface();
                }
                hd_text_draw(rp,H.cmd,(float)w,(float)h,false);
                SDL_EndGPURenderPass(rp);
                if(wide) encode_output(H.cmd,sw,H.output);
            }
        }
        submit_frame();
        return;
    }
    if (H.win && !H.cfg.headless) {
        present_split(&at, &H.timing.prepare_us);
        SceneLight light={0};
        const SceneLight *ready=NULL;
        // The scene, traced visibility and depth work are independent
        // of the back buffer. Queue them before a possibly blocking
        // swapchain acquire. The display submission and its fence stay
        // on this same queue, preserving order and the in-flight limit.
        // A section using Shadow Maps still schedules the full GI resolve.
        // Its receiver, rather than the direct ray history, marks readiness.
        if (g_ray_tracing && H.direct_page>=0 && H.receivers[H.direct_page].valid &&
            g_gpu_flip_counter-H.receivers[H.direct_page].frame<=1) {
            DisplayInfo d;
            gpu_display_info(&d);
            if (d.enabled && !d.rgb24 && ar_lighting_scene() && !movie_inset()) {
                init_hd_overlay();
                hd_screen_update(g_vram,d.x,d.y,d.w,d.h,d.rgb24,g_ws_enabled && g_ws_aspect>1.45f);
                if (g_pgxp && g_pgxp_cpu && !g_ws_enabled && !H.cfg.software)
                    gpu_active_area(&d);
                light.glow=prepare_glow(&d,&light.coverage,&light.reflection,&light.optics,&light.air);
                ready=&light;
            }
            present_split(&at, &H.timing.light_us);
            if (!SDL_SubmitGPUCommandBuffer(H.cmd))
                fatal("submit traced scene: %s",SDL_GetError());
            H.cmd=NULL;
            ensure_cmd();
        }
        present_split(&at, &H.timing.scene_us);
        SDL_GPUTexture *sw = NULL;
        Uint32 w = 0, h = 0;
        if (!SDL_WaitAndAcquireGPUSwapchainTexture(H.cmd, H.win, &sw, &w, &h)) {
            LOGW("render", "swapchain: %s", SDL_GetError());
        }
        present_split(&at, &H.timing.acquire_us);
        if (sw) {
            H.timing.width=w; H.timing.height=h;
            if(wide_frame() || H.calibration) color_frame(sw,(int)w,(int)h,ready,false);
            else {
                display_pass(sw, H.disp_pipe, (int)w, (int)h, ready);
                if (H.overlay) H.overlay(H.cmd, sw, (int)w, (int)h);
            }
        }
        present_split(&at, &H.timing.display_us);
    } else if (H.capture_wanted || (H.cfg.headless && g_trace_hud_layout)) {
        DisplayInfo d;
        gpu_display_info(&d);
        int h = (d.h > 0 && d.h <= 512 ? d.h : 240) * H.S;
        int w = (int)((float)h * (g_ws_enabled ? g_ws_aspect : 4.0f / 3.0f) + 0.5f);
        ensure_offscreen(w, h);
        if (H.capture_wanted) ensure_download(w, h);
        if (wide_frame() || H.calibration) color_frame(H.offscreen,w,h,NULL,true);
        else display_pass(H.offscreen, H.disp_off_pipe, w, h, NULL);
        if (g_trace_hud_layout)
            LOGI("layout", "%d %d %d %d %d", w, h, d.enabled, d.rgb24, hd_screen_is_active());
        if (!H.capture_wanted) {
            submit_frame();
            return;
        }
        SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(H.cmd);
        SDL_GPUTextureRegion r = {.texture = H.offscreen, .w = (Uint32)w, .h = (Uint32)h, .d = 1};
        SDL_GPUTextureTransferInfo ti = {H.dl_tb, 0, (Uint32)w, (Uint32)h};
        SDL_DownloadFromGPUTexture(cp, &r, &ti);
        SDL_EndGPUCopyPass(cp);
        SDL_GPUFence *f = SDL_SubmitGPUCommandBufferAndAcquireFence(H.cmd);
        H.cmd = NULL;
        SDL_WaitForGPUFences(H.dev, true, &f, 1);
        SDL_ReleaseGPUFence(H.dev, f);
        const uint8_t *p = SDL_MapGPUTransferBuffer(H.dev, H.dl_tb, false);
        free(H.capture);
        H.capture = malloc((size_t)w * (size_t)h * 3);
        for (int i = 0; i < w * h; i++) {
            H.capture[i * 3 + 0] = p[i * 4 + 0];
            H.capture[i * 3 + 1] = p[i * 4 + 1];
            H.capture[i * 3 + 2] = p[i * 4 + 2];
        }
        SDL_UnmapGPUTransferBuffer(H.dev, H.dl_tb);
        H.cap_w = w, H.cap_h = h;
        H.capture_wanted = false;
        return;
    }
    submit_frame();
}

bool render_capture(uint8_t **rgb, int *w, int *h) {
    if (!H.dev)
        return false;
    H.capture_wanted = true;
    bool was_headless = H.cfg.headless;
    H.cfg.headless = true;
    render_present();
    H.cfg.headless = was_headless;
    if (!H.capture)
        return false;
    *rgb = H.capture;
    *w = H.cap_w;
    *h = H.cap_h;
    H.capture = NULL;
    return true;
}

const char *render_device_name(void) {
    return H.dev ? SDL_GetGPUDeviceDriver(H.dev) : "none";
}

void render_set_overlay(RenderOverlayFn fn) { H.overlay = fn; }

SDL_GPUDevice *render_gpu_device(void) { return H.dev; }

SDL_GPUTextureFormat render_window_format(void) {
    if (!H.dev || !H.win || H.cfg.headless)
        return SDL_GPU_TEXTUREFORMAT_INVALID;
    return SDL_GetGPUSwapchainTextureFormat(H.dev, H.win);
}

// Off the timed path. Row-major little-endian RGBA16F, linear D65
// Rec.709 in cd/m². Dimensions match the companion SDR PNG.
static bool write_hdr_plane(const char *png,const char *suffix,OutputMode mode) {
    char path[1450];
    if(snprintf(path,sizeof path,"%s.%s",png,suffix)>=(int)sizeof path) return false;
    Uint32 bytes=H.color_w*H.color_h*8;
    SDL_GPUTransferBufferCreateInfo info={.usage=SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD,.size=bytes};
    SDL_GPUTransferBuffer *buf=SDL_CreateGPUTransferBuffer(H.dev,&info);
    if(!buf) return false;
    SDL_GPUCommandBuffer *cmd=SDL_AcquireGPUCommandBuffer(H.dev);
    if(!cmd){SDL_ReleaseGPUTransferBuffer(H.dev,buf);return false;}
    if (mode!=COLOR_AUTO) {
        // Replay the same final transfer shader into FP16 for checking
        // the codes independently of the OS and panel quantization.
        encode_output(cmd,H.proof,mode);
    }
    SDL_GPUCopyPass *cp=SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion r={.texture=H.proof,.w=H.color_w,.h=H.color_h,.d=1};
    SDL_GPUTextureTransferInfo dest={buf,0,H.color_w,H.color_h};
    SDL_DownloadFromGPUTexture(cp,&r,&dest);
    SDL_EndGPUCopyPass(cp);
    SDL_GPUFence *f=SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    bool ok=false;
    if(f && SDL_WaitForGPUFences(H.dev,true,&f,1)){
        void *data=SDL_MapGPUTransferBuffer(H.dev,buf,false);
        if(data){
            ok=SDL_SaveFile(path,data,bytes);
            SDL_UnmapGPUTransferBuffer(H.dev,buf);
        }
    }
    if(f) SDL_ReleaseGPUFence(H.dev,f);
    SDL_ReleaseGPUTransferBuffer(H.dev,buf);
    return ok;
}

bool render_write_hdr(const char *png) {
    if (!H.cfg.hdr_proof) return true;
    if (H.cmd || !H.proof || !H.color_w || !H.color_h) return false;
    if (!write_hdr_plane(png,"rgba16f",COLOR_AUTO)) return false;
    if (H.calibration && !H.chart_saved) {
        if (!write_hdr_plane(png,"scrgb16f",COLOR_SCRGB) ||
            !write_hdr_plane(png,"pq16f",COLOR_PQ)) return false;
        H.chart_saved=true;
    }
    return true;
}

bool render_capture_window(uint8_t **rgb, int *w, int *h) {
    if (!H.dev || !H.win || H.cfg.headless || !H.disp_pipe)
        return false;
    int pw = 0, ph = 0;
    SDL_GetWindowSizeInPixels(H.win, &pw, &ph);
    if (pw <= 0 || ph <= 0)
        return false;
    SDL_GPUTextureFormat fmt = H.ui_format;
    SDL_GPUTextureCreateInfo ti = {
        .type = SDL_GPU_TEXTURETYPE_2D,
        .format = fmt,
        .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width = (Uint32)pw,
        .height = (Uint32)ph,
        .layer_count_or_depth = 1,
        .num_levels = 1,
    };
    SDL_GPUTexture *t = SDL_CreateGPUTexture(H.dev, &ti);
    SDL_GPUTransferBufferCreateInfo bi = {.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD,
                                          .size = (Uint32)(pw * ph * 4)};
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(H.dev, &bi);
    if (!t || !tb) {
        LOGW("render", "window capture: %s", SDL_GetError());
        if (t) SDL_ReleaseGPUTexture(H.dev, t);
        if (tb) SDL_ReleaseGPUTransferBuffer(H.dev, tb);
        return false;
    }
    present_prepare();
    if(wide_frame() || H.calibration) color_frame(t,pw,ph,NULL,true);
    else {
        display_pass(t, H.disp_pipe, pw, ph, NULL);
        if (H.overlay) H.overlay(H.cmd, t, pw, ph);
    }
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(H.cmd);
    SDL_GPUTextureRegion r = {.texture = t, .w = (Uint32)pw, .h = (Uint32)ph, .d = 1};
    SDL_GPUTextureTransferInfo dst = {tb, 0, (Uint32)pw, (Uint32)ph};
    SDL_DownloadFromGPUTexture(cp, &r, &dst);
    SDL_EndGPUCopyPass(cp);
    SDL_GPUFence *f = SDL_SubmitGPUCommandBufferAndAcquireFence(H.cmd);
    H.cmd = NULL;
    SDL_WaitForGPUFences(H.dev, true, &f, 1);
    SDL_ReleaseGPUFence(H.dev, f);
    const uint8_t *p = SDL_MapGPUTransferBuffer(H.dev, tb, false);
    bool bgra = fmt == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM ||
                fmt == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB;
    uint8_t *out = malloc((size_t)pw * (size_t)ph * 3);
    for (int i = 0; i < pw * ph; i++) {
        out[i * 3 + 0] = p[i * 4 + (bgra ? 2 : 0)];
        out[i * 3 + 1] = p[i * 4 + 1];
        out[i * 3 + 2] = p[i * 4 + (bgra ? 0 : 2)];
    }
    SDL_UnmapGPUTransferBuffer(H.dev, tb);
    SDL_ReleaseGPUTransferBuffer(H.dev, tb);
    SDL_ReleaseGPUTexture(H.dev, t);
    *rgb = out;
    *w = pw;
    *h = ph;
    return true;
}

void render_set_smooth(bool smooth) { H.cfg.smooth = smooth; }

void render_hold_display_aspect(bool hold) {
    if (hold && !H.hold_aspect) {
        DisplayInfo d;
        gpu_display_info(&d);
        H.held_aspect = display_aspect(&d);
    }
    H.hold_aspect = hold;
}

static void init_texture_cache(void) {
    H.warm=(ModelCursor){0};
    SDL_GPUSamplerCreateInfo sn = {
        .min_filter = SDL_GPU_FILTER_NEAREST, .mag_filter = SDL_GPU_FILTER_NEAREST,
        .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE};
    sn.min_filter = sn.mag_filter = SDL_GPU_FILTER_LINEAR;
    sn.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
    sn.max_lod = 16.0f;
    const VideoOptions *v = &H.cfg.video;
    H.texture_sampler = H.nearest;
    if (!H.cfg.software && (v->texture_cache || v->texture_filter || v->anisotropy || v->mipmaps)) {
        if (v->texture_filter == TEX_POINT && !v->anisotropy)
            sn.min_filter = sn.mag_filter = SDL_GPU_FILTER_NEAREST;
        if (v->anisotropy) {
            sn.enable_anisotropy = true;
            sn.max_anisotropy = (float)v->anisotropy;
        }
        H.texture_sampler = SDL_CreateGPUSampler(H.dev, &sn);
        if (!H.texture_sampler) {
            LOGW("render", "Texture sampler unavailable, using trilinear: %s", SDL_GetError());
            H.texture_sampler = H.image_sampler;
        }
        int scale = v->texture_filter == TEX_MMPX4 ? 4 : v->texture_filter == TEX_MMPX2 ? 2 : 1;
        init_cache_rgba();
        texcache_init(scale, cache_upload, cache_release);
        int ram_mb=SDL_GetSystemRAM();
        if (ram_mb>=8192) {
#ifdef _WIN32
            // Extra space only on larger hosts. Atlas storage is allocated
            // on demand, never reserved up front.
            texcache_expand(ram_mb>=24576 ? 256 : ram_mb>=16384 ? 192 : 128);
#else
            // SteamOS reports shared RAM after the graphics reservation.
            // Retain the preceding rooms while the new section prefetches.
            texcache_expand(ram_mb>=12288 ? 192 : 96);
#endif
        }
        LOGI("render", "Texture cache filter=%d MMPX=%dx mip=%d anisotropy=%d",
            v->texture_filter, scale, v->mipmaps || v->anisotropy, v->anisotropy);
    }

}

static void init_draw_pipelines(void) {
    SDL_GPUShader *vs = make_shader(&k_draw_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    SDL_GPUShader *fs = make_shader(&k_draw_frag, SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 1);
    for (int z = 0; z <= (H.depth != NULL); z++)
        for (int m = -1; m <= BLEND_MIST; m++)
            H.variants[H.samples].draw_pipe[z][m + 1] = make_draw_pipeline(vs, fs, blend_state(m), z != 0, m == -1);
    SDL_ReleaseGPUShader(H.dev, fs);
    fs = make_shader(&k_hd_frag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0);
    H.variants[H.samples].image_pipe = make_draw_pipeline(vs, fs, image_blend_state(), false, false);
    SDL_ReleaseGPUShader(H.dev, vs);
    SDL_ReleaseGPUShader(H.dev, fs);
    H.variants[H.samples].blit_pipe = make_blit_pipeline();
}

static bool replace_targets(int scale, int requested) {
    SDL_GPUSampleCount samples = SDL_GPU_SAMPLECOUNT_1;
    SDL_GPUTextureCreateInfo ci = {
        .type = SDL_GPU_TEXTURETYPE_2D, .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width = VRAM_W * scale, .height = VRAM_H * scale,
        .layer_count_or_depth = 1, .num_levels = 1
    };
    SDL_GPUTexture *color = SDL_CreateGPUTexture(H.dev, &ci);
    SDL_GPUTexture *read = SDL_CreateGPUTexture(H.dev, &ci);
    SDL_GPUTexture *depth = NULL, *multi = NULL;
    bool region = false;
    if (!color || !read) goto fail;
    if (!H.cfg.software) {
        for (int power = 3; power >= 1; power--) {
            SDL_GPUSampleCount n = (SDL_GPUSampleCount)power;
            if ((1 << power) <= requested &&
                SDL_GPUTextureSupportsSampleCount(H.dev, ci.format, n) &&
                SDL_GPUTextureSupportsSampleCount(H.dev, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, n)) {
                samples = n;
                break;
            }
        }
        ci.sample_count = samples;
        if (samples != SDL_GPU_SAMPLECOUNT_1) {
            if ((samples == SDL_GPU_SAMPLECOUNT_2 || samples == SDL_GPU_SAMPLECOUNT_4) &&
                !SDL_strcmp(SDL_GetGPUDeviceDriver(H.dev), "vulkan")) {
                multi = SDL_CreateGPUTexture(H.dev, &ci);
                region = multi != NULL;
            }
            ci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
            if (!multi) multi = SDL_CreateGPUTexture(H.dev, &ci);
            if (!multi) goto fail;
        }
        ci.format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
        ci.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
        depth = SDL_CreateGPUTexture(H.dev, &ci);
        if (!depth) goto fail;
    }
    if (H.tmp) SDL_ReleaseGPUTexture(H.dev, H.tmp);
    H.tmp = NULL;
    H.tmp_w = H.tmp_h = 0;
    if (H.vram) SDL_ReleaseGPUTexture(H.dev, H.vram);
    if (H.vram_read) SDL_ReleaseGPUTexture(H.dev, H.vram_read);
    if (H.msaa) SDL_ReleaseGPUTexture(H.dev, H.msaa);
    if (H.depth) SDL_ReleaseGPUTexture(H.dev, H.depth);
    H.vram = color;
    H.vram_read = read;
    H.msaa = multi;
    H.region_resolve = region;
    if (region && !H.region_pipe)
        H.region_pipe = make_display_pipeline(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,&k_region_frag);
    H.depth = depth;
    H.depth_clear = depth != NULL;
    H.air.count=H.path_count=0;
    memset(H.world,0,sizeof H.world);
    H.receivers[0].valid = H.receivers[1].valid = false;
    H.S = scale;
    H.samples = samples;
    LOGI("render", "MSAA %dx requested %dx", 1 << H.samples, requested > 0 ? requested : 1);
    if (region) LOGI("render", "Vulkan scissored %dx resolve available", 1 << samples);
    return true;
fail:
    LOGW("render", "Target allocation failed at %dx: %s", scale, SDL_GetError());
    if (multi) SDL_ReleaseGPUTexture(H.dev, multi);
    if (color) SDL_ReleaseGPUTexture(H.dev, color);
    if (read) SDL_ReleaseGPUTexture(H.dev, read);
    return false;
}

// At an integral multiple of 60 Hz the host timer already spaces the
// submissions. Let SDL acquire a third image during a traced close-up.
// The two explicit fences in submit_frame still bound queued GPU work.
// SDL drains the device on a limit change, so never switch per scene.
void render_sync_frame_queue(bool divided_refresh) {
    if (!H.dev || !H.win || H.cfg.headless || H.cfg.software) return;
    bool extra = divided_refresh && H.cfg.vsync && g_path_shadows && g_legacy_60 &&
                 !strcmp(SDL_GetGPUDeviceDriver(H.dev), "vulkan");
    if (extra == H.extra_frame) return;
    unsigned count = extra ? 3 : 2;
    if (SDL_SetGPUAllowedFramesInFlight(H.dev, count)) {
        H.extra_frame = extra;
        LOGI("render", "Vulkan presentation queue limit %u", count);
    } else {
        LOGW("render", "Cannot change presentation queue limit: %s", SDL_GetError());
    }
}

static bool set_present_mode(bool vsync) {
    if (!H.win || H.cfg.headless) return true;
    SDL_GPUPresentMode pm = SDL_GPU_PRESENTMODE_VSYNC;
    if (!vsync) {
        if (SDL_WindowSupportsGPUPresentMode(H.dev, H.win, SDL_GPU_PRESENTMODE_MAILBOX))
            pm = SDL_GPU_PRESENTMODE_MAILBOX;
        else if (SDL_WindowSupportsGPUPresentMode(H.dev, H.win, SDL_GPU_PRESENTMODE_IMMEDIATE))
            pm = SDL_GPU_PRESENTMODE_IMMEDIATE;
    }
    SDL_PropertiesID props=SDL_GetWindowProperties(H.win);
    bool hdr=SDL_GetBooleanProperty(props,SDL_PROP_WINDOW_HDR_ENABLED_BOOLEAN,false);
    const int request=H.cfg.color.mode;
    bool capable=SDL_GPUTextureSupportsFormat(H.dev,SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT,
                     SDL_GPU_TEXTURETYPE_2D,SDL_GPU_TEXTUREUSAGE_COLOR_TARGET|SDL_GPU_TEXTUREUSAGE_SAMPLER);
    OutputMode choice=COLOR_SDR;
    if (hdr && capable && request!=COLOR_SDR && !H.cfg.software) {
        if (request!=COLOR_PQ && SDL_WindowSupportsGPUSwapchainComposition(H.dev,H.win,composition(COLOR_SCRGB)))
            choice=COLOR_SCRGB;
        else if (request!=COLOR_SCRGB && SDL_WindowSupportsGPUSwapchainComposition(H.dev,H.win,composition(COLOR_PQ)))
            choice=COLOR_PQ;
    }
    H.refresh_color=false;
    bool same=H.output==choice && H.output_format!=SDL_GPU_TEXTUREFORMAT_INVALID && H.cfg.vsync==vsync &&
              H.output_format==SDL_GetGPUSwapchainTextureFormat(H.dev,H.win);
    if (same && H.last_hdr==hdr && H.last_request==request) return true;
    H.last_hdr=hdr;
    H.last_request=request;
    if (choice!=COLOR_SDR) {
        if (!SDL_SetGPUSwapchainParameters(H.dev,H.win,composition(choice),pm)) {
            LOGW("display","HDR unavailable: %s",SDL_GetError());
            choice=COLOR_SDR;
        } else {
            SDL_GPUTextureFormat fmt=SDL_GetGPUSwapchainTextureFormat(H.dev,H.win);
            if ((choice==COLOR_SCRGB && fmt!=SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT) ||
                (choice==COLOR_PQ && fmt!=SDL_GPU_TEXTUREFORMAT_R10G10B10A2_UNORM))
                choice=COLOR_SDR;
        }
    }
    if (choice==COLOR_SDR && !SDL_SetGPUSwapchainParameters(H.dev,H.win,composition(COLOR_SDR),pm))
        return false;
    H.output=choice;
    SDL_GPUTextureFormat actual=SDL_GetGPUSwapchainTextureFormat(H.dev,H.win);
    if (actual!=H.output_format) {
        if (H.output_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev,H.output_pipe);
        H.output_pipe=NULL;
        H.output_format=actual;
    }
    if (choice==COLOR_SDR) release_color_targets();
    const char *detail=choice==COLOR_SCRGB ? "Linear / Rec.709 / FP16" :
                       choice==COLOR_PQ ? "ST 2084 / Rec.2020 / 10-bit" :
                       request==COLOR_SDR ? "sRGB" : !hdr ? "sRGB / OS HDR OFF" : "sRGB / HDR unavailable";
    snprintf(H.status,sizeof H.status,"%s   %s",render_output_name(),detail);
    LOGI("display","%s, request=%d format=%d white=%.3f headroom=%.3f",H.status,
         request,(int)actual,SDL_GetFloatProperty(props,SDL_PROP_WINDOW_SDR_WHITE_LEVEL_FLOAT,1),
         SDL_GetFloatProperty(props,SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT,1));
    LOGI("render", "present mode: %s", pm == SDL_GPU_PRESENTMODE_VSYNC ? "vsync" :
         pm == SDL_GPU_PRESENTMODE_MAILBOX ? "mailbox" : "immediate");
    return true;
}

bool render_live_video(const VideoOptions *v, bool vsync) {
    if (!H.dev) return false;
    H.cfg.video.scaler = v->scaler;
    H.cfg.video.fmv_scaler = v->fmv_scaler;
    H.cfg.video.downsample = v->downsample;
    H.cfg.video.true_color = v->true_color;
    H.cfg.video.dithering = v->dithering;
    if (H.cfg.vsync != vsync) {
        if (!set_present_mode(vsync)) return false;
        H.cfg.vsync = vsync;
    }
    return true;
}

/* No device or window rebuild. Keep the ImGui, font, shadow and HD image
 * resources alive. Allocate the replacement attachments before retiring
 * the old ones, so allocation failure can resume the same game. */
bool render_reconfigure(int scale, const VideoOptions *v) {
    if (!H.dev || H.cfg.software || scale < 1 || scale > 8) return false;
    VideoOptions old = H.cfg.video;
    bool targets = H.S != scale || old.msaa != v->msaa;
    bool cache = old.texture_filter != v->texture_filter || old.texture_cache != v->texture_cache ||
                 old.mipmaps != v->mipmaps || old.anisotropy != v->anisotropy;
    if (!targets && !cache) return true;
    Uint64 begin = SDL_GetTicksNS();
    flush_draws();
    if (H.cmd) { SDL_SubmitGPUCommandBuffer(H.cmd); H.cmd = NULL; }
    if (!SDL_WaitForGPUIdle(H.dev)) return false;
    free(scene);
    scene = NULL;
    if (targets) {
        SDL_GPUSampleCount old_count = H.samples;
        /* Include GPU-only draws, mask bits and both display pages. */
        hw_vram_sync(0, 0, VRAM_W, VRAM_H);
        if (!replace_targets(scale, v->msaa)) return false;
        if (old_count != H.samples) {
            if (!H.variants[H.samples].blit_pipe) init_draw_pipelines();
            if (H.light_ssbo && !H.variants[H.samples].s6_pipe[0][0]) init_lighting_pipelines();
        }
        hw_vram_reload();
        SDL_SubmitGPUCommandBuffer(H.cmd);
        H.cmd = NULL;
    }
    H.cfg.video = *v;
    H.cfg.scale = scale;
    /* MMPX surfaces and their relief maps are independent of the render
     * target. VRAM reload invalidates tile stamps, so stale entries are
     * still checked against the new content before reuse. */
    if (cache) {
        texcache_shutdown();
        H.previous = (CacheStats){0};
        if (H.texture_sampler && H.texture_sampler != H.nearest && H.texture_sampler != H.image_sampler)
            SDL_ReleaseGPUSampler(H.dev, H.texture_sampler);
        init_texture_cache();
    }
    LOGI("render", "live %dx MSAA %dx filter %d mip %d AF %d in %.2f ms",
         H.S, 1 << H.samples, v->texture_filter, v->mipmaps, v->anisotropy,
         (SDL_GetTicksNS() - begin) * 1e-6);
    return true;
}

bool render_init(SDL_Window *win, const RenderConfig *cfg) {
    memset(&H, 0, sizeof H);
    memset(&drips,0,sizeof drips);
    H.cfg = *cfg;
    H.output=COLOR_SDR;
    H.ui_format=SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    H.calibration=cfg->calibration;
    if (!H.cfg.color.paper) H.cfg.color=display_defaults();
    H.S = cfg->software ? 1 : (cfg->scale < 1 ? 1 : cfg->scale);
    H.win = win;
    static const ShaderBlob *const shaders[] = {&k_draw_vert, &k_draw_frag, &k_blit_vert,
                                                &k_blit_frag, &k_disp_vert, &k_disp_frag, &k_glow_frag,
                                                &k_hd_frag};
    static const SDL_GPUShaderStage stages[] = {
        SDL_GPU_SHADERSTAGE_VERTEX, SDL_GPU_SHADERSTAGE_FRAGMENT, SDL_GPU_SHADERSTAGE_VERTEX,
        SDL_GPU_SHADERSTAGE_FRAGMENT, SDL_GPU_SHADERSTAGE_VERTEX, SDL_GPU_SHADERSTAGE_FRAGMENT,
        SDL_GPU_SHADERSTAGE_FRAGMENT, SDL_GPU_SHADERSTAGE_FRAGMENT};
    render_require_shaders(shaders, stages, 8);
    H.dev = create_game_device(!cfg->software && g_modern_lighting);
    H.d3d12 = H.dev && !strcmp(SDL_GetGPUDeviceDriver(H.dev), "direct3d12");
    render_require_shaders(NULL, NULL, 0);
    if (!H.dev) {
        LOGE("render", "no usable GPU device: %s", SDL_GetError());
        return false;
    }
    if (win && !cfg->headless) {
        if (!SDL_ClaimWindowForGPUDevice(H.dev, win)) {
            LOGE("render", "claim window: %s", SDL_GetError());
            return false;
        }
        H.ui_format=SDL_GetGPUSwapchainTextureFormat(H.dev,win);
        if (!set_present_mode(cfg->vsync)) return false;
    }
    int W = 1024 * H.S, Ht = 512 * H.S;
    if (!replace_targets(H.S, cfg->video.msaa)) return false;
    H.upload = make_texture(1024, 512, SDL_GPU_TEXTUREUSAGE_SAMPLER);

    SDL_GPUBufferCreateInfo bci = {.usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = VTB_SIZE};
    H.vbuf = SDL_CreateGPUBuffer(H.dev, &bci);
    SDL_GPUTransferBufferCreateInfo tci = {.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
                                           .size = VTB_SIZE};
    H.vtb = SDL_CreateGPUTransferBuffer(H.dev, &tci);
    tci.size = TEX_TB_SIZE;
    H.tex_tb = SDL_CreateGPUTransferBuffer(H.dev, &tci);
    if (!H.vbuf || !H.vtb || !H.tex_tb)
        fatal("gpu buffers: %s", SDL_GetError());

    SDL_GPUSamplerCreateInfo sn = {
        .min_filter = SDL_GPU_FILTER_NEAREST, .mag_filter = SDL_GPU_FILTER_NEAREST,
        .mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST,
        .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
        .address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE};
    H.nearest = SDL_CreateGPUSampler(H.dev, &sn);
    sn.min_filter = sn.mag_filter = SDL_GPU_FILTER_LINEAR;
    H.linear = SDL_CreateGPUSampler(H.dev, &sn);
    sn.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
    sn.max_lod = 16.0f;
    H.image_sampler = SDL_CreateGPUSampler(H.dev, &sn);
    init_texture_cache();
    init_draw_pipelines();
    if (!cfg->software && g_modern_lighting)
        init_lighting();
    if (!cfg->software && g_modern_lighting && (g_contrast_lighting || g_lens_flares))
        ensure_optics();
    H.disp_off_pipe = make_display_pipeline(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, &k_disp_frag);
    if (win && !cfg->headless)
        H.disp_pipe = make_display_pipeline(H.ui_format, &k_disp_frag);
    init_hd_overlay();

    /* clear VRAM textures */
    ensure_cmd();
    SDL_GPUTexture *ts[3] = {H.vram, H.vram_read, H.msaa};
    for (int i = 0; i < (H.msaa ? 3 : 2); i++) {
        SDL_GPUColorTargetInfo ct = {.texture = ts[i], .clear_color = {0, 0, 0, 0},
                                     .load_op = SDL_GPU_LOADOP_CLEAR,
                                     .store_op = SDL_GPU_STOREOP_STORE};
        SDL_EndGPURenderPass(SDL_BeginGPURenderPass(H.cmd, &ct, 1, NULL));
    }
    SDL_SubmitGPUCommandBuffer(H.cmd);
    H.cmd = NULL;

    if (!cfg->software)
        g_gpu_backend = &g_gpu_hw;
    LOGI("render", "GPU device: %s, %s renderer, internal resolution %dx%d",
         SDL_GetGPUDeviceDriver(H.dev), cfg->software ? "software" : "hardware",
         W, Ht);
    return true;
}

void render_shutdown(void) {
    if (!H.dev)
        return;
    if (H.cmd) {
        flush_draws();
        SDL_SubmitGPUCommandBuffer(H.cmd);
        H.cmd = NULL;
    }
    free(scene);
    scene = NULL;
    SDL_WaitForGPUIdle(H.dev);
    for (int i = 0; i < 2; i++)
        if (H.inflight[i]) {
            SDL_ReleaseGPUFence(H.dev, H.inflight[i]);
            H.inflight[i] = NULL;
        }
    H.ndraws = 0;
    if (g_trace_pgxp)
        LOGI("render", "Draws world=%u weapon=%u effects=%u ui=%u film_pass=%u camera=%d H=%u aspect=%.3f",
            H.layers[LAYER_WORLD_3D], H.layers[LAYER_VIEWMODEL_3D], H.layers[LAYER_TRANSPARENT_3D],
            H.layers[LAYER_UI_2D], H.layers[LAYER_FMV], g_camera.view_valid, g_camera.h, g_camera.aspect);
    CacheStats stats = texcache_shutdown();
    if (stats.uploads || stats.fallback)
        LOGI("render", "Cache hits=%u uploads=%u bypass=%u MMPX=%u evictions=%u peak_bytes=%u deferred=%u",
            stats.hits, stats.uploads, stats.fallback, stats.magnified, stats.evictions, stats.peak, stats.deferred);
    release_color_targets();
    if (H.linear_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev,H.linear_pipe);
    if (H.preview_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev,H.preview_pipe);
    if (H.off_preview_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev,H.off_preview_pipe);
    if (H.output_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev,H.output_pipe);
    if (H.proof_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev,H.proof_pipe);
    hd_text_gpu_shutdown(H.dev);
    for (int i = 0; i < 2; ++i) {
        if (H.receivers[i].fixed.depth) SDL_ReleaseGPUTexture(H.dev,H.receivers[i].fixed.depth);
        if (H.receivers[i].panel_depth) SDL_ReleaseGPUTexture(H.dev, H.receivers[i].panel_depth);
        if (H.receivers[i].scene) SDL_ReleaseGPUTexture(H.dev, H.receivers[i].scene);
        if (H.receivers[i].coverage) SDL_ReleaseGPUTexture(H.dev, H.receivers[i].coverage);
        release_panel_memo(&H.receivers[i].memo);
        if (H.receivers[i].color) SDL_ReleaseGPUTexture(H.dev, H.receivers[i].color);
        if (H.receivers[i].depth) SDL_ReleaseGPUTexture(H.dev, H.receivers[i].depth);
    }
    if (H.coverage_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev, H.coverage_pipe);
    if (H.receiver_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev, H.receiver_pipe);
    if (H.panel_load) SDL_ReleaseGPUGraphicsPipeline(H.dev,H.panel_load);
    if (H.panel_store) SDL_ReleaseGPUGraphicsPipeline(H.dev,H.panel_store);
    if (H.split_store) SDL_ReleaseGPUGraphicsPipeline(H.dev,H.split_store);
    if (H.split_load) SDL_ReleaseGPUGraphicsPipeline(H.dev,H.split_load);
    if (H.reflection_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev, H.reflection_pipe);
    if (H.panel_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev, H.panel_pipe);
    if (H.filter_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev, H.filter_pipe);
    if (H.reflection) SDL_ReleaseGPUTexture(H.dev, H.reflection);
    if (H.filtered) SDL_ReleaseGPUTexture(H.dev, H.filtered);
    if (H.optics_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev, H.optics_pipe);
    if (H.streaks) SDL_ReleaseGPUTexture(H.dev, H.streaks);
    if (H.optics) SDL_ReleaseGPUTexture(H.dev, H.optics);
    if (H.glow_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev, H.glow_pipe);
    for (int i = 0; i < 4; ++i)
        if (H.glow[i]) SDL_ReleaseGPUTexture(H.dev, H.glow[i]);
    if (H.flux_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev, H.flux_pipe);
    if (H.surface_map) SDL_ReleaseGPUTexture(H.dev, H.surface_map);
    if (H.room_depth) SDL_ReleaseGPUTexture(H.dev, H.room_depth);
    if (H.shadow_depth) SDL_ReleaseGPUTexture(H.dev, H.shadow_depth);
    if (H.light_ssbo) SDL_ReleaseGPUBuffer(H.dev, H.light_ssbo);
    if (H.probes) SDL_ReleaseGPUTexture(H.dev,H.probes);
    if (H.probe_history) SDL_ReleaseGPUTexture(H.dev,H.probe_history);
    if (H.radiance) SDL_ReleaseGPUTexture(H.dev,H.radiance);
    if (H.paint_transfer) SDL_ReleaseGPUTransferBuffer(H.dev,H.paint_transfer);
    if (H.section_transfer) SDL_ReleaseGPUTransferBuffer(H.dev,H.section_transfer);
    free(H.section_scratch.tree);
    if (H.section_storage) SDL_ReleaseGPUBuffer(H.dev,H.section_storage);
    for (int i=0;i<2;i++) if (H.history[i]) SDL_ReleaseGPUTexture(H.dev,H.history[i]);
    if (H.section_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev,H.section_pipe);
    if (H.direct_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev,H.direct_pipe);
    if (H.visibility_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev,H.visibility_pipe);
    for (int i=0;i<2;i++) if (H.visibility[i]) SDL_ReleaseGPUTexture(H.dev,H.visibility[i]);
    if (H.direct) SDL_ReleaseGPUTexture(H.dev,H.direct);
    for (int i=0;i<2;i++) if (H.soft[i]) SDL_ReleaseGPUTexture(H.dev,H.soft[i]);
    for (unsigned i=0;i<2;i++) {
        if (H.air.march[i]) SDL_ReleaseGPUGraphicsPipeline(H.dev,H.air.march[i]);
        for (unsigned j=0;j<2;j++) {
            if (H.air.light[i][j]) SDL_ReleaseGPUTexture(H.dev,H.air.light[i][j]);
            if (H.air.depth[i][j]) SDL_ReleaseGPUTexture(H.dev,H.air.depth[i][j]);
        }
    }
    if (H.air.filter) SDL_ReleaseGPUGraphicsPipeline(H.dev,H.air.filter);
    if (H.air.resolved) SDL_ReleaseGPUTexture(H.dev,H.air.resolved);
    if (H.path_samples) SDL_ReleaseGPUTexture(H.dev,H.path_samples);
    if (H.region_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev,H.region_pipe);
    if (H.resolve_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev,H.resolve_pipe);
    if (H.path_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev,H.path_pipe);
    if (H.panel_cache.depth) SDL_ReleaseGPUTexture(H.dev,H.panel_cache.depth);
    if (H.panel_cache.lower) SDL_ReleaseGPUTexture(H.dev,H.panel_cache.lower);
    if (H.panel_cache.storage) SDL_ReleaseGPUBuffer(H.dev,H.panel_cache.storage);
    if (H.panel_cache.upload) SDL_ReleaseGPUTransferBuffer(H.dev,H.panel_cache.upload);
    if (H.panel_cache.reduce) SDL_ReleaseGPUGraphicsPipeline(H.dev,H.panel_cache.reduce);
    if (H.panel_cache.split) SDL_ReleaseGPUGraphicsPipeline(H.dev,H.panel_cache.split);
    if (H.panel_cache.bounded) SDL_ReleaseGPUGraphicsPipeline(H.dev,H.panel_cache.bounded);
    if (H.room_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev,H.room_pipe);
    if (H.trace_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev,H.trace_pipe);
    if (H.probe_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev,H.probe_pipe);
    mesh_shutdown();
    memset(poses,0,sizeof poses);
    if (H.ray_tb) SDL_ReleaseGPUTransferBuffer(H.dev,H.ray_tb);
    for (int i=0;i<2;++i)
        if (H.receivers[i].tree) SDL_ReleaseGPUBuffer(H.dev,H.receivers[i].tree);
    free(H.tree);
    ray_scene_reset();
    if (H.light_tb) SDL_ReleaseGPUTransferBuffer(H.dev, H.light_tb);
    if (H.shadow_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev, H.shadow_pipe);
    for (unsigned i=0; i<SDL_arraysize(H.variants); ++i) {
        PipelineSet *set = &H.variants[i];
        if (set->opaque_depth) SDL_ReleaseGPUGraphicsPipeline(H.dev,set->opaque_depth);
        for (int z=0;z<2;z++) if (set->water[z]) SDL_ReleaseGPUGraphicsPipeline(H.dev,set->water[z]);
        if (set->reflect_world) SDL_ReleaseGPUGraphicsPipeline(H.dev,set->reflect_world);
        if (set->reflect_visible) SDL_ReleaseGPUGraphicsPipeline(H.dev,set->reflect_visible);
        if (set->traced_visible) SDL_ReleaseGPUGraphicsPipeline(H.dev,set->traced_visible);
        if (set->traced_world) SDL_ReleaseGPUGraphicsPipeline(H.dev,set->traced_world);
        for (int z=0; z<2; ++z)
            for (int m=0; m<5; ++m) {
                if (set->draw_pipe[z][m]) SDL_ReleaseGPUGraphicsPipeline(H.dev,set->draw_pipe[z][m]);
                if (set->s6_pipe[z][m]) SDL_ReleaseGPUGraphicsPipeline(H.dev,set->s6_pipe[z][m]);
            }
        for (int z=0;z<2;++z)
            if (set->draw_pipe[z][BLEND_MIST+1])
                SDL_ReleaseGPUGraphicsPipeline(H.dev,set->draw_pipe[z][BLEND_MIST+1]);
        if (set->image_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev,set->image_pipe);
        if (set->blit_pipe) SDL_ReleaseGPUGraphicsPipeline(H.dev,set->blit_pipe);
    }
    SDL_DestroyGPUDevice(H.dev);
    if (rq.lib) SDL_UnloadObject(rq.lib);
    SDL_zero(rq);
    g_rt_hardware = false;
    H.dev = NULL;
}

#ifdef REBORN_GAME_FACILITY
bool render_facility_init(SDL_Window *window, bool offscreen, FacilityHost *host) {
    // Fresh process, before any disc or guest is opened. The lab submits
    // native world meshes, so it has no BSP or guest acceleration structure.
    g_render_driver = "vulkan";
    g_modern_lighting = true;
    g_contrast_lighting = true;
    g_rt_software = true;
    RenderConfig cfg = {.scale = 1, .vsync = true, .headless = offscreen};
    if (!render_init(window, &cfg)) return false;
    if (H.d3d12 || !H.shadow_pipe || !H.variants[H.samples].s6_pipe[1][0] || !H.glow_pipe) {
        render_shutdown();
        return SDL_SetError("The facility requires the Vulkan world renderer");
    }
    *host = (FacilityHost){
        .opaque = H.variants[H.samples].s6_pipe[1][0],
        .prefill = H.variants[H.samples].opaque_depth,
        .shadow = H.shadow_pipe, .lamp = H.shadow_depth,
        .lights = H.light_ssbo, .upload = H.light_tb,
        .glow = H.glow_pipe, .display = H.disp_off_pipe,
        .glow_format = H.receiver_pipe ? SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT
                                       : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM
    };
    SDL_Log("MERIDIAN / gpu_hw world + Stage 6 + flashlight shadow + glow + display");
    return true;
}
#endif
