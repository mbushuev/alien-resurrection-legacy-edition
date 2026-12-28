#pragma once
#include <stdbool.h>
#include <stdint.h>

// Match room_light_set in lighting_perpixel.frag. The entire triangle
// must stay in one leaf. Leave a margin for FP contraction and interpolation.
static inline bool light_cell_mask(const uint32_t cells[][2], unsigned count,
                                   const float probe[3][3], uint32_t *mask) {
    unsigned at = 0;
    for (unsigned step = 0; step < 48 && at < count; ++step) {
        uint32_t split = cells[at][0], data = cells[at][1];
        unsigned axis = split & 65535u;
        if (axis == 3) {
            *mask = data;
            return true;
        }
        if (axis > 2) return false;
        float cut = (int16_t)(split >> 16);
        if (probe[0][axis] < cut-0.25f && probe[1][axis] < cut-0.25f && probe[2][axis] < cut-0.25f)
            at = data & 65535u;
        else if (probe[0][axis] > cut+0.25f && probe[1][axis] > cut+0.25f && probe[2][axis] > cut+0.25f)
            at = data >> 16;
        else return false;
    }
    return false;
}
