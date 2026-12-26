#pragma once
#include <stdbool.h>

enum { SCALE_NEAREST, SCALE_LINEAR, SCALE_CUBIC, SCALE_LANCZOS };
enum { DOWN_OFF, DOWN_BOX, DOWN_LANCZOS };
enum { TEX_POINT, TEX_LINEAR, TEX_MMPX2, TEX_MMPX4, TEX_JINC };
typedef struct VideoOptions {
    int msaa, downsample, scaler, fmv_scaler;
    int texture_filter, anisotropy;
    bool true_color, dithering, mipmaps, texture_cache;
} VideoOptions;
