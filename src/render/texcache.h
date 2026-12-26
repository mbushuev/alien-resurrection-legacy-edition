#pragma once
#include <stdint.h>
#include <stdbool.h>

typedef struct TextureKey {
    uint16_t tpage, clut;
    uint32_t uv_rect;
    uint64_t content_hash;
} TextureKey;

typedef struct SDL_GPUTexture SDL_GPUTexture;
typedef SDL_GPUTexture *(*CacheUpload)(const uint16_t *src, int w, int h);
typedef void (*CacheRelease)(SDL_GPUTexture *texture);
typedef struct CacheStats {
    unsigned hits, uploads, fallback, magnified, evictions, bytes, peak, deferred;
} CacheStats;
void texcache_init(int scale, CacheUpload upload, CacheRelease release);
CacheStats texcache_shutdown(void);
CacheStats texcache_stats(void);
/* Once per guest VBlank, even without presentation or tracing. */
void texcache_frame(bool pace);
/* Non-wrapping VRAM rectangles. GPU-only writes disable the decoded path. */
void texcache_write(int x, int y, int w, int h, bool gpu_only);
void texcache_copy(int x, int y, int w, int h, int dx, int dy);
SDL_GPUTexture *texcache_get(const uint16_t *vram, uint16_t page, uint16_t clut,
                              uint32_t rect, bool prominent);
