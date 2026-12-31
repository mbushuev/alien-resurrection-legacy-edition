#pragma once
#include <stdint.h>
#include <stdbool.h>

#if defined(_WIN32) || defined(__linux__)
enum { TEXCACHE_SLOTS = 4096 };
#else
enum { TEXCACHE_SLOTS = 2048 };
#endif

typedef struct TextureKey {
    uint16_t tpage, clut;
    uint32_t uv_rect;
    uint64_t content_hash;
} TextureKey;

typedef struct SDL_GPUTexture SDL_GPUTexture;
typedef struct {
    float u, v, rgb[3], texels, variance_u, variance_v;
    uint32_t tile[64], cut[128];
    uint32_t mount; // nonzero for stable MAP face identity during section enumeration
    float power; // mean linear energy relative to peak over the fitted screen
    bool screen;
    bool accent; // compact display or small fixture below the primary cut
} PanelSeed;
uint64_t texcache_stamp(uint16_t page, uint16_t clut, uint32_t rect);
PanelSeed texcache_proxy(const uint16_t *decoded, int w, int h, int u, int v);
const PanelSeed *texcache_panel(uint16_t page, uint16_t clut, uint32_t rect, SDL_GPUTexture *tex);
typedef SDL_GPUTexture *(*CacheUpload)(const uint16_t *src, int w, int h);
typedef void (*CacheRelease)(SDL_GPUTexture *texture);
typedef struct CacheStats {
    unsigned hits, uploads, fallback, magnified, evictions, bytes, peak, deferred;
} CacheStats;
void texcache_init(int scale, CacheUpload upload, CacheRelease release);
void texcache_expand(unsigned mib);
CacheStats texcache_shutdown(void);
CacheStats texcache_stats(void);
/* Once per guest VBlank, even without presentation or tracing. */
void texcache_frame(bool pace);
bool texcache_spare(void);
void texcache_restoring(bool enabled);
bool texcache_variant_space(void);
void texcache_prefetch(const uint16_t *vram, TextureKey key, CacheUpload upload_map);
/* Non-wrapping VRAM rectangles. GPU-only writes disable the decoded path. */
void texcache_write(int x, int y, int w, int h, bool gpu_only);
void texcache_copy(int x, int y, int w, int h, int dx, int dy);
/* For a textured PS1 semi-transparent primitive, which passes can
 * produce any fragments? Unknown VRAM must keep both. */
enum { TEX_SOLID = 1, TEX_BLEND = 2, TEX_BOTH = TEX_SOLID | TEX_BLEND, TEX_COVERED = 4 };
SDL_GPUTexture *texcache_get(const uint16_t *vram, uint16_t page, uint16_t clut,
                              uint32_t rect, bool prominent, unsigned *passes);
/* Optional companion map keyed and invalidated with the decoded colour.
 * Only this API also reports TEX_COVERED for tiles without transparent
 * holes. Combined with a single pass this implies constant mask/alpha. */
SDL_GPUTexture *texcache_surface(const uint16_t *vram, uint16_t page, uint16_t clut,
                                uint32_t rect, bool prominent, unsigned *passes,
                                CacheUpload upload_map, SDL_GPUTexture **map);

/* The seed is borrowed until the next cache operation. Return it alongside
 * the colour so world triangles do not walk the same hash chain twice. */
SDL_GPUTexture *texcache_lookup(const uint16_t *vram, uint16_t page, uint16_t clut,
                                uint32_t rect, bool prominent, unsigned *passes,
                                CacheUpload upload_map, SDL_GPUTexture **map,
                                const PanelSeed **panel_out);
