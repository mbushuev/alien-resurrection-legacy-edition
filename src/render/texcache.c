/* Private decoded atlas regions. The VRAM shader remains authoritative for
 * feedback, wrapping reads and texture windows. No GPU readback on a miss. */
#include "texcache.h"
#include <stdlib.h>
#include <string.h>

/* A single L01S02 encounter uses more than 512 small regions. Keep
 * the payload cap independent of the number of resident keys. */
enum { SLOTS = 2048, BUCKETS = 4096, BUDGET = 64 * 1024 * 1024, WIDTH = 1024 };
typedef struct Entry {
    TextureKey key;
    SDL_GPUTexture *texture;
    uint64_t version, used;
    unsigned bytes;
    struct Entry *next;
} Entry;

static struct {
    Entry entry[SLOTS], *buckets[BUCKETS];
    uint64_t clock, version[32][64]; /* 16 by 16 word tiles */
    unsigned char dirty[512][WIDTH];
    CacheStats stats;
    int scale;
    CacheUpload upload;
    CacheRelease release;
} cache;

void texcache_init(int scale, CacheUpload upload, CacheRelease release) {
    memset(&cache, 0, sizeof cache);
    cache.scale = scale;
    cache.upload = upload;
    cache.release = release;
}

CacheStats texcache_stats(void) { return cache.stats; }

CacheStats texcache_shutdown(void) {
    for (int i = 0; i < SLOTS; i++)
        if (cache.entry[i].texture)
            cache.release(cache.entry[i].texture);
    CacheStats stats = cache.stats;
    memset(&cache, 0, sizeof cache);
    return stats;
}

void texcache_write(int x, int y, int w, int h, bool gpu_only) {
    if (!cache.upload || w <= 0 || h <= 0) return;
    uint64_t stamp = ++cache.clock;
    for (int j = y / 16; j <= (y+h-1) / 16; j++)
        for (int i = x / 16; i <= (x+w-1) / 16; i++)
            cache.version[j][i] = stamp;
    for (int j = y; j < y+h; j++)
        memset(&cache.dirty[j][x], gpu_only, (size_t)w);
}

static bool readable(int x, int y, int w, int h) {
    for (int j = y; j < y+h; j++)
        if (memchr(&cache.dirty[j][x], 1, (size_t)w)) return false;
    return true;
}

void texcache_copy(int x, int y, int w, int h, int dx, int dy) {
    if (cache.upload)
        texcache_write(dx, dy, w, h, !readable(x, y, w, h));
}

static uint64_t version(int x, int y, int w, int h) {
    uint64_t stamp = 0;
    for (int j = y / 16; j <= (y+h-1) / 16; j++)
        for (int i = x / 16; i <= (x+w-1) / 16; i++)
            if (stamp < cache.version[j][i]) stamp = cache.version[j][i];
    return stamp;
}

/* Independent rotational formulation of the pixel rules in McGuire and
 * Gagiu, MMPX (JCGT 10:2, 2021). Keep packed PS1 colours including STP. */
static int light(uint16_t p) {
    if (!p) return 256;
    int sum = 1;
    for (int i = 0; i < 15; i += 5) {
        int c = (p >> i) & 31;
        sum += (c << 3) | (c >> 2);
    }
    return sum;
}

static int bound(int p, int n) { return p < 0 ? 0 : p >= n ? n-1 : p; }

static void magnify(const uint16_t *src, uint16_t *dst, int w, int h) {
    /* Clockwise edge normals and the corner immediately before each edge. */
    static const int dx[] = {0,1,0,-1}, dy[] = {-1,0,1,0};
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
#define AT(i,j) src[bound(y+(j),h)*w + bound(x+(i),w)]
        uint16_t p = AT(0,0), edge[4], corner[4], far[4], out[4];
        bool flat = true;
        for (int i = 0; i < 4; i++) {
            edge[i] = AT(dx[i],dy[i]);
            out[i] = p;
            flat &= edge[i] == p;
        }
        if (!flat) {
            for (int i = 0; i < 4; i++) {
                int l = (i+3)&3;
                corner[i] = AT(dx[i]+dx[l],dy[i]+dy[l]);
                far[i] = AT(dx[i]*2,dy[i]*2);
            }
            int lum = light(p);
            for (int i = 0; i < 4; i++) {
                int l = (i+3)&3, r = (i+1)&3, b = (i+2)&3;
                uint16_t q = edge[i];
                if (q != edge[l] || q == edge[r] || q == edge[b]) continue;
                if (p != corner[i] && (lum < light(q) ||
                    (p != corner[l] && p != corner[r]))) continue;
                if (lum >= light(q) && corner[i] == q && far[i] == p && far[l] == p) continue;
                out[i] = q;
            }
            for (int i = 0; i < 4; i++) {
                int l = (i+3)&3, r = (i+1)&3, b = (i+2)&3;
                uint16_t q = edge[i];
                if (q == p || p != edge[b] || p != far[b]) continue;
                bool junction = p == corner[i] && p == corner[r] &&
                    q == edge[l] && q == edge[r] && q != AT(3*dx[i],3*dy[i]);
                bool tip = light(q) < lum && p == corner[l] && p == corner[b] &&
                    p != edge[l] && p != edge[r] && p != corner[i] && p != corner[r];
                if (junction || tip) out[i] = out[r] = q;
            }
            for (int k = 0; k < 4; k++) {
                /* Visit both horizontal runs before both vertical runs. */
                static const int order[] = {2,0,3,1};
                int i = order[k];
                int l = (i+3)&3, r = (i+1)&3, b = (i+2)&3;
                uint16_t q = edge[i];
                if (q == edge[b] || q == p || q == corner[b] || q == corner[l]) continue;
                if (q == corner[i] && q == edge[r] && q == far[r] && q != edge[l] &&
                    q != AT(2*dx[r]-dx[i],2*dy[r]-dy[i])) out[i] = out[r];
                if (q == corner[r] && q == edge[l] && q == far[l] && q != edge[r] &&
                    q != AT(2*dx[l]-dx[i],2*dy[l]-dy[i])) out[r] = out[i];
            }
        }
        int start = 4*y*w + 2*x;
        dst[start] = out[0];
        dst[start+1] = out[1];
        dst[start+2*w] = out[3];
        dst[start+2*w+1] = out[2];
#undef AT
    }
}

/* Index only the immutable address and rectangle. A write to texture
 * or palette memory still requires a version and content check. */
static Entry **bucket(uint16_t page, uint16_t clut, uint32_t rect) {
    uint32_t key = ((uint32_t)page << 16) | clut;
    uint32_t hash = (key * 0x9e3779b1u) ^ (rect * 0x85ebca6bu);
    return &cache.buckets[(hash ^ (hash >> 16)) & (BUCKETS - 1)];
}

static void discard(Entry *e) {
    Entry **p = bucket(e->key.tpage, e->key.clut, e->key.uv_rect);
    while (*p != e) p = &(*p)->next;
    *p = e->next;
    cache.stats.bytes -= e->bytes;
    cache.release(e->texture);
    *e = (Entry){0};
}

static Entry *reserve(unsigned bytes) {
    Entry *empty = NULL;
    for (;;) {
        Entry *oldest = NULL;
        for (int i = 0; i < SLOTS; i++) {
            Entry *e = cache.entry+i;
            if (!e->texture) empty = e;
            else if (!oldest || e->used < oldest->used) oldest = e;
        }
        if (empty && cache.stats.bytes + bytes <= BUDGET) return empty;
        if (!oldest) return NULL;
        cache.stats.evictions++;
        discard(oldest);
    }
}

SDL_GPUTexture *texcache_get(const uint16_t *vram, uint16_t page, uint16_t clut, uint32_t rect) {
    if (!cache.upload) return NULL;
    int u = rect & 255, v = (rect >> 8) & 255;
    int w = (int)((rect >> 16) & 255) - u + 1, h = (int)(rect >> 24) - v + 1;
    int fmt = (page >> 7) & 3, shift = fmt < 2 ? 2-fmt : 0;
    int base = (page & 15)*64, x = base + (u >> shift), y = ((page & 16) << 4) + v;
    int words = base + ((u+w-1) >> shift) + 1 - x;
    int cx = (clut & 63)*16, cy = (clut >> 6) & 511, colors = fmt == 0 ? 16 : fmt == 1 ? 256 : 0;
    if (w <= 0 || h <= 0 || x+words > WIDTH || cx+colors > WIDTH) goto miss;
    uint64_t stamp = version(x,y,words,h);
    uint64_t pal = colors ? version(cx,cy,colors,1) : 0;
    if (pal > stamp) stamp = pal;
    Entry *match = NULL;
    Entry **head = bucket(page, clut, rect);
    for (Entry *e = *head; e; e = e->next) {
        if (e->key.tpage == page && e->key.clut == clut && e->key.uv_rect == rect) {
            match = e;
            if (e->version == stamp) goto reuse;
            break;
        }
    }
    if (!readable(x,y,words,h) || (colors && !readable(cx,cy,colors,1))) goto miss;
    uint16_t *pixels = malloc((size_t)(w*h)*sizeof *pixels);
    if (!pixels) goto miss;
    uint64_t hash = UINT64_C(14695981039346656037);
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
        int col = u+i;
        uint16_t p = vram[(y+j)*WIDTH + base + (col >> shift)];
        if (colors) {
            unsigned index = fmt == 0 ? (p >> ((col&3)*4)) & 15 : (p >> ((col&1)*8)) & 255;
            p = vram[cy*WIDTH + cx + (int)index];
        }
        pixels[j*w+i] = p;
        hash = (hash ^ p) * UINT64_C(1099511628211);
    }
    if (match && match->key.content_hash == hash) {
        free(pixels);
        match->version = stamp;
        goto reuse;
    }
    if (match) discard(match);
    for (int scale = 1; scale < cache.scale; scale *= 2) {
        uint16_t *up = malloc((size_t)(w*h*4)*sizeof *up);
        if (!up) { free(pixels); goto miss; }
        magnify(pixels,up,w,h);
        free(pixels);
        pixels = up;
        w *= 2;
        h *= 2;
    }
    unsigned bytes = (unsigned)(w*h)*6; /* level zero plus mip chain */
    match = reserve(bytes);
    SDL_GPUTexture *texture = match ? cache.upload(pixels,w,h) : NULL;
    free(pixels);
    if (!texture) goto miss;
    *match = (Entry){{page,clut,rect,hash},texture,stamp,++cache.clock,bytes,*head};
    *head = match;
    cache.stats.bytes += bytes;
    if (cache.stats.bytes > cache.stats.peak) cache.stats.peak = cache.stats.bytes;
    cache.stats.uploads++;
    if (cache.scale > 1) cache.stats.magnified++;
    return texture;
reuse:
    match->used = ++cache.clock;
    cache.stats.hits++;
    return match->texture;
miss:
    cache.stats.fallback++;
    return NULL;
}
