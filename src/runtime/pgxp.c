#include "pgxp_inline.h"
#include <math.h>
#include <stdlib.h>

#include "psx.h"

CameraState g_camera = {.aspect = 4.0f / 3.0f};
bool g_pgxp, g_pgxp_cpu, g_pgxp_cull, g_pgxp_cache, g_pgxp_depth, g_pgxp_world;
float g_pgxp_tolerance = 2.0f;

static PgxpVtx g_gte[3];
PgxpWord g_pgxp_gpr[32], g_pgxp_ram[0x200000 / 4], g_pgxp_spad[0x400 / 4];

/* Projected coordinates remain homogeneous. A nonzero generation validates
 * X/Y and its Z divisor, while separate byte tags validate each axis.
 * A ring slot is never accepted after it has been reused. */
#define PROJECTIONS 65536u
typedef struct { PgxpVtx v; uint32_t id; } Projection;
static Projection pool[PROJECTIONS];
static uint32_t serial;
typedef struct { uint64_t frame; uint32_t key, id; } CacheSlot;
static CacheSlot cache[8192];

void pgxp_save_gpr(PgxpWord out[32]) { memcpy(out, g_pgxp_gpr, sizeof g_pgxp_gpr); }
void pgxp_restore_gpr(const PgxpWord in[32]) { memcpy(g_pgxp_gpr, in, sizeof g_pgxp_gpr); }

void pgxp_reset(void) {
    memset(g_gte, 0, sizeof g_gte);
    memset(g_pgxp_gpr, 0, sizeof g_pgxp_gpr);
    memset(g_pgxp_ram, 0, sizeof g_pgxp_ram);
    memset(g_pgxp_spad, 0, sizeof g_pgxp_spad);
    memset(cache, 0, sizeof cache);
    memset(pool, 0, sizeof pool);
    serial = 0;
    g_camera.drawing_weapon = g_camera.view_valid = g_camera.weapon_valid = false;
    g_camera.await_world = g_camera.flyby = false;
    memset(g_camera.step, 0, sizeof g_camera.step);
}

static PgxpWord tag(PgxpVtx v) {
    if (!v.w)
        return (PgxpWord){0};
    serial += 4;
    if (!serial) {
        pgxp_reset();
        serial = 4;
    }
    pool[(serial >> 2) % PROJECTIONS] = (Projection){v, serial};
    return (PgxpWord){{serial, serial+1, serial+2, serial+3}};
}

static const PgxpVtx *projection(uint32_t id) {
    id &= ~3u;
    Projection *p = &pool[(id >> 2) % PROJECTIONS];
    return id && p->id == id ? &p->v : NULL;
}

static CacheSlot *cache_slot(uint32_t raw) {
    return &cache[((raw ^ (raw >> 16)) * 2654435761u) >> 19];
}

static bool in_tol(const PgxpVtx *v, int uv) {
    /* A camera-local weapon can legitimately be several pixels from
     * the rounded SXY. Its address and packed bytes were verified above. */
    if (v->weapon && v->view_pos[3]) return true;
    if (!g_pgxp_cpu || g_pgxp_tolerance <= 0 || v->w < PGXP_NEAR || v->saturated)
        return true;
    int x = (int16_t)v->raw, y = (int16_t)(v->raw >> 16);
    /* Saturated SXY and near-plane projections need homogeneous clipping. */
    if (x <= -1024 || x >= 1023 || y <= -1024 || y >= 1023)
        return true;
    float sx = v->x / v->w, sy = v->y / v->w;
    /* Only apply the tolerance inside the visible game projection.
     * Off-screen endpoints can have much larger fixed-point error. */
    if (sx < 0 || sx >= 384 || sy < 0 || sy >= 240)
        return true;
    /* SXY discards the fractional bits. Measure distance to the
     * quantization interval, with the same slack on both sides. */
    float limit = g_pgxp_tolerance + 0.5f;
    // Chained integer midpoints of a subdivided GT4 can lose another
    // pixel per axis. Only allow this for a matched world packet with
    // the original SXY, atlas and UV, never for coordinate cache hits.
    if (v->grid_uv && v->view_pos[3] && uv == v->grid_raw)
        limit += 1.f;
    bool ok = fabsf(sx - ((float)x + 0.5f)) <= limit &&
              fabsf(sy - ((float)y + 0.5f)) <= limit;
    if (!ok && g_trace_pgxp) g_pgxp_stats.tolerance++;
    if (!ok && g_trace_pgxp)
        LOGI("tol", "%d %d %.3f %.3f %.3f", x, y, (double)sx, (double)sy, (double)v->w);
    return ok;
}

bool pgxp_cached(uint32_t raw, PgxpVtx *out) {
    if (!g_pgxp_cache || !g_pgxp_cpu)
        return false;
    CacheSlot *slot = cache_slot(raw);
    if (slot->frame != g_gpu_frame_counter || slot->key != raw)
        return false;
    const PgxpVtx *p = projection(slot->id);
    if (!p || p->raw != raw || !in_tol(p, -1))
        return false;
    *out = *p;
    if (g_trace_pgxp)
        g_pgxp_stats.recovered++;
    return true;
}

void pgxp_gte_push(float x, float y, float w, uint32_t raw, bool saturated) {
    pgxp_project((PgxpVtx){x, y, w, raw, g_camera.drawing_weapon, saturated, {0}, 0, 0, 0, 0, 0, 0});
}

void pgxp_project(PgxpVtx v) {
    uint32_t raw = v.raw;
    float w = v.w;
    g_gte[0] = g_gte[1];
    g_gte[1] = g_gte[2];
    g_gte[2] = v;
    if (g_pgxp_cpu && g_pgxp_cache && w >= PGXP_NEAR) {
        CacheSlot *slot = cache_slot(raw);
        if (slot->frame == g_gpu_frame_counter && slot->key == raw && slot->frame) {
            const PgxpVtx *prev = projection(slot->id);
            if (!prev || prev->w != w || prev->x != v.x || prev->y != v.y)
                slot->id = 0; /* ambiguous integer projection */
        } else {
            *slot = (CacheSlot){g_gpu_frame_counter, raw, tag(g_gte[2]).byte[0]};
        }
    }
}

void pgxp_gte_set(int reg, const PgxpVtx *v) {
    if (reg == 15) { /* SXYP pushes the FIFO */
        g_gte[0] = g_gte[1];
        g_gte[1] = g_gte[2];
        g_gte[2] = *v;
    } else if (reg >= 12 && reg <= 14) {
        g_gte[reg - 12] = *v;
    }
}

/* NCLIP (the winding of SXY0..SXY2, used for back-face culling) goes
 * wrong when a vertex is at or behind the camera or far off-screen: the
 * GTE clamps those to the edge of its range, the integer coordinates no
 * longer describe the polygon, and the sign can cull a visible
 * near-camera polygon or keep a back face. The homogeneous positions give
 * the true winding: det[x y w] = w0·w1·w2 × the screen-space value, and
 * its sign stays the orientation of the triangle as seen from the eye
 * when some w <= 0. Basic corrects clamped values. Full culling also handles
 * thin triangles, preserving the original integer magnitude. */
int64_t pgxp_nclip(int64_t n, const uint32_t sxy[3]) {
    const PgxpVtx *v = g_gte;
    bool clamped = false;
    for (int i = 0; i < 3; i++) {
        float sx, sy;
        if (v[i].raw != sxy[i] || v[i].w == 0.0f)
            return n;
        if (!pgxp_screen(&v[i], &sx, &sy) || sx < -1024.0f || sx > 1023.0f ||
            sy < -1024.0f || sy > 1023.0f)
            clamped = true;
    }
    if (!clamped && !g_pgxp_cull)
        return n;
    double det = (double)v[0].x * ((double)v[1].y * v[2].w - (double)v[1].w * v[2].y) -
                 (double)v[0].y * ((double)v[1].x * v[2].w - (double)v[1].w * v[2].x) +
                 (double)v[0].w * ((double)v[1].x * v[2].y - (double)v[1].y * v[2].x);
    if (det == 0.0)
        return g_pgxp_cull ? 0 : n;
    int64_t m = n < 0 ? -n : n;
    if (m == 0)
        m = 1;
    return det > 0.0 ? m : -m;
}

/* An axis survives only when both of its bytes belong to the same
 * halfword and still match the value consumed by the guest. */
static const PgxpVtx *axis(PgxpWord word, int i, uint32_t value, float *h) {
    uint32_t a = word.byte[i];
    if (!a || (a & 1u) || word.byte[i+1] != a + 1)
        return NULL;
    const PgxpVtx *p = projection(a);
    if (!p || (uint16_t)(p->raw >> ((a & 2) * 8)) != (uint16_t)(value >> (i*8)))
        return NULL;
    *h = (a & 2) ? p->y : p->x;
    return p;
}

static bool unpack(PgxpWord word, uint32_t raw, PgxpVtx *out) {
    float x, y;
    const PgxpVtx *a = axis(word, 0, raw, &x);
    const PgxpVtx *b = axis(word, 2, raw, &y);
    if (!a || !b)
        return false;
    if (a == b) {
        *out = *a;
        out->x = x;
        out->y = y;
        out->raw = raw;
        if ((word.byte[0] & 2) || !(word.byte[2] & 2))
            out->view_pos[3] = 0;
    } else {
        /* Sprites often take the horizontal and vertical coordinates
         * from two projected corners. Preserve each projection separately. */
        if (!g_pgxp_cpu || a->w < PGXP_NEAR || b->w < PGXP_NEAR)
            return false;
        float z = 0.5f * (a->w + b->w);
        *out = (PgxpVtx){x / a->w * z, y / b->w * z, z, raw, a->weapon || b->weapon, a->saturated || b->saturated, {0}, 0, 0, 0, 0, 0, 0};
    }
    return true;
}

bool pgxp_lookup(uint32_t addr, uint32_t word, PgxpVtx *out) {
    return pgxp_lookup_packet(addr, word, -1, out);
}

bool pgxp_lookup_packet(uint32_t addr, uint32_t word, int uv, PgxpVtx *out) {
    PgxpWord *s = addr ? pgxp_mem_slot(addr) : NULL;
    return s && unpack(*s, word, out) && in_tol(out, uv);
}

/* The original subdivision uses a 5x5 scratchpad grid at 1F800200h.
 * An edge midpoint in screen space has the mean reciprocal depth.
 * Compute each shared projection just once. Reattach only to packets
 * whose corner still matches the guest's own packed SXY. */
void pgxp_gt4_grid(uint32_t packet, unsigned cells, const PgxpVtx corners[4]) {
    if (!g_pgxp_cpu || !g_pgxp || (cells != 2 && cells != 4))
        return;
    uint32_t l = 255, t = 255, r = 0, btm = 0;
    unsigned us[4], vs[4];
    for (unsigned k = 0; k < 4; k++) {
        uint32_t offset = (k & 1)*64 + (k >> 1)*320;
        if (!(corners[k].w >= PGXP_NEAR) ||
            corners[k].raw != mem_r32(0x1f800200u + offset))
            return;
        /* The guest expands U and V to consecutive halfwords. All
         * sub-quads must sample a single contiguous source region. */
        uint32_t uv = mem_r32(0x1f800204u + offset);
        unsigned u = uv & 255, v = (uv >> 16) & 255;
        us[k] = u;
        vs[k] = v;
        if (u < l) l = u;
        if (u > r) r = u;
        if (v < t) t = v;
        if (v > btm) btm = v;
    }
    PgxpWord grid[5][5];
    uint32_t raw[5][5];
    for (unsigned j = 0; j <= cells; j++) {
        for (unsigned i = 0; i <= cells; i++) {
            uint32_t addr = 0x1f800200u + (j*5+i)*(64/cells);
            raw[j][i] = mem_r32(addr);
            float a = (float)i / (float)cells, b = (float)j / (float)cells;
            float weights[4] = {(1-a)*(1-b), a*(1-b), (1-a)*b, a*b};
            float x = 0, y = 0, inv = 0, u = 0, vtex = 0;
            float vp0 = 0, vp1 = 0, vp2 = 0, rx=0, ry=0;
            bool vp_ok = true;
            PgxpVtx v = {0};
            for (unsigned k = 0; k < 4; k++) {
                if (!weights[k])
                    continue;
                float r = weights[k] / corners[k].w;
                x += r * corners[k].x;
                y += r * corners[k].y;
                rx += weights[k]*corners[k].ripple_x;
                ry += weights[k]*corners[k].ripple_y;
                /* The game halves UV in screen space. At a shared
                 * vertex the shader needs the parent surface UV divided
                 * by the same reciprocal depth as the position. */
                u += r * us[k];
                vtex += r * vs[k];
                inv += r;
                if (corners[k].view_pos[3] > 0.5f) {
                    vp0 += r * corners[k].view_pos[0];
                    vp1 += r * corners[k].view_pos[1];
                    vp2 += r * corners[k].view_pos[2];
                } else {
                    vp_ok = false;
                }
                v.weapon |= corners[k].weapon;
                v.saturated |= corners[k].saturated;
            }
            if (rx || ry) {
                v.ripple_x=(int8_t)roundf(rx);
                v.ripple_y=(int8_t)roundf(ry);
            }
            v.w = 1.0f / inv;
            v.x = x * v.w;
            v.y = y * v.w;
            if (vp_ok) {
                v.view_pos[0] = vp0 * v.w;
                v.view_pos[1] = vp1 * v.w;
                v.view_pos[2] = vp2 * v.w;
                v.view_pos[3] = 1.0f;
            }
            v.raw = raw[j][i];
            if ((i == 0 || i == cells) && (j == 0 || j == cells))
                v = corners[(i == cells) + 2*(j == cells)];
            v.grid_uv = l | t << 8 | r << 16 | btm << 24;
            v.u = u / inv;
            v.v = vtex / inv;
            uint32_t packed = mem_r32(addr + 4);
            v.grid_raw = (packed & 255) | ((packed >> 8) & 0xff00);
            grid[j][i] = tag(v);
        }
    }
    for (unsigned j = 0; j < cells; j++) {
        for (unsigned i = 0; i < cells; i++, packet += 52) {
            for (unsigned k = 0; k < 4; k++) {
                unsigned row = j + (k >> 1), col = i + (k & 1);
                uint32_t addr = packet + 8 + k*12;
                PgxpWord *slot = pgxp_mem_slot(addr);
                if (slot && mem_r32(addr) == raw[row][col])
                    *slot = grid[row][col];
            }
        }
    }
}

void pgxp_commit(unsigned reg, PgxpWord word) {
    if (reg)
        g_pgxp_gpr[reg] = word;
}

static PgxpVtx gte_value(unsigned reg) {
    if (reg < 12 || reg > 15)
        return (PgxpVtx){0};
    return g_gte[reg == 15 ? 2 : reg - 12];
}

PgxpWord pgxp_load_word(uint32_t insn, uint32_t addr, const PgxpWord *forward) {
    unsigned op = insn >> 26, rt = (insn >> 16) & 31;
    /* LB/LBU cannot carry a projected half coordinate. These are
     * frequent in the recompiled packet loops, including for RAM. */
    if (op == 0x20 || op == 0x24)
        return (PgxpWord){0};
    if (op == 0x12 && ((insn >> 21) & 31) == 0)
        return tag(gte_value((insn >> 11) & 31));
    PgxpWord zero = {0}, *s = pgxp_mem_slot(addr);
    if (op == 0x23)
        return s ? *s : zero;
    if (!g_pgxp_cpu)
        return zero;
    unsigned k = addr & 3;
    if (op == 0x21 || op == 0x25) {
        if (s && !(k & 1))
            memcpy(zero.byte, s->byte + k, 2 * sizeof(uint32_t));
        return zero;
    }
    if (op != 0x22 && op != 0x26)
        return zero;
    PgxpWord result = forward ? *forward : g_pgxp_gpr[rt];
    if (!s)
        s = &zero;
    if (op == 0x22)
        memcpy(result.byte + 3 - k, s->byte, (k + 1) * sizeof(uint32_t));
    else
        memcpy(result.byte, s->byte + k, (4 - k) * sizeof(uint32_t));
    return result;
}

void pgxp_store_word(uint32_t insn, uint32_t addr) {
    PgxpWord *s = pgxp_mem_slot(addr);
    if (!s)
        return;
    unsigned op = insn >> 26, rt = (insn >> 16) & 31, k = addr & 3;
    PgxpWord v = g_pgxp_gpr[rt];
    if (op == 0x2B) {
        *s = v;
    } else if (op == 0x3A) {
        *s = tag(gte_value(rt));
    } else if (!g_pgxp_cpu) {
        *s = (PgxpWord){0};
    } else if (op == 0x2A) {
        memcpy(s->byte, v.byte + 3 - k, (k + 1) * sizeof(uint32_t));
    } else if (op == 0x2E) {
        memcpy(s->byte + k, v.byte, (4 - k) * sizeof(uint32_t));
    } else if (op == 0x29 && !(k & 1)) {
        memcpy(s->byte + k, v.byte, 2 * sizeof(uint32_t));
    } else {
        s->byte[k] = v.byte[0];
    }
}

// The game's underwater displacement is an ADDU of packed SXY and
// the current scanline offset. Preserve the original 3D sample, including
// depth and the weapon tag, while moving only the raster projection.
// Never transfer positions across arbitrary mixed-axis arithmetic.
static bool ripple_projection(PgxpWord xy,uint32_t raw,uint32_t add,PgxpWord *out) {
    if (!xy.byte[0] || (xy.byte[0]&3) || xy.byte[1]!=xy.byte[0]+1 ||
        xy.byte[2]!=xy.byte[0]+2 || xy.byte[3]!=xy.byte[0]+3) return false;
    const PgxpVtx *p=projection(xy.byte[0]);
    if (!p || !p->view_pos[3] || p->raw!=raw) return false;
    uint32_t table=mem_r32(rg(0x800a8758u))&0x1fffffffu;
    if (table<0x10000 || table>0x200000-2048 ||
        mem_r32(table+(((raw>>16)&511u)<<2))!=add) return false;
    PgxpVtx v=*p;
    v.raw=raw+add;
    int dx=(int16_t)v.raw-(int16_t)raw;
    int dy=(int16_t)(v.raw>>16)-(int16_t)(raw>>16);
    if (abs(dx)>16 || abs(dy)>16) return false;
    v.ripple_x=dx*4;
    v.ripple_y=dy*4;
    v.x+=dx*v.w;
    v.y+=dy*v.w;
    *out=tag(v);
    return true;
}

static void pgxp_tagged_alu(uint32_t w, uint32_t a, uint32_t b, uint32_t result) {
    unsigned op = w >> 26, fn = w & 63, rs = (w >> 21) & 31, rt = (w >> 16) & 31;
    unsigned dest = op ? rt : (w >> 11) & 31;
    if (!dest)
        return;
    PgxpWord x = g_pgxp_gpr[rs], y = g_pgxp_gpr[rt], out = {0};
    if ((!op && (fn == 0x21 || fn == 0x25) && (!rs || !rt)) ||
        ((op == 8 || op == 9 || op == 13) && !(w & 65535))) {
        out = op || rs ? x : y;
    } else if (g_pgxp_cpu) {
        if (op) {
            y = (PgxpWord){0};
            b = op == 8 || op == 9 ? (uint32_t)(int32_t)(int16_t)w : (w & 65535);
        }
        if (!op && (fn == 0 || fn == 2 || fn == 3 || fn == 4 || fn == 6 || fn == 7)) {
            unsigned shift = fn & 4 ? a & 31 : (w >> 6) & 31;
            /* An isolated coordinate can be rescaled by a non-byte shift.
             * Keep the residual after truncation. Never mix packed axes
             * when one contributes bits to the other. */
            if ((shift & 15) && ((shift & 7) || !y.byte[0] || !y.byte[2]) && (y.byte[0] || y.byte[2])) {
                bool right = (fn & 2) != 0;
                unsigned n = shift & 15;
                unsigned lane = right && shift >= 16 ? 2 : 0;
                if (shift < 16 && !y.byte[0]) lane = 2;
                unsigned to = shift >= 16 ? 2-lane : lane;
                float h = 0;
                const PgxpVtx *p = axis(y, (int)lane, b, &h);
                uint32_t mask = (1u << n) - 1;
                uint32_t integer = b >> (8*lane);
                bool mixed = shift < 16 && ((right && !lane && ((b >> 16) & mask)) ||
                             (!right && lane && ((b >> (16-n)) & mask)));
                if (p && p->w >= PGXP_NEAR && !mixed) {
                    float d = h / p->w - (float)(int16_t)integer;
                    float factor = (float)(1u << n);
                    d = right ? (d + (float)(integer & mask)) / factor : d * factor;
                    float coord = ((float)(int16_t)(result >> (8*to)) + d) * p->w;
                    PgxpWord scaled = tag((PgxpVtx){coord, coord, p->w, result, p->weapon, false, {0}, 0, 0, 0, 0, 0, 0});
                    out.byte[to] = scaled.byte[to];
                    out.byte[to+1] = scaled.byte[to+1];
                }
            } else if (!(shift & 7)) {
                unsigned n = shift / 8;
                if (fn & 2)
                    memcpy(out.byte, y.byte + n, (4-n) * sizeof(uint32_t));
                else
                    memcpy(out.byte + n, y.byte, (4-n) * sizeof(uint32_t));
            }
        } else if (op == 12 || op == 13 || (!op && (fn == 36 || fn == 37))) {
            for (int i = 0; i < 4; i++) {
                unsigned shift = i * 8;
                unsigned mask = op == 12 || (!op && fn == 36) ? 255u : 0u;
                if (x.byte[i] && ((b >> shift) & 255) == mask)
                    out.byte[i] = x.byte[i];
                else if (y.byte[i] && ((a >> shift) & 255) == mask)
                    out.byte[i] = y.byte[i];
            }
        } else if (op == 8 || op == 9 || (!op && fn >= 32 && fn <= 35)) {
            bool sub = !op && (fn & 2);
            if (!op && !sub && (ripple_projection(x,a,b,&out) || ripple_projection(y,b,a,&out))) {
                g_pgxp_gpr[dest]=out;
                return;
            }
            for (int i = 0; i <= 2; i += 2) {
                float hx = 0, hy = 0;
                const PgxpVtx *p = axis(x, i, a, &hx);
                const PgxpVtx *q = axis(y, i, b, &hy);
                if (!p && !q)
                    continue;
                if ((p && p->w < PGXP_NEAR) || (q && q->w < PGXP_NEAR))
                    continue;
                float z = p ? p->w : q->w;
                float da = p ? hx/p->w - (float)(int16_t)(a >> (8*i)) : 0;
                float db = q ? hy/q->w - (float)(int16_t)(b >> (8*i)) : 0;
                float v = ((float)(int16_t)(result >> (8*i)) + da + (sub ? -db : db)) * z;
                PgxpWord t = tag((PgxpVtx){v, v, z, result, (p && p->weapon) || (q && q->weapon), false, {0}, 0, 0, 0, 0, 0, 0});
                out.byte[i] = t.byte[i];
                out.byte[i+1] = t.byte[i+1];
            }
        }
        /* LUI and unrelated computations intentionally clear old tags. */
    }
    g_pgxp_gpr[dest] = out;
}

/* The interpreter already bypasses the full ALU for untagged inputs.
 * Recompiled code calls this entry point directly. Immediate operations
 * read only rs, even if the destination had tags before the write. */
void pgxp_alu(uint32_t w, uint32_t a, uint32_t b, uint32_t result) {
    unsigned rs = (w >> 21) & 31, rt = (w >> 16) & 31;
    bool immediate = (w >> 26) != 0;
    PgxpWord x = g_pgxp_gpr[rs], y = immediate ? (PgxpWord){0} : g_pgxp_gpr[rt];
    if (!(x.byte[0] | x.byte[1] | x.byte[2] | x.byte[3] |
          y.byte[0] | y.byte[1] | y.byte[2] | y.byte[3])) {
        unsigned dest = immediate ? rt : (w >> 11) & 31;
        if (dest) g_pgxp_gpr[dest] = (PgxpWord){0};
        return;
    }
    pgxp_tagged_alu(w, a, b, result);
}

void pgxp_mfc2(int rt, int rd) { pgxp_commit((unsigned)rt, tag(gte_value((unsigned)rd))); }
void pgxp_mtc2(int rd, int rt) {
    PgxpVtx v = {0};
    unpack(g_pgxp_gpr[rt], g_cpu->r[rt], &v);
    pgxp_gte_set(rd, &v);
}
void pgxp_swc2(uint32_t addr, int rd) {
    PgxpWord *s = pgxp_mem_slot(addr);
    if (s) *s = tag(gte_value((unsigned)rd));
}
void pgxp_lwc2(int rd, uint32_t addr) {
    PgxpVtx v = {0};
    pgxp_lookup(addr, mem_r32(addr), &v);
    pgxp_gte_set(rd, &v);
}
void pgxp_lw(int rt, uint32_t addr) {
    PgxpWord *s = pgxp_mem_slot(addr);
    pgxp_commit((unsigned)rt, s ? *s : (PgxpWord){0});
}
void pgxp_sw(uint32_t addr, int rt) {
    PgxpWord *s = pgxp_mem_slot(addr);
    if (s) *s = g_pgxp_gpr[rt];
}
void pgxp_mov(int rd, int rs) { pgxp_commit((unsigned)rd, g_pgxp_gpr[rs]); }

bool g_trace_pgxp;
PgxpStats g_pgxp_stats;
typedef struct { uint32_t pc, op; } Writer;
static Writer *packet_writers;
typedef struct { Writer writer; unsigned count; const char *why; } Site;
static Site sites[1024];

static void note_site(const char *why, Writer writer) {
    if (!writer.pc)
        return;
    unsigned h = (writer.pc >> 2) % 1024;
    for (unsigned k = 0; k < 1024; k++) {
        Site *s = &sites[(h + k) % 1024];
        if (!s->count || (s->writer.pc == writer.pc && s->why == why)) {
            s->writer = writer;
            s->why = why;
            s->count++;
            return;
        }
    }
}

void pgxp_trace_write(uint32_t addr, uint32_t pc, uint32_t instruction) {
    if ((addr & 0x1FFFFFFFu) >= 0x800000)
        return;
    if (!packet_writers) {
        packet_writers = calloc(0x80000, sizeof(Writer));
        if (!packet_writers)
            fatal("PGXP diagnostic storage");
    }
    packet_writers[(addr & 0x1FFFFF) >> 2] = (Writer){pc, instruction};
}

void pgxp_trace_miss(uint32_t addr) {
    if (packet_writers && addr && (addr & 0x1FFFFFFFu) < 0x800000)
        note_site("packet", packet_writers[(addr & 0x1FFFFF) >> 2]);
}

void pgxp_trace_op(uint32_t pc, uint32_t op, int rs, int rt, uint32_t a, uint32_t b) {
    float h;
    if ((rs && (axis(g_pgxp_gpr[rs], 0, a, &h) || axis(g_pgxp_gpr[rs], 2, a, &h))) ||
        (rt && (axis(g_pgxp_gpr[rt], 0, b, &h) || axis(g_pgxp_gpr[rt], 2, b, &h))))
        note_site("alu", (Writer){pc, op});
}

void pgxp_trace_frame(void) {
    PgxpStats *s = &g_pgxp_stats;
    unsigned frame = (unsigned)g_gpu_frame_counter;
    LOGI("pgxp", "%u %u %u %u %u %u %u %u %u %u %u", frame, s->precise[3],
         s->precise[2], s->precise[1], s->precise[0], s->span, s->nclip, s->nonpositive,
         s->corrected, s->clipped, s->recovered);
    LOGI("tags", "%u %u %u %u %u %u %u %u", frame, s->tracked[3], s->tracked[2],
         s->tracked[1], s->tracked[0], s->behind, s->distant, s->tolerance);
    if (s->world || s->grid || s->depth)
        LOGI("world", "%u %u %u %u", frame, s->world, s->grid, s->depth);
    if (s->weapon_vertices)
        LOGI("mesh", "%u %u %u %u %u", frame, s->weapon_vertices, s->weapon_children,
             s->weapon_input, s->weapon_view);
    if (s->semi)
        LOGI("trans", "%u %u %u %u", frame, s->semi, s->semi_surface, s->semi_tex);
    if (s->near_world) LOGI("near", "%u %u", frame, s->near_world);
    memset(s, 0, sizeof *s);
    for (unsigned i = 0; i < 1024; i++) {
        Site *p = &sites[i];
        if (p->count) {
            LOGI("site", "%u %s %08X %08X %u", frame, p->why, p->writer.pc,
                 p->writer.op, p->count);
            p->count = 0;
        }
    }
}
