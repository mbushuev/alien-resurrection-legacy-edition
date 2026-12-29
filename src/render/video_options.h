#pragma once
#include <stdbool.h>

// Persist these values, never the detected state of the current monitor.
typedef enum { COLOR_AUTO, COLOR_SDR, COLOR_SCRGB, COLOR_PQ } OutputMode;
typedef struct DisplayColor {
    int mode, peak, paper, hud, knee, black, exposure;
} DisplayColor;

static inline DisplayColor display_defaults(void) {
    DisplayColor c = {COLOR_AUTO, 800, 120, 100, 55, 0, 0};
    return c;
}

enum { SCALE_NEAREST, SCALE_LINEAR, SCALE_CUBIC, SCALE_LANCZOS };
enum { DOWN_OFF, DOWN_BOX, DOWN_LANCZOS };
enum { TEX_POINT, TEX_LINEAR, TEX_MMPX2, TEX_MMPX4, TEX_JINC };
typedef struct VideoOptions {
    int msaa, downsample, scaler, fmv_scaler;
    int texture_filter, anisotropy;
    bool true_color, dithering, mipmaps, texture_cache;
} VideoOptions;
