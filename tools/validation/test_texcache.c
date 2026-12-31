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

static SDL_GPUTexture *get(uint16_t page, uint16_t clut, uint32_t rect) {
    return texcache_get(ram, page, clut, rect, true, NULL);
}

static void test_passes(void) {
    unsigned passes = 99;
    texcache_init(4, upload, release);
    uint32_t pair = 1u << 16;
    ram[0] = ram[1] = 0;
    assert(texcache_get(ram, 256, 0, pair, true, &passes) && !passes);
    ram[0] = 0x8000;
    texcache_write(0,0,1,1,false);
    assert(texcache_get(ram, 256, 0, pair, true, &passes) && passes == TEX_BLEND);
    passes = 0;
    assert(texcache_get(ram, 256, 0, pair, true, &passes) && passes == TEX_BLEND);
    ram[1] = 1;
    texcache_write(1,0,1,1,false);
    assert(texcache_get(ram, 256, 0, pair, true, &passes) && passes == TEX_BOTH);
    ram[0] = 0;
    texcache_write(0,0,1,1,false);
    assert(texcache_get(ram, 256, 0, pair, true, &passes) && passes == TEX_SOLID);
    texcache_write(0,0,1,1,true);
    assert(!texcache_get(ram, 256, 0, pair, true, &passes) && passes == TEX_BOTH);
    texcache_shutdown();
    assert(uploaded == released);
}

static void test_prefetch(void) {
    TextureKey key={.tpage=256, .uv_rect=0x07000000u}; // one column
    texcache_init(1,upload,release);
    texcache_prefetch(ram,key,NULL);
    assert(!texcache_stats().uploads);
    texcache_frame(true);
    texcache_prefetch(ram,key,NULL);
    texcache_prefetch(ram,key,NULL);
    assert(texcache_stats().uploads==1);
    SDL_GPUTexture *a=get(256,0,key.uv_rect);
    assert(a && texcache_stats().uploads==1);
    ram[0]^=123;
    texcache_write(0,0,1,1,false);
    assert(get(256,0,key.uv_rect)!=a && decoded[0]==ram[0]);
    texcache_shutdown();

    texcache_init(1,upload,release);
    texcache_frame(true);
    a=get(256,0,0);
    for (unsigned i=1;i<=12;i++) {
        key.uv_rect=i|(i<<16);
        texcache_prefetch(ram,key,NULL);
    }
    assert(texcache_stats().uploads==8 && !texcache_spare());
    texcache_frame(false);
    for (unsigned i=8;i<=TEXCACHE_SLOTS;i++) assert(get(256,0,i|(i<<16)));
    assert(texcache_stats().evictions==1 && get(256,0,0)==a);
    assert(texcache_stats().evictions==1);
    texcache_shutdown();
    assert(uploaded==released);
}

static void test_panel_seeds(void) {
    uint16_t surface[64*64] = {0};
    for (int y=14; y<22; y++) for (int x=24; x<32; x++)
        surface[64*y+x]=4 | (26<<5) | (5<<10);
    PanelSeed lamp=texcache_proxy(surface,64,64,10,20);
    assert(lamp.accent && lamp.texels==64 && lamp.u==38 && lamp.v==38);
    assert(lamp.rgb[1]>0.8f && lamp.rgb[2]<0.2f);
    for (int y=14; y<22; y++) for (int x=24; x<32; x++)
        surface[64*y+x]=5 | (25<<5) | (24<<10);
    lamp=texcache_proxy(surface,64,64,0,0);
    assert(lamp.accent && lamp.rgb[2]>0.7f);
    for (int y=14; y<22; y++) for (int x=24; x<40; x++)
        surface[64*y+x]=0x7fff;
    lamp=texcache_proxy(surface,64,64,0,0);
    assert(!lamp.accent && lamp.texels==128 && lamp.rgb[0]==1.f);
    // The same narrow emitter in different RGB555 palettes must have
    // the same anchor and footprint, regardless of the dominant channel.
    const unsigned hues[][3]={{26,22,4},{4,7,26},{26,4,4},{4,26,4},{4,26,26}};
    for (unsigned i=0; i<sizeof hues/sizeof *hues; i++) {
        memset(surface,0,sizeof surface);
        const unsigned *c=hues[i];
        for (int x=4; x<60; x++)
            surface[24*64+x]=(uint16_t)(c[0] | c[1]<<5 | c[2]<<10);
        lamp=texcache_proxy(surface,64,64,0,0);
        assert(lamp.accent && lamp.texels==56 && lamp.u==32 && lamp.v==24.5f);
        assert(lamp.variance_u>250 && lamp.variance_v<0.09f);
        for (int j=0; j<3; j++) assert(lamp.rgb[j]==c[j]/31.f);
    }
    for (int i=0; i<64*64; i++) surface[i]=26<<5;
    assert(!texcache_proxy(surface,64,64,0,0).texels);
    memset(surface,0,sizeof surface);
    for (int i=0; i<64; i++) surface[64*i+(i*17)%64]=26<<5;
    assert(!texcache_proxy(surface,64,64,0,0).texels);
    memset(surface,0,sizeof surface);
    surface[100]=0x7fff;
    assert(!texcache_proxy(surface,64,64,0,0).texels);
}

static void test_lookup_revision(void) {
    texcache_init(1, upload, release);
    // The tile at zero uses index 1 in a palette on line 16.
    ram[0] = 1;
    ram[16*1024+1] = 123;
    const PanelSeed *seed = NULL;
    SDL_GPUTexture *a = texcache_lookup(ram,0,16*64,0,true,NULL,NULL,NULL,&seed);
    assert(a && seed && decoded[0] == 123);
    assert(seed == texcache_panel(0,16*64,0,a));
    assert(get(0,16*64,0) == a);
    texcache_write(352,0,1,1,false);
    assert(get(0,16*64,0) == a);
    ram[16*1024+1] = 987;
    texcache_write(1,16,1,1,false);
    SDL_GPUTexture *b = texcache_lookup(ram,0,16*64,0,true,NULL,NULL,NULL,&seed);
    assert(b && b != a && seed && decoded[0] == 987);
    assert(get(0,16*64,0) == b);
    texcache_write(0,0,1,1,true);
    assert(!texcache_lookup(ram,0,16*64,0,true,NULL,NULL,NULL,&seed) && !seed);
    texcache_shutdown();
    ram[0] = ram[16*1024+1] = 0;
}

int main(void) {
    test_lookup_revision();
    test_panel_seeds();
    test_passes();
    test_prefetch();
    texcache_init(1, upload, release);
    ram[0] = 0x3210;
    ram[1025] = 0x8000;
    ram[1026] = 0x345;
    ram[1027] = 0xabcd;
    uint32_t rect = 3 << 16;
    SDL_GPUTexture *a = get(0,64,rect);
    assert(a && width == 4 && height == 1 && !memcmp(decoded,ram+1024,8));
    texcache_write(0,0,1,1,false);
    assert(get(0,64,rect) == a); /* unchanged content */
    ram[1025] = 0x1111;
    texcache_write(1,1,1,1,false);
    assert(get(0,64,rect) != a && decoded[1] == 0x1111);
    texcache_write(0,0,1,1,true);
    assert(!get(0,64,rect));
    texcache_copy(0,0,1,1,64,0);
    assert(!get(1,64,rect));
    ram[0] = 0x0201;
    texcache_write(0,0,1,1,false);
    assert(get(128,64,1<<16) && decoded[0] == 0x1111 && decoded[1] == 0x345);
    assert(get(256,0,0) && decoded[0] == ram[0]);
    assert(!get(271,0,255<<16));
    CacheStats stats = texcache_shutdown();
    assert(stats.hits == 1 && stats.fallback == 3 && uploaded == released);
    for (int scale = 2; scale <= 4; scale *= 2) {
        texcache_init(scale,upload,release);
        memset(ram,0,sizeof ram);
        ram[0] = ram[1] = ram[1024] = 0x8001;
        uint32_t tile = 0x02020000;
        assert(get(256,0,tile));
        assert(width == 3*scale && height == width && decoded[0] == 0x8001);
        for (int i = 0; i < width*height; i++)
            assert(decoded[i] == 0 || decoded[i] == 0x8001);
        assert(get(256,0,tile));
        stats = texcache_shutdown();
        assert(stats.magnified == 1 && stats.hits == 1 && uploaded == released);
    }
    /* The L01S02 explosion cycles through more than 512 small regions.
     * Each one should be uploaded just once, even with 4x magnification. */
    texcache_init(4, upload, release);
    SDL_GPUTexture *images[900];
    for (int pass = 0; pass < 3; pass++) {
        for (unsigned i = 0; i < 900; i++) {
            uint32_t uv = (i%30)*8 + ((i/30)*8 << 8);
            uint32_t box = uv | ((uv + 0x0707u) << 16);
            SDL_GPUTexture *image = get(256, 0, box);
            assert(image && width == 32 && height == 32);
            if (!pass) images[i] = image;
            else assert(image == images[i]);
        }
    }
    stats = texcache_stats();
    assert(stats.uploads == 900 && stats.hits == 1800 && !stats.evictions);
    /* Invalidate just one region sharing a version tile with others. */
    ram[0] ^= 1;
    texcache_write(0,0,1,1,false);
    assert(get(256,0,0x07070000u) != images[0]);
    assert(get(256,0,0x070f0008u) == images[1]);
    /* Force slot eviction and reuse. Every handle must be released once. */
    for (unsigned i = 0; i < TEXCACHE_SLOTS; i++)
        assert(get(256,0,i | (i << 16)));
    stats = texcache_shutdown();
    assert(stats.evictions && stats.peak <= 64u*1024*1024 && uploaded == released);

    /* The default cold threshold still protects against speculative
     * variants. Linux can use a little more for shared models. */
    texcache_init(4,upload,release);
    for (unsigned i = 0; i < 10; i++)
        assert(get(256+i,0,0xffff0000u));
    texcache_frame(true);
    assert(!texcache_variant_space());
#ifdef __linux__
    assert(texcache_spare());
#else
    assert(!texcache_spare());
#endif
    texcache_shutdown();

    /* Large regions should still obey the byte cap before slots run out. */
    texcache_init(4,upload,release);
    for (unsigned i = 0; i < 12; i++)
        assert(get(256+i,0,0xffff0000u));
    stats = texcache_shutdown();
    assert(stats.evictions && stats.peak <= 64u*1024*1024 && uploaded == released);

    /* Expanded capacity is opt-in. Retain sixteen 6 MiB surfaces and
     * enforce the new byte cap on the seventeenth. */
    texcache_init(4,upload,release);
    texcache_expand(96);
    for (unsigned i = 0; i < 16; i++)
        assert(get(256 + (i % 8) + (i / 8) * 16,0,0xffff0000u));
    texcache_frame(true);
    assert(!texcache_stats().evictions && !texcache_spare());
    /* Do not evict surfaces from the preceding frame. */
    assert(!get(256,0,0xfefe0000u));
    texcache_frame(true);
    assert(get(256,0,0xfefe0000u));
    stats = texcache_shutdown();
    assert(stats.evictions && stats.peak <= 96u*1024*1024 && uploaded == released);

    /* Windows tiers can keep more than sixteen resident. No change to
     * the per-frame work limit, and a second call must not shrink it. */
    for (unsigned cap=128;cap<=256;cap+=64) {
        texcache_init(4,upload,release);
        texcache_expand(cap);
        texcache_expand(96);
        for (unsigned i=0;i<cap/6;i++) {
            unsigned rect=0xffff0000u|i;
            assert(get(256,0,rect));
        }
        stats=texcache_shutdown();
        assert(!stats.evictions && stats.peak>96u*1024*1024 &&
               stats.peak<=cap*1024*1024 && uploaded==released);
    }

    /* An initial burst should drain on demand, even if a draw initially
     * used the VRAM shader. Blend mode, unused CLUT bits and direct-colour
     * CLUT values do not change decoded pixels. */
    texcache_init(4, upload, release);
    texcache_frame(true);
    a = get(256, 0, 0);
    assert(a && get(256 | 96, 123, 0) == a);
    for (unsigned i = 1; i < 56; i++)
        assert(texcache_get(ram, 256, 0, i | (i << 16), false, NULL));
    assert(!texcache_get(ram, 256, 0, 0x00380038u, false, NULL));
    for (unsigned i = 56; i < 64; i++)
        assert(get(256, 0, i | (i << 16)));
    assert(!get(256, 0, 0x00400040u));
    assert(get(256, 0, 0) == a);
    ram[0] = 0x4321;
    texcache_write(0,0,1,1,false);
    assert(!get(256, 0, 0)); /* no stale pixels */
    assert(texcache_stats().deferred == 3 && texcache_stats().uploads == 64);
    texcache_frame(true);
    assert(get(256, 0, 0) != a && decoded[0] == 0x4321);
    assert(get(256, 0, 0x00400040u));
    assert(!get(256, 0, 0xffff0000u)); /* pixel budget */
    texcache_frame(true);
    assert(get(256, 0, 0xffff0000u)); /* oversized first */
    texcache_frame(false);
    assert(get(257, 0, 0xffff0000u));
    a = get(0, 64, 0);
    assert(a && get(32, 0x8040, 0) == a);
    stats = texcache_shutdown();
    assert(stats.deferred == 4 && uploaded == released);

    /* Adversarial scans over both limits. Adding a single key to
     * a full LRU would evict every entry on each subsequent pass. */
    const unsigned extra=TEXCACHE_SLOTS | ((unsigned)TEXCACHE_SLOTS<<16);
    texcache_init(1, upload, release);
    for (unsigned i = 0; i < TEXCACHE_SLOTS; i++)
        assert(get(256, 0, i | (i << 16)));
    for (int pass = 0; pass < 3; pass++) {
        texcache_frame(true);
        assert(!get(256, 0, extra));
        for (unsigned i = 0; i < TEXCACHE_SLOTS; i++)
            assert(get(256, 0, i | (i << 16)));
    }
    assert(texcache_stats().uploads == TEXCACHE_SLOTS && !texcache_stats().evictions);
    texcache_frame(true);
    a = get(256, 0, 0);
    texcache_frame(true);
    assert(get(256, 0, extra));
    assert(get(256, 0, 0) == a);
    stats = texcache_shutdown();
    assert(stats.evictions == 1 && stats.deferred == 3 && uploaded == released);

    texcache_init(4, upload, release);
    for (int i = 0; i < 10; i++)
        assert(get(256+i, 0, 0xffff0000u));
    texcache_frame(true);
    assert(!get(266, 0, 0xffff0000u));
    texcache_frame(true);
    assert(get(266, 0, 0xffff0000u));
    stats = texcache_shutdown();
    assert(stats.evictions == 1 && stats.deferred == 1 && uploaded == released);
    return 0;
}
