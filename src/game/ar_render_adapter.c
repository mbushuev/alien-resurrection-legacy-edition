// NTSC-U presentation bridge. Keep the address map out of the backend.
#include "ar_render_adapter.h"
#include "ar_particles.h"
#include "../hw/gpu.h"
#include "../platform/movie.h"
#include "../runtime/auriga.h"
#include "../runtime/legacy.h"
#include "../runtime/controls_stage4.h"
#include "../runtime/camera.h"
#include "../runtime/psx.h"
#include "../render/stage6_gpu.h"
#include <stdlib.h>

bool ar_supported(void) { return g_region==REGION_USA; }
uint16_t ar_section(void) { return mem_r16(0x800a4612u); }
uint16_t ar_phase(void) { return mem_r16(0x800a4610u); }
uint8_t ar_level(void) { return mem_r8(0x800a4612u); }
uint16_t ar_atlas(void) { return mem_r16(0x800a474cu); }
uint32_t ar_map(void) { return mem_r32(0x800a4758u); }
uint32_t ar_demo_state(void) { return mem_r32(rg(0x800a48c4u)); }
bool ar_campaign_section(unsigned id) { return (id&255)>0 && (id&255)<=12; }
bool ar_smoke(unsigned page,unsigned palette) { return fx_smoke(page,palette); }
bool ar_swimming(void) { return mem_r32(0x800a8758u)!=0; }
bool ar_water_tinted(void) {
    // NTSC-U's MAP colour builder reads the live RGB gains at 8001A8A8.
    // Its red quarter gain starts one flip after the ripple table. Identify
    // that exact transform, never infer tint from a blue/green texture.
    unsigned red=mem_r32(0x80092aa4u), green=mem_r32(0x80092aa8u);
    return red && red<=255 && red*4==green && green==mem_r32(0x80092AACu);
}

bool ar_water_warp(float warp[64][2]) {
    uint32_t table=mem_r32(0x800a8758u)&0x1fffffffu;
    if (table<0x10000u || table>0x200000u-2048u) return false;
    for (unsigned row=0;row<64;row++) {
        // Smooth the integer steps in guest space. Sampling
        // only one scanline made straight ribs visibly kink.
        for (int tap=-3;tap<=3;tap++) {
            int line=(int)row*4+tap*2;
            uint32_t v=mem_r32(table+4*(line<0 ? 0 : line));
            int x=(int16_t)v,y=(int16_t)(v>>16);
            // SXY borrows from the high half for negative X.
            if (x<0) y++;
            float w=(4-abs(tap))*(1.f/16.f);
            if (abs(x)<=16) warp[row][0]+=x*w;
            if (abs(y)<=16) warp[row][1]+=y*w;
        }
    }
    return true;
}

void ar_air_frame(AirField *field,bool fog) {
    // Optically thin dust needs an incident source. No ambient pedestal.
    field->profile=(AirProfile){fog ? .0000012f : .0000009f,.84f,1.f,.26f};
    if (!fog || !ar_supported()) return;
    field->seconds=(float)(g_gpu_flip_counter%65536)/60.f;
    if (auriga_shot && auriga_study && !auriga_reference) {
        // The study rig feeds the same local medium list as live steam.
        field->seconds=auriga_ticks/60.f;
        for (int j=-1;j<=1;j+=2) {
            float p[3]={5380+j*121,1410,4300-j*43};
            air_puff(field,p,184,.94f);
        }
    }
    for (unsigned i=0;i<8;i++) {
        uint32_t bits=fx_dword(g_ram+0xa9018+4*i);
        for (unsigned j=0;bits;j++,bits>>=1) {
            if (!(bits&1)) continue;
            const uint8_t *p=g_ram+0xa9038+140*(32*i+j);
            unsigned addr=fx_dword(p+68)&0x1fffffff;
            if (addr<0x10000 || addr>0x200000-12) continue;
            const uint8_t *t=g_ram+addr;
            if (!fx_smoke(fx_word(t),fx_word(t+2))) continue;
            float size=fmaxf(t[8]*fx_word(p+84),t[9]*fx_word(p+86))/4096.f;
            float power=fmaxf(p[72],fmaxf(p[73],p[74]))/128.f;
            if (size<4 || power<.04f) continue;
            float v[3]={fx_world(p),fx_world(p+4),fx_world(p+8)};
            air_puff(field,v,fminf(215,36+.84f*size),fminf(1,power*.65f));
        }
    }
}

// The menu fly-throughs are real MAPs but have no player HUD. Never
// change input or HUD eligibility to get the camera into the renderer.
bool ar_title_background(void) {
    if (!g_path_tracing || g_region!=REGION_USA) return false;
    unsigned level=mem_r8(0x800A4612u);
    // The guest writes the destination ID before retiring the demo MAP.
    return level>=30 && level<=33 && mem_r16(0x800A4610u)==2 &&
           mem_r32(0x800A4630u)==UINT32_MAX && !movie_inset();
}

// A scripted level camera can own the entire view without a HUD or a
// living player. Only admit a resident campaign scene, never a movie.
static bool campaign_camera(void) {
    if (g_region!=REGION_USA || !g_camera.view_valid || !g_camera.h || movie_inset()) return false;
    unsigned level=mem_r8(0x800A4612u);
    // hd_screen_update runs at presentation. At draw time it can still
    // describe the previous load screen, especially on sparse captures.
    return level>=1 && level<=12;
}

bool ar_lighting_scene(void) {
    if (g_region==REGION_USA && mem_r16(0x800A4610u)!=2) return false;
    return stage4_is_gameplay_live() || ar_title_background() || campaign_camera() ||
           (g_path_tracing && g_legacy_demo && mem_r32(0x800A48C4u) && !movie_inset());
}

/* The guest streams these tiles to different pages, CLUTs and offsets
 * in different rooms. Match the packed indices, before palette animation,
 * upscaling or cache admission. Only the two relevant sizes pay for this
 * test. GT4 grids supply the parent rectangle even after subdivision. */
DepthTile ar_depth_tile(uint16_t page, uint32_t rect) {
    unsigned u = rect & 255, v = (rect >> 8) & 255;
    unsigned w = ((rect >> 16) & 255) + 1 - u, h = (rect >> 24) + 1 - v;
    if ((page & 0x180) || (u & 3) ||
        !((w == 40 && h == 40) || (w == 8 && h == 32))) return TILE_OTHER;
    unsigned x = (page & 15)*64 + u/4, y = ((page & 16) << 4) + v;
    if (x + w/4 > VRAM_W || y + h > VRAM_H) return TILE_OTHER;
    uint64_t hash = UINT64_C(14695981039346656037);
    for (unsigned j = 0; j < h; j++)
        for (unsigned i = 0; i < w/4; i++)
            hash = (hash ^ g_vram[(y+j)*VRAM_W + x+i]) * UINT64_C(1099511628211);
    switch (hash) {
    case UINT64_C(0x2dc414dc7a8fc685): return TILE_SIGN;
    case UINT64_C(0x7417fc1248733121): /* top cap */
    case UINT64_C(0x1b9be154107e4f48): return TILE_RAIL;
    case UINT64_C(0xf5fa348781277f59): return TILE_RAIL_SIDE;
    default: return TILE_OTHER;
    }
}

unsigned ar_dynamic_scene_build(RayTree *dest, const float eye[3], unsigned generation, DynamicStats *stats, bool hardware) {
    return dynamic_scene_build(g_ram, g_vram, dest, eye, generation, stats, hardware);
}

void ar_section_local_doors(const float eye[3], unsigned generation) {
    section_local_doors(g_ram, g_vram, eye, generation);
}

void ar_section_raster_lamps(void) {
    section_raster_lamps(g_ram, g_vram);
}

SectionTree *ar_section_rebuild(SectionScratch *scratch, SectionStats *stats, SectionEmitter emit, bool hardware) {
    return section_rebuild(scratch, g_ram, g_vram, stats, emit, hardware);
}

const SectionPaint *ar_section_update(SectionUpdate *update) {
    return section_update(g_ram, g_vram, update);
}

void ar_section_lights(SectionEmitter emit) {
    section_lights(g_ram, emit);
}

void ar_section_coatings(void) {
    section_coatings(g_ram, g_effects.enhanced_materials, g_effects.water_effects);
}

void ar_section_water_tick(unsigned section, uint64_t tick, RebornWake *out) {
    section_water_tick(g_ram, section, tick, out);
}

void ar_section_prioritize_models(ModelCursor *cursor, bool restore) {
    section_prioritize_models(g_ram, cursor, restore);
}

bool ar_section_next_texture(ModelCursor *cursor, TextureKey *key, bool variants) {
    return section_next_texture(g_ram, cursor, key, variants);
}

void ar_section_prewarm(void) {
    section_prewarm(g_ram, g_vram);
}
