/* No GPU or game data required. */
#include "texcache.h"
#include <assert.h>
#include <string.h>

static int uploaded, released, width, height;
static uint16_t decoded[1024*1024], ram[1024*512];
static SDL_GPUTexture *upload(const uint16_t *src, int w, int h) {
    memcpy(decoded, src, (size_t)w*h*sizeof *src);
    width = w;
    height = h;
    return (SDL_GPUTexture *)&decoded[++uploaded];
}
static void release(SDL_GPUTexture *image) { assert(image); released++; }

int main(void) {
    texcache_init(1, upload, release);
    ram[0] = 0x3210;
    ram[1025] = 0x8000;
    ram[1026] = 0x345;
    ram[1027] = 0xabcd;
    uint32_t rect = 3 << 16;
    SDL_GPUTexture *a = texcache_get(ram,0,64,rect);
    assert(a && width == 4 && height == 1 && !memcmp(decoded,ram+1024,8));
    texcache_write(0,0,1,1,false);
    assert(texcache_get(ram,0,64,rect) == a); /* unchanged content */
    ram[1025] = 0x1111;
    texcache_write(1,1,1,1,false);
    assert(texcache_get(ram,0,64,rect) != a && decoded[1] == 0x1111);
    texcache_write(0,0,1,1,true);
    assert(!texcache_get(ram,0,64,rect));
    texcache_copy(0,0,1,1,64,0);
    assert(!texcache_get(ram,1,64,rect));
    ram[0] = 0x0201;
    texcache_write(0,0,1,1,false);
    assert(texcache_get(ram,128,64,1<<16) && decoded[0] == 0x1111 && decoded[1] == 0x345);
    assert(texcache_get(ram,256,0,0) && decoded[0] == ram[0]);
    assert(!texcache_get(ram,271,0,255<<16));
    CacheStats stats = texcache_shutdown();
    assert(stats.hits == 1 && stats.fallback == 3 && uploaded == released);
    for (int scale = 2; scale <= 4; scale *= 2) {
        texcache_init(scale,upload,release);
        memset(ram,0,sizeof ram);
        ram[0] = ram[1] = ram[1024] = 0x8001;
        uint32_t tile = 0x02020000;
        assert(texcache_get(ram,256,0,tile));
        assert(width == 3*scale && height == width && decoded[0] == 0x8001);
        for (int i = 0; i < width*height; i++)
            assert(decoded[i] == 0 || decoded[i] == 0x8001);
        assert(texcache_get(ram,256,0,tile));
        stats = texcache_shutdown();
        assert(stats.magnified == 1 && stats.hits == 1 && uploaded == released);
    }
    return 0;
}
