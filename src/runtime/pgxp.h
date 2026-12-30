/*
 * PGXP-style precision geometry.
 *
 * The GTE rounds projected vertices to integer pixels and the GPU maps
 * textures affinely: together they cause the characteristic PS1 wobble and
 * texture warping. Here every RTPS/RTPT result also gets a high-precision
 * screen position and depth. That shadow value follows the vertex as the
 * game moves it through CPU registers and RAM (hooks emitted by the
 * recompiler), and when a polygon packet reaches the GPU the renderer looks
 * the vertex up by its RAM address. A shadow entry is only trusted while it
 * still describes the value actually stored there (raw-value check), so
 * stale entries never leak into rendering.
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct PgxpVtx {
    /* homogeneous screen position: the vertex projects to (x / w, y / w),
     * the space of SXY. w is the view depth; it is <= 0 at or behind the
     * camera, where the GTE's own result is clamped garbage. w = 0 marks
     * an unknown entry. */
    float x, y, w;
    uint32_t raw;  /* the packed SXY value this entry describes */
    bool weapon, saturated;
    float view_pos[4]; /* camera XYZ and validity, zero for synthesized corners */
    uint32_t grid_uv;   /* shared atlas bounds of a subdivided GT4, zero otherwise */
    float u, v;         /* perspective-correct coordinates at a screen subdivision */
    uint16_t grid_raw;  /* corresponding guest packet UV */
    int8_t ripple_x, ripple_y; /* displacement in quarter pixels, incl. GT4 subdivisions */
} PgxpVtx;

/* nearest depth at which a projection is used as a screen position; the
 * renderer clips polygons with vertices nearer than this */
#define PGXP_NEAR 1.0f

extern bool g_pgxp;

/* Forget all shadow values. Needed when tracking is switched back on while
 * the game runs: entries left from before could still match the raw value
 * in RAM but describe an older vertex. */
void pgxp_reset(void);
/* Tag a completed row-major 2x2 or 4x4 grid of GT4 packets. */
void pgxp_gt4_grid(uint32_t packet, unsigned cells, const PgxpVtx corners[4]);

/* GTE side */
void pgxp_gte_push(float x, float y, float w, uint32_t raw, bool saturated);
void pgxp_gte_set(int reg, const PgxpVtx *v);
/* NCLIP of SXY0..SXY2 with the integer result `n`, corrected (see pgxp.c) */
int64_t pgxp_nclip(int64_t n, const uint32_t sxy[3]);

/* lookup for the GPU: the tracked projection of a packet word read from
 * `addr` (anywhere relative to the camera) */
bool pgxp_lookup(uint32_t addr, uint32_t word, PgxpVtx *out);
bool pgxp_lookup_packet(uint32_t addr, uint32_t word, int uv, PgxpVtx *out);

/* screen position of a tracked projection, if it is in front of the camera
 * and not absurdly far off-screen */
static inline bool pgxp_screen(const PgxpVtx *v, float *x, float *y) {
    if (!(v->w >= PGXP_NEAR))
        return false;
    float sx = v->x / v->w, sy = v->y / v->w;
    if (!(sx > -8192.0f && sx < 8192.0f && sy > -8192.0f && sy < 8192.0f))
        return false;
    *x = sx;
    *y = sy;
    return true;
}

/* hooks used by the recompiled code (see recomp.h) */
void pgxp_mfc2(int rt, int rd);
void pgxp_mtc2(int rd, int rt);
void pgxp_swc2(uint32_t addr, int rd);
void pgxp_lwc2(int rd, uint32_t addr);
void pgxp_lw(int rt, uint32_t addr);
void pgxp_sw(uint32_t addr, int rt);
void pgxp_mov(int rd, int rs);

/* Diagnostic counters are guest refresh based. NCLIP writes a signed area,
 * the caller chooses whether to discard the face. */
extern bool g_trace_pgxp;
typedef struct {
    unsigned precise[4], span, nclip, nonpositive, corrected, clipped, recovered;
    unsigned tracked[4], behind, distant, tolerance, near_world, world, grid, depth;
    unsigned semi, semi_surface, semi_tex;
    unsigned weapon_vertices, weapon_children, weapon_input, weapon_view;
} PgxpStats;
extern PgxpStats g_pgxp_stats;
void pgxp_trace_frame(void);
void pgxp_trace_write(uint32_t addr, uint32_t pc, uint32_t instruction);
void pgxp_trace_miss(uint32_t addr);
void pgxp_trace_op(uint32_t pc, uint32_t op, int rs, int rt, uint32_t a, uint32_t b);

/* Each byte carries a projection generation and source byte index. This
 * preserves independently packed axes even through unaligned word pairs. */
typedef struct { uint32_t byte[4]; } PgxpWord;
/* The HLE kernel restores the GPRs on interrupt return. Mirror that
 * operation without rolling back writes to RAM, scratchpad or COP2. */
void pgxp_save_gpr(PgxpWord out[32]);
void pgxp_restore_gpr(const PgxpWord in[32]);
void pgxp_project(PgxpVtx v);
extern bool g_pgxp_cpu, g_pgxp_cull, g_pgxp_cache, g_pgxp_depth, g_pgxp_world;
extern float g_pgxp_tolerance;
PgxpWord pgxp_load_word(uint32_t instruction, uint32_t addr, const PgxpWord *forward);
void pgxp_commit(unsigned reg, PgxpWord word);
void pgxp_store_word(uint32_t instruction, uint32_t addr);
void pgxp_alu(uint32_t instruction, uint32_t left, uint32_t right, uint32_t result);
bool pgxp_cached(uint32_t raw, PgxpVtx *out);
