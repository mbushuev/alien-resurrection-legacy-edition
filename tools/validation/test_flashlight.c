/* cc -std=c11 -O2 tools/validation/test_flashlight.c src/platform/flashlight_sfx.c -lm */
#include "../../src/platform/flashlight_sfx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { FRAMES = 6144 };
static int16_t block[FRAMES * 2], full[FRAMES * 2], previous[FRAMES * 2];

int main(void) {
    flashlight_sfx_init();
    for (int on = 0; on < 2; ++on) {
        memset(block, 0, sizeof block);
        memset(full, 0, sizeof full);
        flashlight_sfx_start(on);
        for (int i = 0; i < FRAMES; i += 32)
            flashlight_sfx_mix(block + 2 * i, 32);
        flashlight_sfx_start(on);
        flashlight_sfx_mix(full, FRAMES);
        if (memcmp(full, block, sizeof full) || !memcmp(previous, block, sizeof block)) return 1;
        memcpy(previous, block, sizeof block);
        int peak = 0, sum = 0;
        for (int i = 0; i < FRAMES; ++i) {
            int v = block[2 * i];
            if (v != block[2 * i + 1] || (i >= 44100 / 8 && v)) return 2;
            if (abs(v) > peak) peak = abs(v);
            sum += v;
            full[2 * i] = 32767;
            full[2 * i + 1] = -32768;
        }
        printf("on=%d peak=%d mean=%.3f\n", on, peak, (double)sum / FRAMES);
        if (peak < 3000 || peak > 11000 || abs(sum) > FRAMES * 2 || block[0]) return 3;
        flashlight_sfx_start(on);
        flashlight_sfx_mix(full, FRAMES);
        for (int i = 0; i < FRAMES; ++i)
            if (full[2 * i] <= 0 || full[2 * i + 1] >= 0) return 4;
        memset(block, 0, sizeof block);
        flashlight_sfx_start(on);
        flashlight_sfx_stop();
        flashlight_sfx_mix(block, FRAMES);
        for (int i = 0; i < FRAMES * 2; ++i)
            if (block[i]) return 5;
    }
    return 0;
}
