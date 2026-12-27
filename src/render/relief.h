/* Compact material estimates for the decoded PS1 tile, before MMPX.
 * RG encode dH/du and dH/dv, B finish, A diffuse cavity visibility.
 * The palette flag bit is not colour. Neither transparent holes nor the
 * next tile in VRAM should contribute a height step. */
#pragma once
#include <stdint.h>

static int relief_height(uint16_t c) {
    return 2 * (c & 31) + 5 * ((c >> 5) & 31) + ((c >> 10) & 31);
}

static int relief_delta(uint16_t c, int center) {
    int d = c ? relief_height(c) - center : 0;
    return d < -56 ? -56 : d > 56 ? 56 : d;
}

static void relief_tile(const uint16_t *src, int w, int h, uint8_t *dst, int pitch) {
    for (int y = 0; y < h; ++y) {
        const uint16_t *row = src + y*w;
        const uint16_t *up = y ? row-w : row;
        const uint16_t *down = y+1 < h ? row+w : row;
        for (int x = 0; x < w; ++x) {
            uint8_t *out = dst + (y*pitch+x)*4;
            uint16_t c = row[x];
            if (!c) {
                out[0] = out[1] = 128;
                out[2] = 0;
                out[3] = 255;
                continue;
            }
            int l = x ? x-1 : x, r = x+1 < w ? x+1 : x;
            int lum = relief_height(c);
            int left = relief_delta(row[l], lum), right = relief_delta(row[r], lum);
            int top = relief_delta(up[x], lum), bottom = relief_delta(down[x], lum);
            int tl = relief_delta(up[l], lum), tr = relief_delta(up[r], lum);
            int bl = relief_delta(down[l], lum), br = relief_delta(down[r], lum);
            int du = 2*(right-left) + tr-tl + br-bl;
            int dv = 2*(bottom-top) + bl-tl + br-tr;
            int pit = 2*(top+bottom+left+right) + tl+tr+bl+br;
            int red = c & 31, green = (c >> 5) & 31, blue = (c >> 10) & 31;
            int hi = red > green ? red : green, lo = red < green ? red : green;
            int chroma = (blue > hi ? blue : hi) - (blue < lo ? blue : lo);
            // Suppress embossed lettering on painted and emissive areas.
            int weight = chroma >= 10 ? 6 : 16 - chroma;
            int finish = 255 - chroma * 24;
            if (lum < 56) finish = finish * lum / 56;
            if (lum > 174) finish = finish * (248 - lum) / 74;
            out[0] = (uint8_t)(128 + du * weight / 64);
            out[1] = (uint8_t)(128 + dv * weight / 64);
            out[2] = (uint8_t)(finish < 0 ? 0 : finish);
            out[3] = (uint8_t)(255 - (pit > 0 ? pit * weight / 128 : 0));
        }
    }
}
