/* Run with texcache.c. Synthetic inputs only. */
#include "texcache.h"
#include "relief.h"
#include <assert.h>
#include <string.h>

static int colors, materials, releases;
static uint16_t ram[1024*512];
static unsigned char ids[32];

static SDL_GPUTexture *color(const uint16_t *src, int w, int h) {
    assert(src && w == 16 && h == 16);
    return (SDL_GPUTexture *)&ids[++colors];
}
static SDL_GPUTexture *detail(const uint16_t *src, int w, int h) {
    assert(src && w == 4 && h == 4);
    return (SDL_GPUTexture *)&ids[16 + ++materials];
}
static void release(SDL_GPUTexture *t) {
    assert(t);
    ++releases;
}

int main(void) {
    uint16_t tile[16];
    uint8_t rgba[4*8*4];
    memset(rgba, 77, sizeof rgba);
    for (int i = 0; i < 16; ++i) tile[i] = i & 1 ? 0x4210 : 0xc210;
    tile[4] = 0;
    relief_tile(tile, 4, 4, rgba, 8);
    for (int i = 0; i < 32; ++i) {
        uint8_t *p = rgba + 4*i;
        if (i%8 < 4) {
            assert(p[0] == 128 && p[1] == 128 && p[3] == 255);
        } else {
            assert(p[0] == 77 && p[3] == 77);
        }
    }
    tile[5] = 0x8000;
    tile[6] = 0x7fff;
    relief_tile(tile, 4, 4, rgba, 8);
    assert(rgba[4*9] > 128 && rgba[4*9+3] < 255);
    assert(rgba[4*10+3] == 255);

    const uint32_t box = 0x03030000;
    texcache_init(4, color, release);
    SDL_GPUTexture *m = NULL, *c = texcache_get(ram, 256, 0, box, true, NULL);
    assert(c && colors == 1 && materials == 0);
    assert(texcache_surface(ram, 256, 0, box, true, NULL, detail, &m) == c && m);
    assert(colors == 1 && materials == 1);
    SDL_GPUTexture *saved = m;
    assert(texcache_surface(ram, 256, 0, box, true, NULL, NULL, &m) == c && !m);
    assert(texcache_surface(ram, 256, 0, box, true, NULL, detail, &m) == c && m == saved);
    assert(texcache_stats().bytes == (16*16 + 4*4)*6);
    ram[0] = 0x7fff;
    texcache_write(0,0,1,1,false);
    assert(texcache_surface(ram, 256, 0, box, true, NULL, detail, &m) != c && m != saved);
    assert(releases == 2 && colors == 2 && materials == 2);
    texcache_write(0,0,1,1,true);
    assert(!texcache_surface(ram, 256, 0, box, true, NULL, detail, &m) && !m);
    unsigned passes = 0;
    for (int i = 0; i < 4; ++i) {
        static const unsigned expect[] = {TEX_COVERED | TEX_SOLID, TEX_SOLID,
                                          TEX_COVERED | TEX_BLEND, TEX_COVERED | TEX_BOTH};
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 4; ++x) ram[y*1024+x] = i < 2 ? 31 : 0x8000;
        if (i == 1) ram[3] = 0;
        if (i == 3) ram[3] = 31;
        texcache_write(0,0,4,4,false);
        c = texcache_surface(ram, 256, 0, box, true, &passes, NULL, NULL);
        assert(c && passes == expect[i]);
        assert(texcache_get(ram, 256, 0, box, true, &passes) == c && passes == (expect[i] & TEX_BOTH));
        assert(texcache_surface(ram, 256, 0, box, true, &passes, NULL, NULL) == c && passes == expect[i]);
    }
    texcache_shutdown();
    assert(releases == colors + materials);
    return 0;
}
