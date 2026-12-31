/* Private decoded atlas regions. The VRAM shader remains authoritative for
 * feedback, wrapping reads and texture windows. No GPU readback on a miss. */
#include "texcache.h"
#include <stdlib.h>
#include <string.h>

/* A single L01S02 encounter uses more than 512 small regions. Keep
 * the payload cap independent of the number of resident keys. */
enum { SLOTS = TEXCACHE_SLOTS, BUCKETS = SLOTS * 2, BASE_BUDGET = 64 * 1024 * 1024, WIDTH = 1024 };
#ifdef __linux__
/* Menu and level data can already occupy 55 MiB on Deck. Admit a
 * few more cold actor tiles while staying inside the same byte cap.
 * A prefetch is bounded by 65536 upscaled pixels plus a relief map. */
enum { PREFETCH_RESERVE = 3 * 1024 * 1024 };
#else
enum { PREFETCH_RESERVE = 9 * 1024 * 1024 };
#endif
typedef struct Entry {
    TextureKey key;
    PanelSeed panel;
    SDL_GPUTexture *texture, *map;
    bool tried_map;
    uint64_t version, used, checked;
    unsigned bytes, passes;
    struct Entry *next, *older, *newer;
} Entry;

static struct {
    Entry entry[SLOTS], *buckets[BUCKETS];
    Entry *available, *oldest, *newest;
    uint64_t previous, start;
    unsigned uploads, pixels, budget;
    bool paced, restoring;
    uint64_t clock, version[32][64]; /* 16 by 16 word tiles */
    unsigned char dirty[512][WIDTH];
    CacheStats stats;
    int scale;
    CacheUpload upload;
    CacheRelease release;
} cache;

void texcache_init(int scale, CacheUpload upload, CacheRelease release) {
    memset(&cache, 0, sizeof cache);
    cache.budget = BASE_BUDGET;
    cache.scale = scale == 4 || scale == 2 ? scale : 1;
    cache.upload = upload;
    cache.release = release;
    for (int i = 0; i < SLOTS; i++) {
        cache.entry[i].next = cache.available;
        cache.available = &cache.entry[i];
    }
}

/* Extra headroom for MMPX4. Allocate on demand, without raising the
 * per-frame upload limit or touching the cache while a draw is active. */
void texcache_expand(unsigned mib) {
    if (cache.scale != 4 || mib>256 || mib*1024u*1024u<=cache.budget) return;
    cache.budget = mib*1024u*1024u;
}

void texcache_frame(bool pace) {
    cache.previous = cache.start;
    cache.start = cache.clock;
    cache.paced = pace;
    cache.uploads = cache.pixels = 0;
}

CacheStats texcache_stats(void) { return cache.stats; }

CacheStats texcache_shutdown(void) {
    for (int i = 0; i < SLOTS; i++)
        if (cache.entry[i].texture) {
            cache.release(cache.entry[i].texture);
            if (cache.entry[i].map) cache.release(cache.entry[i].map);
        }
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

/* CPU readers of the same atlas must also observe palette-only writes. */
uint64_t texcache_stamp(uint16_t page, uint16_t clut, uint32_t rect) {
    int fmt=(page>>7)&3, shift=fmt<2 ? 2-fmt : 0;
    int x=(page&15)*64, y=(page&16)*16;
    int u=(rect&255)>>shift, v=(rect>>8)&255, r=((rect>>16)&255)>>shift, b=rect>>24;
    if (x+r>=WIDTH || r<u || b<v) return 0;
    uint64_t stamp=version(x+u,y+v,r-u+1,b-v+1);
    int colors=fmt==0 ? 16 : fmt==1 ? 256 : 0;
    if (colors && (clut&63)*16+colors<=WIDTH) {
        uint64_t pal=version((clut&63)*16,(clut>>6)&511,colors,1);
        if (pal>stamp) stamp=pal;
    }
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
        unsigned equal = 0;
        for (int i = 0; i < 4; i++) {
            edge[i] = AT(dx[i],dy[i]);
            out[i] = p;
            equal += edge[i] == p;
        }
        /* Corners, junctions and extended runs all need two adjacent
         * edges of the same non-centre colour. Only a tip can change
         * a pixel without that pair, and it needs exactly one edge
         * equal to the centre. This is common after the first 2x pass. */
        bool pair = (edge[0] != p && (edge[0] == edge[1] || edge[0] == edge[3])) ||
                    (edge[2] != p && (edge[2] == edge[1] || edge[2] == edge[3]));
        if (pair || equal == 1) {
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
                bool tip = equal == 1 && p == corner[l] && p == corner[b] &&
                    p != corner[i] && p != corner[r] && light(q) < lum;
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

/* Keep the eviction order separately from the lookup chains. A burst
 * of new regions must not scan the full cache once per allocation. */
static void unlink_entry(Entry *e) {
    if (e->newer) e->newer->older = e->older;
    else cache.newest = e->older;
    if (e->older) e->older->newer = e->newer;
    else cache.oldest = e->newer;
}

static void touch(Entry *e) {
    e->used = ++cache.clock;
    if (e == cache.newest) return;
    if (e->newer) unlink_entry(e);
    e->older = cache.newest;
    e->newer = NULL;
    if (cache.newest) cache.newest->newer = e;
    else cache.oldest = e;
    cache.newest = e;
}

static void discard(Entry *e) {
    Entry **p = bucket(e->key.tpage, e->key.clut, e->key.uv_rect);
    while (*p != e) p = &(*p)->next;
    *p = e->next;
    unlink_entry(e);
    cache.stats.bytes -= e->bytes;
    cache.release(e->texture);
    if (e->map) cache.release(e->map);
    *e = (Entry){.next = cache.available};
    cache.available = e;
}

static bool make_room(unsigned bytes) {
    while (!cache.available || cache.stats.bytes + bytes > cache.budget) {
        Entry *e = cache.oldest;
        /* Replacing a region still in the current or preceding frame
         * causes a cyclic scan larger than the cache to miss forever. */
        if (!e || (cache.paced && e->used > cache.previous)) return false;
        cache.stats.evictions++;
        discard(e);
    }
    return true;
}

/* Limit both the number of GPU objects and CPU magnification work.
 * One large region can always make progress. No queued copies of VRAM:
 * retry on demand from the current data, including any palette edits. */
static bool saturated(unsigned pixels, bool prominent) {
    if (cache.restoring || !cache.paced || !cache.uploads) return false;
    /* Leave part of each allowance for foreground geometry drawn late
     * in the ordering table, especially doors filling the screen. */
    unsigned limit = prominent ? 64 : 56;
    unsigned area = (prominent ? 512u : 384u) * 1024u;
    return cache.uploads >= limit || cache.pixels + pixels > area;
}

/* Compact, unusually bright regions of a texture can describe a lamp
 * even if the room has no dynamic light node. Measure once on decode,
 * in texture coordinates, before MMPX and any flashlight modulation. */
static PanelSeed panel_seed(const uint16_t *src, int w, int h, int u, int v) {
    PanelSeed s = {0};
    if (w < 8 || h < 8) return s;
    unsigned count = 0, rgb[3] = {0}, x = 0, y = 0;
    uint64_t xx = 0, yy = 0;
    unsigned high = 0, area = (unsigned)(w*h), core = 0;
    for (int j = 0; j < h; ++j) for (int i = 0; i < w; ++i) {
        uint16_t p = src[j*w+i];
        unsigned r = p & 31, g = (p >> 5) & 31, b = (p >> 10) & 31;
        if (r >= 24 || g >= 24 || b >= 24) ++high;
        if (r < 27 && g < 27 && b < 27) continue;
        rgb[0] += r; rgb[1] += g; rgb[2] += b;
        x += i; y += j; xx += i*i; yy += j*j; ++count;
    }
    if (count*2 > area) return s;
    if (count < 8 || count*40 < area) {
        // Some RGB555 palettes never reach 27, even on a lit CRT.
        // Require real highlights and dark surroundings. Include the
        // coloured shoulder of the peak, but be stricter for grey metal.
        if (high < 4 || high*2 > area) return s;
        count = x = y = 0;
        xx = yy = 0;
        memset(rgb, 0, sizeof rgb);
        unsigned dark = 0;
        for (int j = 0; j < h; ++j) for (int i = 0; i < w; ++i) {
            uint16_t p = src[j*w+i];
            unsigned r = p & 31, g = (p >> 5) & 31, b = (p >> 10) & 31;
            unsigned hi = r > g ? r : g, lo = r < g ? r : g;
            if (b > hi) hi = b;
            if (b < lo) lo = b;
            dark += hi <= 14;
            // Keep the colour of the highlights. Use the less variable
            // phosphor around them to size and anchor animated displays.
            if (hi >= 23 || (hi >= 19 && hi-lo >= 7)) {
                rgb[0] += r; rgb[1] += g; rgb[2] += b;
                ++core;
            } else if (hi < 15 || hi-lo < 5) continue;
            x += i; y += j; xx += i*i; yy += j*j; ++count;
        }
        if (core < 8 || core*100 < area || count*3 > area || dark*2 < area) return s;
        s.accent = true;
    }
    s.u = u + 0.5f + (float)x / count;
    s.v = v + 0.5f + (float)y / count;
    for (int i = 0; i < 3; ++i) s.rgb[i] = rgb[i] / (31.0f * (s.accent ? core : count));
    // Equivalent rectangular footprint of the bright texels only.
    // Include the second moment within a single texel.
    float cx = (float)x / count, cy = (float)y / count;
    s.variance_u = (float)xx/count - cx*cx + 1.0f/12;
    s.variance_v = (float)yy/count - cy*cy + 1.0f/12;
    // Reject sparse highlights scattered over a large surface. The
    // equivalent rectangle has area 12*sqrt(variance_u*variance_v).
    if (s.accent && (float)count*count < 1.44f*s.variance_u*s.variance_v)
        return (PanelSeed){0};
    s.texels = (float)count;
    return s;
}

PanelSeed texcache_proxy(const uint16_t *decoded, int w, int h, int u, int v) {
    PanelSeed panel = panel_seed(decoded, w, h, u, v);
    // Area-filter the original texels before magnification. This proxy
    // remains valid even when VRAM changes or the texture is evicted.
    for (int j=0;j<8;++j) for (int i=0;i<8;++i) {
        unsigned r=0,g=0,b=0,n=0,all=0;
        int x0=i*w/8, x1=(i+1)*w/8, y0=j*h/8, y1=(j+1)*h/8;
        for (int y=y0; y<y1 || y==y0; ++y) for (int x=x0; x<x1 || x==x0; ++x) {
            uint16_t p=decoded[y*w+x];
            ++all;
            if (!p) continue;
            r+=p&31; g+=(p>>5)&31; b+=(p>>10)&31; ++n;
        }
        if (n) panel.tile[j*8+i]=(r*255/(31*n)) | ((g*255/(31*n))<<8) |
            ((b*255/(31*n))<<16) | ((n*255/all)<<24);
    }
    // A grate near the torch can cast a room-sized silhouette. Keep
    // the cutout independent of the lower-resolution colour proxy.
    for (int y=0;y<64;y++) {
        const uint16_t *row=decoded+((2*y+1)*h/128)*w;
        for (int x=0;x<64;x++)
            if (row[(2*x+1)*w/128]) panel.cut[2*y+x/32]|=1u<<(x&31);
    }
    return panel;
}

const PanelSeed *texcache_panel(uint16_t page, uint16_t clut, uint32_t rect, SDL_GPUTexture *tex) {
    page &= 0x19fu;
    clut = ((page >> 7) & 3) < 2 ? clut & 0x7fffu : 0;
    for (Entry *e = *bucket(page, clut, rect); e; e = e->next)
        if (e->texture == tex && e->key.uv_rect == rect)
            return &e->panel;
    return NULL;
}

SDL_GPUTexture *texcache_get(const uint16_t *vram, uint16_t page, uint16_t clut,
                              uint32_t rect, bool prominent, unsigned *passes) {
    SDL_GPUTexture *t = texcache_surface(vram, page, clut, rect, prominent, passes, NULL, NULL);
    if (passes) *passes &= TEX_BOTH;
    return t;
}

SDL_GPUTexture *texcache_surface(const uint16_t *vram, uint16_t page, uint16_t clut,
                                uint32_t rect, bool prominent, unsigned *passes,
                                CacheUpload upload_map, SDL_GPUTexture **map) {
    return texcache_lookup(vram,page,clut,rect,prominent,passes,upload_map,map,NULL);
}

SDL_GPUTexture *texcache_lookup(const uint16_t *vram, uint16_t page, uint16_t clut,
                                uint32_t rect, bool prominent, unsigned *passes,
                                CacheUpload upload_map, SDL_GPUTexture **map,
                                const PanelSeed **panel_out) {
    if (panel_out) *panel_out = NULL;
    if (map) *map = NULL;
    if (passes) *passes = TEX_BOTH;
    if (!cache.upload) return NULL;
    int u = rect & 255, v = (rect >> 8) & 255;
    int w = (int)((rect >> 16) & 255) - u + 1, h = (int)(rect >> 24) - v + 1;
    int fmt = (page >> 7) & 3, shift = fmt < 2 ? 2-fmt : 0;
    int base = (page & 15)*64, x = base + (u >> shift), y = ((page & 16) << 4) + v;
    int words = base + ((u+w-1) >> shift) + 1 - x;
    int cx = (clut & 63)*16, cy = (clut >> 6) & 511, colors = fmt == 0 ? 16 : fmt == 1 ? 256 : 0;
    if (w <= 0 || h <= 0 || x+words > WIDTH || cx+colors > WIDTH) goto miss;
    /* Blending belongs to the draw. A direct-colour page has no CLUT. */
    page &= 0x19fu;
    clut = colors ? clut & 0x7fffu : 0;
    unsigned area = (unsigned)(w*h*cache.scale*cache.scale);
    bool want_map = map && upload_map && w >= 4 && h >= 4;
    unsigned map_bytes = want_map ? (unsigned)(w*h)*6u : 0;
    Entry *match = NULL;
    Entry **head = bucket(page, clut, rect);
    for (Entry *e = *head; e; e = e->next) {
        if (e->key.tpage == page && e->key.clut == clut && e->key.uv_rect == rect) {
            match = e;
            break;
        }
    }
    /* Many adjacent triangles share a tile. Once validated, neither the
     * colour nor its palette can change until the next VRAM write.
     * Keep checking the optional map budget even on this fast path. */
    const uint64_t revision = cache.clock;
    uint64_t stamp;
    if (match && match->checked == revision) {
        stamp = match->version;
    } else {
        stamp = version(x,y,words,h);
        uint64_t pal = colors ? version(cx,cy,colors,1) : 0;
        if (pal > stamp) stamp = pal;
    }
    if (match && match->version == stamp &&
        (!want_map || match->tried_map || cache.stats.bytes + map_bytes > cache.budget ||
         saturated((unsigned)(w*h), prominent))) goto reuse;
    if (!match && saturated(area, prominent)) goto defer;
    if (!readable(x,y,words,h) || (colors && !readable(cx,cy,colors,1))) goto miss;
    /* One synchronous upload at a time. The UV rectangle has 8-bit
     * endpoints, so a 256-square input fits even at the 4x limit.
     * Reuse the first buffer for the last pass. In particular a room
     * change need not allocate three fresh arrays per texture. */
    static uint16_t decoded[1024 * 1024], doubled[512 * 512];
    uint16_t *pixels = decoded;
    /* MMPX only copies existing texels. The shader takes its discard
     * and STP bits from level zero, even when colour uses filtered mips. */
    unsigned kinds = TEX_COVERED;
    uint64_t hash = UINT64_C(14695981039346656037);
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
        int col = u+i;
        uint16_t p = vram[(y+j)*WIDTH + base + (col >> shift)];
        if (colors) {
            unsigned index = fmt == 0 ? (p >> ((col&3)*4)) & 15 : (p >> ((col&1)*8)) & 255;
            p = vram[cy*WIDTH + cx + (int)index];
        }
        if (p) kinds |= p & 0x8000 ? TEX_BLEND : TEX_SOLID;
        else kinds &= ~TEX_COVERED;
        pixels[j*w+i] = p;
        hash = (hash ^ p) * UINT64_C(1099511628211);
    }
    if (match && match->key.content_hash == hash) {
        match->version = stamp;
        /* Turning lighting on mid-room must never evict a valid colour
         * or stall a frame rebuilding the entire cache at once. */
        if (want_map && !match->tried_map && !saturated((unsigned)(w*h), prominent) &&
            cache.stats.bytes + map_bytes <= cache.budget) {
            match->tried_map = true;
            match->map = upload_map(decoded, w, h);
            cache.uploads++;
            cache.pixels += (unsigned)(w*h);
            if (match->map) {
                match->bytes += map_bytes;
                cache.stats.bytes += map_bytes;
                if (cache.stats.bytes > cache.stats.peak) cache.stats.peak = cache.stats.bytes;
            }
        }
        goto reuse;
    }
    if (saturated(area, prominent)) goto defer;
    if (match) discard(match);
    unsigned bytes = area * 6; /* level zero plus mip chain */
    if (!make_room(bytes)) goto defer;
    cache.uploads++;
    cache.pixels += area;
    SDL_GPUTexture *detail = NULL;
    if (want_map && cache.stats.bytes + bytes + map_bytes <= cache.budget) {
        detail = upload_map(decoded, w, h);
        if (detail) bytes += map_bytes;
    }
    PanelSeed panel = texcache_proxy(decoded,w,h,u,v);
    for (int scale = 1; scale < cache.scale; scale *= 2) {
        uint16_t *up = scale == 1 ? doubled : decoded;
        magnify(pixels,up,w,h);
        pixels = up;
        w *= 2;
        h *= 2;
    }
    SDL_GPUTexture *texture = cache.upload(pixels,w,h);
    if (!texture) {
        if (detail) cache.release(detail);
        goto miss;
    }
    match = cache.available;
    cache.available = match->next;
    *match = (Entry){.key = {page,clut,rect,hash}, .panel = panel, .texture = texture, .map = detail,
                     .tried_map = want_map, .version = stamp, .checked = revision,
                     .bytes = bytes, .passes = kinds, .next = *head};
    touch(match);
    *head = match;
    cache.stats.bytes += bytes;
    if (cache.stats.bytes > cache.stats.peak) cache.stats.peak = cache.stats.bytes;
    cache.stats.uploads++;
    if (cache.scale > 1) cache.stats.magnified++;
    if (passes) *passes = kinds;
    if (panel_out) *panel_out = &match->panel;
    if (map) *map = detail;
    return texture;
reuse:
    match->checked = revision;
    if (panel_out) *panel_out = &match->panel;
    if (map && want_map) *map = match->map;
    if (passes) *passes = match->passes;
    touch(match);
    cache.stats.hits++;
    return match->texture;
defer:
    cache.stats.deferred++;
miss:
    cache.stats.fallback++;
    return NULL;
}

/* Use only unused slots and remaining frame budget. A prefetched entry
 * stays colder than every visible region until the first real lookup.
 * The regular VRAM and palette generation checks still apply to that hit. */
bool texcache_variant_space(void) {
    return cache.stats.bytes < cache.budget - 9 * 1024 * 1024;
}

void texcache_restoring(bool enabled) {
    cache.restoring=enabled;
    cache.uploads=cache.pixels=0;
}

bool texcache_spare(void) {
    if (!cache.upload || !cache.available || cache.stats.bytes>=cache.budget-PREFETCH_RESERVE) return false;
    if (cache.restoring) return cache.uploads<920 && cache.pixels<3584*1024;
    return cache.paced && cache.uploads<8 && cache.pixels<36*1024;
}

void texcache_prefetch(const uint16_t *vram, TextureKey key, CacheUpload upload_map) {
    unsigned w=((key.uv_rect>>16)&255)+1-(key.uv_rect&255);
    unsigned h=(key.uv_rect>>24)+1-((key.uv_rect>>8)&255);
    if (!texcache_spare() || !key.uv_rect || !w || !h || w>128 || h>128 ||
        w*h*cache.scale*cache.scale>65536 || (key.tpage&0x180)==0x180) return;
    uint16_t page=key.tpage&0x19f, clut=(page&0x100) ? 0 : key.clut&0x7fff;
    for (Entry *e=*bucket(page,clut,key.uv_rect); e; e=e->next)
        if (e->key.tpage==page && e->key.clut==clut && e->key.uv_rect==key.uv_rect)
            return;
    SDL_GPUTexture *map;
    if (!texcache_surface(vram,page,clut,key.uv_rect,false,NULL,upload_map,&map)) return;
    Entry *cold=cache.newest;
    cold->used=0;
    if (cold!=cache.oldest) {
        unlink_entry(cold);
        cold->newer=cache.oldest;
        cold->older=NULL;
        cache.oldest->older=cold;
        cache.oldest=cold;
    }
}
