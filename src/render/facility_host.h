#pragma once
#include <SDL3/SDL.h>
#include "stage6_lighting_types.h"

#ifdef __cplusplus
extern "C" {
#endif

// The same layout and pipeline objects as an opaque world draw in gpu_hw.c.
// All handles are borrowed until render_shutdown().
typedef struct {
    float x, y;
    float view_pos[4];
    float normal[3];
    uint8_t r, g, b, a;
    float u, v;
    uint32_t info[4];
    float w;
} HwVertex;

typedef struct {
    SDL_GPUGraphicsPipeline *opaque, *prefill, *shadow, *glow, *display;
    SDL_GPUTexture *lamp;
    SDL_GPUTextureFormat glow_format;
    SDL_GPUBuffer *lights;
    SDL_GPUTransferBuffer *upload;
} FacilityHost;

bool render_facility_init(SDL_Window *window, bool offscreen, FacilityHost *host);
int facility_run(int argc, char **argv);

#ifdef __cplusplus
}
#endif
