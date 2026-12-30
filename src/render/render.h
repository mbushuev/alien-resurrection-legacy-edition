/*
 * Presentation and hardware rendering (SDL3 GPU API: Metal on macOS,
 * Vulkan / D3D12 elsewhere).
 */
#pragma once
#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stdint.h>

#include "shader_blob.h"
#include "video_options.h"

#ifdef __cplusplus
extern "C" {
#endif

/* GPU device and shaders for the platform's graphics API (gpu_device.c);
 * g_render_driver: "auto", "vulkan" or "direct3d12" (ignored on macOS) */
extern const char *g_render_driver;
extern bool g_rt_software, g_rt_hardware;
SDL_GPUDevice *render_create_device(void);
/* the game renderer's shaders: Direct3D 12 is only chosen if they compile */
void render_require_shaders(const ShaderBlob *const *blobs, const SDL_GPUShaderStage *stages, int n);
SDL_GPUShader *render_create_shader(SDL_GPUDevice *dev, const ShaderBlob *b,
                                    SDL_GPUShaderStage stage, int samplers, int uniforms);
SDL_GPUShader *render_create_shader_ex(SDL_GPUDevice *dev, const ShaderBlob *b,
                                       SDL_GPUShaderStage stage, int samplers,
                                       int storage_buffers, int uniforms);
/* HLSL -> DXBC for Direct3D 12 (Windows: d3dcompiler_47.dll); result is
 * freed with SDL_free */
bool render_hlsl_available(void);
void *render_compile_hlsl(const char *src, const char *profile, size_t *size);

typedef struct RenderConfig {
    VideoOptions video;
    DisplayColor color;
    bool hdr_proof, calibration, probe_wide;
    int scale;          /* internal resolution multiplier (1 = native) */
    bool software;      /* use the software rasterizer, GPU only presents */
    bool headless;      /* no window: render offscreen (screenshots) */
    bool smooth;        /* linear filtering when scaling to the window */
    bool vsync;         /* present with vsync (no tearing) */
    bool trace_perf;    /* break down CPU work and presentation waits */
    bool vsync_paced;   /* one frame in flight: vsync paces emulation */
} RenderConfig;

bool render_init(SDL_Window *win, const RenderConfig *cfg);
void render_shutdown(void);
bool render_live_video(const VideoOptions *v, bool vsync);
void render_sync_frame_queue(bool divided_refresh);
bool render_reconfigure(int scale, const VideoOptions *video);
/* Draw the current display area to the window (or offscreen target). */
void render_present(void);
void render_benchmark(void);
int render_msaa(void);
void render_probe(int width, int height);
typedef struct RenderPerf {
    unsigned width, height; /* acquired output, zero on a skipped present */
    unsigned passes, draws, uploads, evictions, cache_kb, deferred;
    unsigned prepare_us, light_us, scene_us, acquire_us, display_us, submit_us, fence_us;
} RenderPerf;
RenderPerf render_perf(void);
/* Read back the last presented display image as RGB24 (caller frees). */
bool render_capture(uint8_t **rgb, int *w, int *h);
const char *render_device_name(void);

/* In-game overlay: drawn on top of the game image in every window
 * presentation (cmd has no pass open; target holds the game image). */
typedef void (*RenderOverlayFn)(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *target,
                                int w, int h);
void render_set_overlay(RenderOverlayFn fn);
/* A replacement image for the hardware renderer, RGBA with alpha premultiplied:
 * returns its number for image_quad, or -1 */
int render_add_image(const void *rgba, int w, int h, int pitch);
/* load replacements.ini and its images from a folder, if it has one (texpack.c) */
void render_load_texture_pack(const char *dir);
SDL_GPUDevice *render_gpu_device(void);
SDL_GPUTextureFormat render_window_format(void);
SDL_GPUTextureFormat render_ui_format(void);
void render_update_color(const DisplayColor *settings);
void render_display_changed(void);
const char *render_output_name(void);
const char *render_output_status(void);
void render_calibration(bool enabled);
bool render_write_hdr(const char *png_path);
/* Read back the window contents (game image + overlay) at the window's
 * pixel size as RGB24 (caller frees). */
bool render_capture_window(uint8_t **rgb, int *w, int *h);
/* Settings that can change while the game runs. */
void render_set_smooth(bool smooth);
/* Keep showing the current frame at its current aspect ratio (paused game
 * under the overlay) even if the widescreen settings change meanwhile. */
void render_hold_display_aspect(bool hold);

#ifdef __cplusplus
}
#endif
