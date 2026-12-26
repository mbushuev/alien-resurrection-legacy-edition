/* Run the same 2x and 4x MMPX workloads against both revisions.
 * The checksum covers transparent, STP, high entropy, flat, clamped
 * edges, corners and repeated colours. All inputs are synthetic. */
#include "texcache.h"
#include <stdio.h>
#include <time.h>

static uint16_t ram[1024*512];
static uint32_t hash;
static SDL_GPUTexture *capture(const uint16_t *src, int w, int h) {
    for (int i = 0; i < w*h; i++) hash = (hash ^ src[i]) * 16777619u;
    return (SDL_GPUTexture *)ram;
}
static void release(SDL_GPUTexture *image) { (void)image; }

static unsigned run(int scale) {
    static const uint16_t colors[] = {0, 0x8000, 0xffc0, 0x7fff, 0x001f, 0x7c00, 0x4210, 0x1020};
    uint32_t seed = 0;
    hash = 2166136261u;
    texcache_init(scale, capture, release);
    for (int i = 0; i < 128; i++) {
        int w = 1 + (i*37 % 97), h = 1 + (i*53 % 89);
        for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
            seed = 1664525u * seed + 1013904223u;
            int k = (seed >> 24) & ((1 << (1+i%3))-1);
            if (i%5 == 0) k = ((x/3) + y/7) & 7;
            ram[1024*y+x] = i%7 ? colors[k] : (uint16_t)(seed >> 16);
        }
        texcache_write(0, 0, w, h, false);
        uint32_t box = ((uint32_t)(h-1)<<24) | ((uint32_t)(w-1)<<16);
        if (!texcache_get(ram, 256, 0, box, true, NULL)) return 0;
    }
    texcache_shutdown();
    return hash;
}

int main(void) {
    clock_t start = clock();
    unsigned x2 = run(2), x4 = run(4);
    printf("2x %08x, 4x %08x, %.1f ms\n", x2, x4, 1000.0*(clock()-start)/CLOCKS_PER_SEC);
    /* Golden values from the original full neighbourhood evaluation. */
    return x2 != 0xcfa2cf0eu || x4 != 0xb60ba222u;
}
