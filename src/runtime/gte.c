/*
 * GTE (COP2) - Geometry Transformation Engine.
 *
 * Fixed-point semantics follow the documented hardware behaviour (nocash
 * psx-spx): 44-bit MAC overflow detection, IR/colour/SZ/SXY saturation with
 * FLAG bits, the UNR reciprocal used by RTPS/RTPT, and the MVMVA far-colour
 * quirk.
 */
#include "psx.h"
#include <math.h>
#include "pgxp.h"
#include "legacy.h"
#include "widescreen.h"

int g_view_distance_pct = 100;

/* The USA first-person pass sends a camera-relative offset through a
 * whole-unit world position and a second Q12 transform. One lost unit
 * becomes up to eight units at the weapon. Keep a render-only copy of
 * the composition. No filtering, pose history or writes to guest state. */
static struct {
    unsigned phase;
    int local[3], base[3], root[3];
    double pose[3][3], basis[3][3], translation[3], rotation[3][3];
    double target[3][3], expected[3][3], lock;
} gun;
static struct {
    bool valid, flyby_world;
    int32_t origin[3];
    uint32_t ctrl[8];
    double residual[3];
} eye;

static double coefficient(const uint32_t *ctrl, int row, int col) {
    int i = row*3 + col;
    return (int16_t)(ctrl[i/2] >> ((i&1)*16)) / 4096.0;
}

void pgxp_weapon_matrix(const CPU *c, uint32_t pc) {
    if (!g_camera.drawing_weapon || !g_pgxp_cpu || g_region != REGION_USA)
        return;
    const uint32_t *ctrl = c->gte.ctrl, *data = c->gte.data;
    const int vec[3] = {(int16_t)data[0], (int16_t)(data[0] >> 16), (int16_t)data[1]};
    if (pc == 0x20e1c) {
        for (int i = 0; i < 3; i++) {
            gun.local[i] = vec[i];
            for (int j = 0; j < 3; j++)
                gun.pose[i][j] = coefficient(ctrl, i, j);
        }
        gun.phase = 1;
    } else if (pc == 0x20f14 && gun.phase == 1) {
        /* Cancel the view and its inverse only when all nine entries
         * are within the Q12 rounding envelope. Preserve lean and bob. */
        const double scale[3] = {-8.0, -6.4, 8.0};
        double residual = 0;
        for (int i = 0; i < 3; i++) {
            gun.base[i] = (int32_t)(ctrl[5+i] + data[25+i]);
            for (int j = 0; j < 3; j++) {
                double a = 0;
                for (int k = 0; k < 3; k++)
                    a += coefficient(ctrl, i, k) * gun.pose[k][j];
                gun.basis[i][j] = a;
                residual = fmax(residual, fabs(a - (i == j ? scale[i] : 0)));
            }
        }
        /* A tilted camera can leave a small, yaw-dependent rotation
         * even at rest. Cancel that residual in the idle viewmodel only,
         * fading out before larger authored rotations. Keep checking
         * the real (unlocked) basis against the guest at both stages. */
        uint32_t movement = mem_r32(0xa49ec) & 0x1fffffffu;
        /* During a crawl the authored sway crosses the idle lock's
         * envelope twice a cycle. The +96 action phase stays zero
         * through the entire crawl. Preserve the composed pose even
         * as it passes through the centre. */
        uint32_t player = mem_r32(0xa49e8) & 0x1fffffffu;
        bool crawling = player >= 0x10000 && player <= 0x1ffe00 &&
                        mem_r8(player + 0x171) == 1;
        bool still = !crawling && movement >= 0x10000 && movement <= 0x1fff9c &&
                     !(mem_r32(movement + 96) & 4095);
        gun.lock = still ? fmin(1.0, fmax(0.0, (0.50 - residual) / 0.25)) : 0;
        for (int i = 0; i < 3; i++) {
            double t = i == 2 ? 256.0 : 0;
            for (int j = 0; j < 3; j++) {
                if (!crawling && residual <= 0.010) gun.basis[i][j] = i == j ? scale[i] : 0;
                t += gun.basis[i][j] * gun.local[j];
            }
            if (fabs(t - gun.base[i]) > 24) {
                gun.phase = 0;
                return;
            }
            double stable = (i == 2 ? 256.0 : 0) + scale[i] * gun.local[i];
            gun.translation[i] = t + gun.lock * (stable - t);
        }
        gun.phase = 2;
    } else if (pc == 0x205d4) {
        if (gun.phase != 2) {
            gun.phase = 0;
            return;
        }
        /* The game adds the vertical walking offset between transforms.
         * The next matrix includes the per-model scale from the guest. */
        for (int i = 0; i < 3; i++) {
            double t = gun.translation[i] + ((int32_t)ctrl[5+i] - (double)gun.base[i]);
            for (int j = 0; j < 3; j++) {
                double a = 0;
                for (int k = 0; k < 3; k++)
                    a += gun.basis[i][k] * (int16_t)mem_r16(0x92ea4 + 2*(3*k+j)) / 4096.0;
                if (fabs(a - coefficient(ctrl, i, j)) > 0.002) {
                    gun.phase = 0;
                    return;
                }
                gun.pose[i][j] = a;
                double stable = (i == 1 ? -6.4 : i == 0 ? -8.0 : 8.0) *
                                (int16_t)mem_r16(0x92ea4 + 2*(3*i+j)) / 4096.0;
                gun.target[i][j] = a + gun.lock * (stable - a);
                t += gun.target[i][j] * vec[j];
            }
            gun.root[i] = (int32_t)(ctrl[5+i] + data[25+i]);
            gun.translation[i] = t;
        }
        gun.phase = 3;
    } else if (pc == 0x8349c || pc == 0x834cc || pc == 0x83500) {
        int col = pc == 0x8349c ? 0 : pc == 0x834cc ? 1 : 2;
        if (gun.phase != (unsigned)(3+col)) return;
        for (int i = 0; i < 3; i++) {
            double a = 0, target = 0;
            for (int k = 0; k < 3; k++) {
                a += gun.pose[i][k] * vec[k];
                target += gun.target[i][k] * vec[k];
            }
            gun.expected[i][col] = a / 4096.0;
            gun.rotation[i][col] = target / 4096.0;
        }
        gun.phase++;
        if (gun.phase == 6 && g_trace_pgxp)
            LOGI("pose", "%u %d %d %d %d %d %d",
                 (unsigned)g_gpu_frame_counter, gun.root[0], gun.root[1], gun.root[2],
                 (int)lround(gun.translation[0]*4096), (int)lround(gun.translation[1]*4096),
                 (int)lround(gun.translation[2]*4096));
    }
}

static void correct_weapon(const uint32_t *ctrl, int vx, int vy, int vz, double *pos) {
    if (gun.phase != 6) return;
    bool root = true;
    for (int i = 0; i < 3; i++) {
        if ((int32_t)ctrl[5+i] != gun.root[i]) root = false;
        for (int j = 0; j < 3 && root; j++)
            if (fabs(coefficient(ctrl, i, j) - gun.expected[i][j]) > 0.002) root = false;
    }
    for (int i = 0; i < 3; i++) {
        if (root)
            pos[i] = gun.translation[i] + gun.rotation[i][0]*vx +
                     gun.rotation[i][1]*vy + gun.rotation[i][2]*vz;
        else /* Child bones keep their own animated rotation and offset. */
            pos[i] += gun.translation[i] - gun.root[i];
    }
    if (g_trace_pgxp) {
        /* Compare complete weapon passes, including articulated parts.
         * Hash the input separately to spot mesh changes or clipping. */
        PgxpStats *s = &g_pgxp_stats;
        int local[3] = {vx, vy, vz};
        s->weapon_vertices++;
        if (!root) s->weapon_children++;
        for (int i = 0; i < 3; i++) {
            s->weapon_input = (s->weapon_input ^ (unsigned)local[i]) * 16777619u;
            s->weapon_view = (s->weapon_view ^ (unsigned)lround(pos[i] * 4096)) * 16777619u;
        }
    }
}

/* Recover the sub-unit part discarded from the world view translation.
 * Require the full matrix and the actual Q12 camera origin to agree.
 * Distinct object transforms and non-game views pass through unchanged. */
static void observe_eye(const uint32_t *ctrl) {
    eye.valid = eye.flyby_world = false;
    memcpy(eye.ctrl, ctrl, sizeof eye.ctrl);
    if (!g_pgxp_cpu || g_region != REGION_USA) return;
    uint32_t camera = mem_r32(0xa49fc) & 0x1fffffffu;
    if (camera < 0x10000 || camera > 0x1fffc0) return;
    for (int i = 0; i < 3; i++) {
        double t = i == 2 && !g_camera.flyby ? 256.0 : 0;
        for (int j = 0; j < 3; j++) {
            int32_t pos = g_camera.flyby ? eye.origin[j] : (int32_t)mem_r32(camera+48+4*j);
            t -= coefficient(ctrl, i, j) * pos / 4096.0;
        }
        eye.residual[i] = t - (int32_t)ctrl[5+i];
        if (fabs(eye.residual[i]) > 1.5) return;
    }
    // Flyby vertices use the unmodified matrix, including its integer
    // translation. Update the renderer's inverse without shifting them.
    eye.flyby_world = g_camera.flyby;
    eye.valid = !g_camera.flyby;
}

static void capture_basis(const uint32_t ctrl[32], bool weapon) {
    float (*view)[4] = weapon ? g_camera.weapon_view : g_camera.view;
    for (int i = 0; i < 9; i++)
        view[i / 3][i % 3] = (float)(int16_t)(ctrl[i / 2] >> ((i & 1) * 16)) / 4096.0f;
    for (int i = 0; i < 3; i++)
        view[i][3] = (float)(int32_t)ctrl[5 + i];
    if (weapon) {
        g_camera.weapon_h = (uint16_t)ctrl[26];
        g_camera.weapon_valid = true;
    } else {
        g_camera.h = (uint16_t)ctrl[26];
        g_camera.pivot[0] = (int32_t)ctrl[24] / 65536.0f;
        g_camera.pivot[1] = (int32_t)ctrl[25] / 65536.0f;
    }
}

void camera_observe(const uint32_t ctrl[32], bool weapon) {
    capture_basis(ctrl, weapon);
    if (!weapon) {
        gun.phase = 0;
        // The title camera has no player pivot. Its spline advances
        // between the visibility tests and the bulk of the MAP draws.
        // Validate those draws against the eye sampled at setup.
        g_camera.flyby = false;
        if (g_pgxp_cpu && g_region == REGION_USA) {
            unsigned level = mem_r8(0xa4612);
            uint32_t camera = mem_r32(0xa49fc) & 0x1fffffffu;
            if (level >= 30 && level <= 33 && mem_r16(0xa4610) == 2 &&
                mem_r32(0xa4630) == UINT32_MAX && camera >= 0x10000 && camera <= 0x1fffc0) {
                g_camera.flyby = true;
                for (int j = 0; j < 3; j++)
                    eye.origin[j] = (int32_t)mem_r32(camera+48+4*j);
            }
        }
        observe_eye(ctrl);
        g_camera.view_valid = true;
        g_camera.weapon_valid = false;
    }
}

/* data register indices */
enum {
    VXY0, VZ0, VXY1, VZ1, VXY2, VZ2, RGBC, OTZ, IR0, IR1, IR2, IR3, SXY0,
    SXY1, SXY2, SXYP, SZ0, SZ1, SZ2, SZ3, RGB0, RGB1, RGB2, RES1, MAC0, MAC1,
    MAC2, MAC3, IRGB, ORGB, LZCS, LZCR
};
/* control register indices */
enum {
    RT11RT12, RT13RT21, RT22RT23, RT31RT32, RT33, TRX, TRY, TRZ, L11L12,
    L13L21, L22L23, L31L32, L33, RBK, GBK, BBK, LR1LR2, LR3LG1, LG2LG3,
    LB1LB2, LB3, RFC, GFC, BFC, OFX, OFY, H, DQA, DQB, ZSF3, ZSF4, FLAG
};

#define D (c->gte.data)
#define C (c->gte.ctrl)

static inline int32_t lo16(uint32_t v) { return (int16_t)(v & 0xFFFF); }
static inline int32_t hi16(uint32_t v) { return (int16_t)(v >> 16); }

/* matrix element access: m is base ctrl index of a 3x3 matrix (0,8,16) */
static inline int32_t M(CPU *c, int m, int row, int col) {
    int idx = row * 3 + col;
    uint32_t w = C[m + idx / 2];
    return (idx & 1) ? hi16(w) : lo16(w);
}

static inline int32_t VX(CPU *c, int n) { return lo16(D[n * 2]); }
static inline int32_t VY(CPU *c, int n) { return hi16(D[n * 2]); }
static inline int32_t VZ(CPU *c, int n) { return lo16(D[n * 2 + 1]); }

static inline void set_flag(CPU *c, uint32_t bit) { C[FLAG] |= bit; }

/* --- MAC1..3: 44-bit overflow checks, value kept as 44-bit sign-extended */
static inline int64_t mac_check(CPU *c, int i, int64_t v) {
    if (v > 0x7FFFFFFFFFFLL)
        set_flag(c, 1u << (31 - i)); /* MAC1 +ovf = bit30, MAC2 29, MAC3 28 */
    else if (v < -0x80000000000LL)
        set_flag(c, 1u << (28 - i)); /* MAC1 -ovf = bit27, MAC2 26, MAC3 25 */
    return (int64_t)((uint64_t)v << 20) >> 20;
}

static inline void set_mac(CPU *c, int i, int64_t v, int shift) {
    mac_check(c, i, v);
    D[MAC0 + i] = (uint32_t)(int32_t)(v >> shift);
}

static inline void set_mac0(CPU *c, int64_t v) {
    if (v > 0x7FFFFFFFLL)
        set_flag(c, 1u << 16);
    else if (v < -0x80000000LL)
        set_flag(c, 1u << 15);
    D[MAC0] = (uint32_t)(int32_t)v;
}

static inline int32_t sat_ir(CPU *c, int i, int32_t v, int lm) {
    int32_t lo = lm ? 0 : -0x8000;
    if (v < lo) {
        set_flag(c, 1u << (25 - i)); /* IR1 bit24, IR2 23, IR3 22 */
        return lo;
    }
    if (v > 0x7FFF) {
        set_flag(c, 1u << (25 - i));
        return 0x7FFF;
    }
    return v;
}

static inline void set_ir(CPU *c, int i, int32_t v, int lm) {
    D[IR0 + i] = (uint32_t)sat_ir(c, i, v, lm);
}

static inline void macs_to_irs(CPU *c, int lm) {
    set_ir(c, 1, (int32_t)D[MAC1], lm);
    set_ir(c, 2, (int32_t)D[MAC2], lm);
    set_ir(c, 3, (int32_t)D[MAC3], lm);
}

static inline uint32_t sat_color(CPU *c, int i, int32_t v) {
    if (v < 0) { set_flag(c, 1u << (22 - i)); return 0; }  /* R bit21 */
    if (v > 255) { set_flag(c, 1u << (22 - i)); return 255; }
    return (uint32_t)v;
}

static void push_color(CPU *c) {
    uint32_t r = sat_color(c, 1, (int32_t)D[MAC1] >> 4);
    uint32_t g = sat_color(c, 2, (int32_t)D[MAC2] >> 4);
    uint32_t b = sat_color(c, 3, (int32_t)D[MAC3] >> 4);
    D[RGB0] = D[RGB1];
    D[RGB1] = D[RGB2];
    D[RGB2] = r | (g << 8) | (b << 16) | (D[RGBC] & 0xFF000000u);
}

static void push_sz(CPU *c, int64_t v) {
    if (v < 0) { set_flag(c, 1u << 18); v = 0; }
    else if (v > 0xFFFF) { set_flag(c, 1u << 18); v = 0xFFFF; }
    D[SZ0] = D[SZ1];
    D[SZ1] = D[SZ2];
    D[SZ2] = D[SZ3];
    D[SZ3] = (uint32_t)v;
}

static void push_sxy(CPU *c, int64_t x, int64_t y) {
    if (x < -0x400) { set_flag(c, 1u << 14); x = -0x400; }
    else if (x > 0x3FF) { set_flag(c, 1u << 14); x = 0x3FF; }
    if (y < -0x400) { set_flag(c, 1u << 13); y = -0x400; }
    else if (y > 0x3FF) { set_flag(c, 1u << 13); y = 0x3FF; }
    D[SXY0] = D[SXY1];
    D[SXY1] = D[SXY2];
    D[SXY2] = ((uint32_t)x & 0xFFFF) | ((uint32_t)y << 16);
    if (g_ws_enabled)
        ws_record((int32_t)x, (int32_t)y);
}

/* --- UNR division ------------------------------------------------------ */
static uint8_t unr_table[0x101];
static int unr_ready;

static void unr_init(void) {
    for (int i = 0; i < 0x101; i++) {
        int v = (0x40000 / (i + 0x100) + 1) / 2 - 0x101;
        unr_table[i] = (uint8_t)(v < 0 ? 0 : v);
    }
    unr_ready = 1;
}

static uint32_t gte_divide(CPU *c, uint32_t h, uint32_t sz3) {
    if (h < sz3 * 2) {
        int z = __builtin_clz((uint32_t)sz3 & 0xFFFF) - 16; /* leading zeros in 16 bits */
        if (sz3 == 0) z = 16;
        uint64_t n = (uint64_t)h << z;
        uint32_t d = (uint32_t)sz3 << z;
        uint32_t u = unr_table[(d - 0x7FC0) >> 7] + 0x101;
        d = (0x2000080 - d * u) >> 8;
        d = (0x0000080 + d * u) >> 8;
        uint64_t q = (n * d + 0x8000) >> 16;
        return q > 0x1FFFF ? 0x1FFFF : (uint32_t)q;
    }
    set_flag(c, 1u << 17);
    return 0x1FFFF;
}

/* --- perspective transform of one vertex -------------------------------- */
static void rtp(CPU *c, int v, int sf, int lm, int last) {
    int shift = sf ? 12 : 0;
    int32_t vx = VX(c, v), vy = VY(c, v), vz = VZ(c, v);
    int64_t x = ((int64_t)(int32_t)C[TRX] << 12);
    x = mac_check(c, 1, x + M(c, 0, 0, 0) * vx);
    x = mac_check(c, 1, x + M(c, 0, 0, 1) * vy);
    x = mac_check(c, 1, x + M(c, 0, 0, 2) * vz);
    int64_t y = ((int64_t)(int32_t)C[TRY] << 12);
    y = mac_check(c, 2, y + M(c, 0, 1, 0) * vx);
    y = mac_check(c, 2, y + M(c, 0, 1, 1) * vy);
    y = mac_check(c, 2, y + M(c, 0, 1, 2) * vz);
    int64_t z = ((int64_t)(int32_t)C[TRZ] << 12);
    z = mac_check(c, 3, z + M(c, 0, 2, 0) * vx);
    z = mac_check(c, 3, z + M(c, 0, 2, 1) * vy);
    z = mac_check(c, 3, z + M(c, 0, 2, 2) * vz);
    D[MAC1] = (uint32_t)(int32_t)(x >> shift);
    D[MAC2] = (uint32_t)(int32_t)(y >> shift);
    D[MAC3] = (uint32_t)(int32_t)(z >> shift);
    set_ir(c, 1, (int32_t)D[MAC1], lm);
    set_ir(c, 2, (int32_t)D[MAC2], lm);
    /* IR3 quirk: the saturation flag is computed from MAC3>>12 regardless
     * of sf, while the value is saturated normally */
    {
        int32_t z12 = (int32_t)(z >> 12);
        int32_t m3 = (int32_t)D[MAC3];
        int32_t lo = lm ? 0 : -0x8000;
        if (z12 < -0x8000 || z12 > 0x7FFF)
            set_flag(c, 1u << 22);
        D[IR3] = (uint32_t)(m3 < lo ? lo : (m3 > 0x7FFF ? 0x7FFF : m3));
    }
    push_sz(c, z >> 12);
    uint32_t q = gte_divide(c, C[H] & 0xFFFF, D[SZ3]);
    int64_t px = (int64_t)q * (int16_t)D[IR1];
    /* USA attract playback uses the screen-space result of 80035160
     * in the recorded simulation. Its two callers (one recursive) and
     * the return from 800350BC cover both RTPT and RTPS. Widening these
     * tests diverges at update 105. Keep the scene and sight wide. */
    uint32_t ra = c->r[31] & 0x1fffffffu;
    bool native_demo = g_legacy_demo && (ra == 0x35c14 || ra == 0x35660 || ra == 0x352f0);
    if (g_ws_enabled && !native_demo) /* widescreen: narrower horizontal projection */
        px = (px * g_ws_k_fp) >> 16;
    int64_t sx = px + (int32_t)C[OFX];
    int64_t sy = (int64_t)q * (int16_t)D[IR2] + (int32_t)C[OFY];
    set_mac0(c, sx);
    set_mac0(c, sy);
    push_sxy(c, sx >> 16, sy >> 16);
    if (g_pgxp) {
        /* precise projection: true division instead of the UNR reciprocal,
         * no rounding to whole pixels and no saturation. It is kept in
         * homogeneous form (x·z, y·z, z), which stays meaningful where the
         * hardware result is garbage: very near the camera (its divider
         * overflows), far off-screen (SXY saturate) and at or behind the
         * eye (z <= 0), where the renderer clips the polygon instead. */
        double zf = (double)z / 4096.0;
        double xf = (double)x / (double)(1 << shift);
        double yf = (double)y / (double)(1 << shift);
        double pos[3] = {xf, yf, zf};
        if (g_pgxp_cpu && sf) {
            if (g_camera.drawing_weapon)
                correct_weapon(C, vx, vy, vz, pos);
            else if (g_camera.view_valid) {
                /* The camera setup can leave the preceding frame's matrix
                 * loaded until the next room draw, especially during turns. */
                if (memcmp(eye.ctrl, C, sizeof eye.ctrl)) {
                    observe_eye(C);
                    if ((eye.valid && g_camera.await_world) || eye.flyby_world)
                        capture_basis(C, false);
                }
                if (eye.valid) {
                    for (int i = 0; i < 3; i++)
                        pos[i] += eye.residual[i];
                    if (g_trace_pgxp) g_pgxp_stats.world++;
                }
            }
            xf = pos[0];
            yf = pos[1];
            zf = pos[2];
        }
        double hh = (double)(C[H] & 0xFFFF);
        double hx = (double)(int32_t)C[OFX] / 65536.0 * zf + xf * hh * (native_demo ? 1.0 : g_ws_k);
        double hy = (double)(int32_t)C[OFY] / 65536.0 * zf + yf * hh;
        if (zf == 0.0) /* w = 0 means unknown: put it just behind the eye */
            zf = -1.0 / 4096.0;
        if (g_camera.drawing_weapon && !g_camera.weapon_valid)
            camera_observe(C, true);
        pgxp_project((PgxpVtx){(float)hx, (float)hy, (float)zf, D[SXY2],
            g_camera.drawing_weapon, q == 0x1FFFF,
            {(float)(sf ? xf : xf / 4096.0), (float)(sf ? yf : yf / 4096.0), (float)pos[2], 1}, 0, 0, 0, 0, 0, 0});
    }
    if (last) {
        /* depth cue factor IR0 = DQB + DQA * H / SZ. In game the scene is lit
         * with DCPL, which fades each colour to the far colour (black) by IR0:
         * the fade starts near SZ 5000 and is complete near SZ 25000. The view
         * distance setting multiplies H / SZ by its factor here, as if the
         * point were that many times nearer, pushing the fade further away;
         * the projection itself is unchanged. */
        if (g_view_distance_pct > 100)
            q = (uint32_t)((uint64_t)q * (uint32_t)g_view_distance_pct / 100);
        int64_t dq = (int64_t)q * (int16_t)C[DQA] + (int32_t)C[DQB];
        set_mac0(c, dq);
        int64_t ir0 = dq >> 12;
        if (ir0 < 0) { set_flag(c, 1u << 12); ir0 = 0; }
        else if (ir0 > 0x1000) { set_flag(c, 1u << 12); ir0 = 0x1000; }
        D[IR0] = (uint32_t)ir0;
    }
}

/* --- generic matrix * vector + translation ----------------------------- */
static void mvmva_core(CPU *c, int mx, const int32_t vec[3], int cv, int sf,
                       int lm) {
    int shift = sf ? 12 : 0;
    int32_t tr[3] = {0, 0, 0};
    if (cv == 0) {
        tr[0] = (int32_t)C[TRX]; tr[1] = (int32_t)C[TRY]; tr[2] = (int32_t)C[TRZ];
    } else if (cv == 1) {
        tr[0] = (int32_t)C[RBK]; tr[1] = (int32_t)C[GBK]; tr[2] = (int32_t)C[BBK];
    } else if (cv == 2) {
        tr[0] = (int32_t)C[RFC]; tr[1] = (int32_t)C[GFC]; tr[2] = (int32_t)C[BFC];
    }
    for (int i = 0; i < 3; i++) {
        int32_t m0, m1, m2;
        if (mx == 3) {
            /* garbage matrix: row = [-R<<4, R<<4, IR0], all rows use RT13/RT22 */
            int32_t r = (int32_t)(D[RGBC] & 0xFF);
            m0 = -(r << 4);
            m1 = r << 4;
            m2 = (int16_t)D[IR0];
            if (i == 1) { m0 = M(c, 0, 0, 2); m1 = M(c, 0, 0, 2); m2 = M(c, 0, 0, 2); }
            if (i == 2) { m0 = M(c, 0, 1, 1); m1 = M(c, 0, 1, 1); m2 = M(c, 0, 1, 1); }
        } else {
            int base = mx * 8;
            m0 = M(c, base, i, 0);
            m1 = M(c, base, i, 1);
            m2 = M(c, base, i, 2);
        }
        int64_t acc = (int64_t)tr[i] << 12;
        if (cv == 2) {
            /* far colour bug: the first column product only affects
             * flags; the result uses columns 2 and 3 */
            int64_t t = mac_check(c, i + 1, acc + (int64_t)m0 * vec[0]);
            sat_ir(c, i + 1, (int32_t)(t >> shift), 0);
            acc = mac_check(c, i + 1, (int64_t)m1 * vec[1]);
            acc = mac_check(c, i + 1, acc + (int64_t)m2 * vec[2]);
        } else {
            acc = mac_check(c, i + 1, acc + (int64_t)m0 * vec[0]);
            acc = mac_check(c, i + 1, acc + (int64_t)m1 * vec[1]);
            acc = mac_check(c, i + 1, acc + (int64_t)m2 * vec[2]);
        }
        D[MAC1 + i] = (uint32_t)(int32_t)(acc >> shift);
    }
    macs_to_irs(c, lm);
}

/* lighting helpers --------------------------------------------------- */
static void light_matrix(CPU *c, int v, int sf, int lm) {
    /* IR = sat(L * V) */
    int32_t vec[3] = {VX(c, v), VY(c, v), VZ(c, v)};
    mvmva_core(c, 1, vec, 3, sf, lm);
}

static void color_matrix_bk(CPU *c, int sf, int lm) {
    int32_t vec[3] = {(int16_t)D[IR1], (int16_t)D[IR2], (int16_t)D[IR3]};
    mvmva_core(c, 2, vec, 1, sf, lm);
}

/* MAC = (RGB<<4) * IR, used by NCC/CC */
static void color_mul_ir(CPU *c, int sf) {
    int shift = sf ? 12 : 0;
    uint32_t rgb = D[RGBC];
    int64_t r = (int64_t)((rgb & 0xFF) << 4) * (int16_t)D[IR1];
    int64_t g = (int64_t)(((rgb >> 8) & 0xFF) << 4) * (int16_t)D[IR2];
    int64_t b = (int64_t)(((rgb >> 16) & 0xFF) << 4) * (int16_t)D[IR3];
    set_mac(c, 1, r, shift);
    set_mac(c, 2, g, shift);
    set_mac(c, 3, b, shift);
}

/* depth cue interpolation: MAC = MAC + (FC - MAC) * IR0, applied to the
 * value already in MAC1..3 (expressed in the unshifted 12.12 domain via
 * in[]). */
static void depth_cue(CPU *c, const int64_t in[3], int sf, int lm) {
    int shift = sf ? 12 : 0;
    int32_t fc[3] = {(int32_t)C[RFC], (int32_t)C[GFC], (int32_t)C[BFC]};
    int16_t ir0 = (int16_t)D[IR0];
    int64_t tmp[3];
    for (int i = 0; i < 3; i++) {
        int64_t d = mac_check(c, i + 1, ((int64_t)fc[i] << 12) - in[i]);
        tmp[i] = sat_ir(c, i + 1, (int32_t)(d >> shift), 0);
    }
    for (int i = 0; i < 3; i++) {
        int64_t v = mac_check(c, i + 1, in[i] + tmp[i] * ir0);
        D[MAC1 + i] = (uint32_t)(int32_t)(v >> shift);
    }
    macs_to_irs(c, lm);
}

static void ncd(CPU *c, int v, int sf, int lm) {
    light_matrix(c, v, sf, lm);
    color_matrix_bk(c, sf, lm);
    /* MAC = (RGB<<4)*IR, then depth cue */
    uint32_t rgb = D[RGBC];
    int64_t in[3] = {
        (int64_t)((rgb & 0xFF) << 4) * (int16_t)D[IR1],
        (int64_t)(((rgb >> 8) & 0xFF) << 4) * (int16_t)D[IR2],
        (int64_t)(((rgb >> 16) & 0xFF) << 4) * (int16_t)D[IR3],
    };
    depth_cue(c, in, sf, lm);
    push_color(c);
}

static void ncc(CPU *c, int v, int sf, int lm) {
    light_matrix(c, v, sf, lm);
    color_matrix_bk(c, sf, lm);
    color_mul_ir(c, sf);
    macs_to_irs(c, lm);
    push_color(c);
}

static void nc(CPU *c, int v, int sf, int lm) {
    light_matrix(c, v, sf, lm);
    color_matrix_bk(c, sf, lm);
    push_color(c);
}

static void dpc_color(CPU *c, uint32_t rgb, int sf, int lm) {
    int64_t in[3] = {
        (int64_t)(rgb & 0xFF) << 16,
        (int64_t)((rgb >> 8) & 0xFF) << 16,
        (int64_t)((rgb >> 16) & 0xFF) << 16,
    };
    depth_cue(c, in, sf, lm);
    push_color(c);
}

/* ------------------------------------------------------------------ */

void gte_command(CPU *c, uint32_t cmd) {
    if (!unr_ready)
        unr_init();
    int sf = (cmd >> 19) & 1;
    int lm = (cmd >> 10) & 1;
    int shift = sf ? 12 : 0;
    C[FLAG] = 0;
    switch (cmd & 0x3F) {
    case 0x01: /* RTPS */
        rtp(c, 0, sf, lm, 1);
        break;
    case 0x30: /* RTPT */
        rtp(c, 0, sf, lm, 0);
        rtp(c, 1, sf, lm, 0);
        rtp(c, 2, sf, lm, 1);
        break;
    case 0x06: { /* NCLIP */
        int64_t x0 = lo16(D[SXY0]), y0 = hi16(D[SXY0]);
        int64_t x1 = lo16(D[SXY1]), y1 = hi16(D[SXY1]);
        int64_t x2 = lo16(D[SXY2]), y2 = hi16(D[SXY2]);
        int64_t n = x0 * y1 + x1 * y2 + x2 * y0 - x0 * y2 - x1 * y0 - x2 * y1;
        if (g_pgxp) {
            const uint32_t sxy[3] = {D[SXY0], D[SXY1], D[SXY2]};
            int64_t hardware = n;
            n = pgxp_nclip(n, sxy);
            if (g_trace_pgxp) {
                g_pgxp_stats.nclip++;
                g_pgxp_stats.nonpositive += n <= 0;
                g_pgxp_stats.corrected += n != hardware;
            }
        }
        set_mac0(c, n);
        break;
    }
    case 0x0C: { /* OP (outer product) */
        int64_t d1 = M(c, 0, 0, 0), d2 = M(c, 0, 1, 1), d3 = M(c, 0, 2, 2);
        int64_t i1 = (int16_t)D[IR1], i2 = (int16_t)D[IR2], i3 = (int16_t)D[IR3];
        set_mac(c, 1, mac_check(c, 1, i3 * d2) - i2 * d3, shift);
        set_mac(c, 2, mac_check(c, 2, i1 * d3) - i3 * d1, shift);
        set_mac(c, 3, mac_check(c, 3, i2 * d1) - i1 * d2, shift);
        macs_to_irs(c, lm);
        break;
    }
    case 0x10: /* DPCS */
        dpc_color(c, D[RGBC], sf, lm);
        break;
    case 0x2A: /* DPCT */
        for (int i = 0; i < 3; i++)
            dpc_color(c, D[RGB0], sf, lm);
        break;
    case 0x11: { /* INTPL */
        int64_t in[3] = {(int64_t)(int16_t)D[IR1] << 12,
                         (int64_t)(int16_t)D[IR2] << 12,
                         (int64_t)(int16_t)D[IR3] << 12};
        depth_cue(c, in, sf, lm);
        push_color(c);
        break;
    }
    case 0x12: { /* MVMVA */
        int mx = (cmd >> 17) & 3, v = (cmd >> 15) & 3, cv = (cmd >> 13) & 3;
        int32_t vec[3];
        if (v == 3) {
            vec[0] = (int16_t)D[IR1];
            vec[1] = (int16_t)D[IR2];
            vec[2] = (int16_t)D[IR3];
        } else {
            vec[0] = VX(c, v);
            vec[1] = VY(c, v);
            vec[2] = VZ(c, v);
        }
        mvmva_core(c, mx, vec, cv, sf, lm);
        break;
    }
    case 0x13: ncd(c, 0, sf, lm); break;                        /* NCDS */
    case 0x16: for (int v = 0; v < 3; v++) ncd(c, v, sf, lm); break; /* NCDT */
    case 0x1B: ncc(c, 0, sf, lm); break;                        /* NCCS */
    case 0x3F: for (int v = 0; v < 3; v++) ncc(c, v, sf, lm); break; /* NCCT */
    case 0x1E: nc(c, 0, sf, lm); break;                         /* NCS */
    case 0x20: for (int v = 0; v < 3; v++) nc(c, v, sf, lm); break;  /* NCT */
    case 0x14: { /* CDP */
        color_matrix_bk(c, sf, lm);
        uint32_t rgb = D[RGBC];
        int64_t in[3] = {
            (int64_t)((rgb & 0xFF) << 4) * (int16_t)D[IR1],
            (int64_t)(((rgb >> 8) & 0xFF) << 4) * (int16_t)D[IR2],
            (int64_t)(((rgb >> 16) & 0xFF) << 4) * (int16_t)D[IR3],
        };
        depth_cue(c, in, sf, lm);
        push_color(c);
        break;
    }
    case 0x1C: /* CC */
        color_matrix_bk(c, sf, lm);
        color_mul_ir(c, sf);
        macs_to_irs(c, lm);
        push_color(c);
        break;
    case 0x28: { /* SQR */
        int64_t i1 = (int16_t)D[IR1], i2 = (int16_t)D[IR2], i3 = (int16_t)D[IR3];
        set_mac(c, 1, i1 * i1, shift);
        set_mac(c, 2, i2 * i2, shift);
        set_mac(c, 3, i3 * i3, shift);
        macs_to_irs(c, lm);
        break;
    }
    case 0x29: { /* DCPL */
        uint32_t rgb = D[RGBC];
        int64_t in[3] = {
            (int64_t)((rgb & 0xFF) << 4) * (int16_t)D[IR1],
            (int64_t)(((rgb >> 8) & 0xFF) << 4) * (int16_t)D[IR2],
            (int64_t)(((rgb >> 16) & 0xFF) << 4) * (int16_t)D[IR3],
        };
        depth_cue(c, in, sf, lm);
        push_color(c);
        break;
    }
    case 0x2D: { /* AVSZ3 */
        int64_t s = (int64_t)(int16_t)C[ZSF3] *
                    ((int64_t)(D[SZ1] & 0xFFFF) + (D[SZ2] & 0xFFFF) + (D[SZ3] & 0xFFFF));
        set_mac0(c, s);
        int64_t o = s >> 12;
        if (o < 0) { set_flag(c, 1u << 18); o = 0; }
        else if (o > 0xFFFF) { set_flag(c, 1u << 18); o = 0xFFFF; }
        D[OTZ] = (uint32_t)o;
        break;
    }
    case 0x2E: { /* AVSZ4 */
        int64_t s = (int64_t)(int16_t)C[ZSF4] *
                    ((int64_t)(D[SZ0] & 0xFFFF) + (D[SZ1] & 0xFFFF) +
                     (D[SZ2] & 0xFFFF) + (D[SZ3] & 0xFFFF));
        set_mac0(c, s);
        int64_t o = s >> 12;
        if (o < 0) { set_flag(c, 1u << 18); o = 0; }
        else if (o > 0xFFFF) { set_flag(c, 1u << 18); o = 0xFFFF; }
        D[OTZ] = (uint32_t)o;
        break;
    }
    case 0x3D: { /* GPF */
        int64_t ir0 = (int16_t)D[IR0];
        set_mac(c, 1, ir0 * (int16_t)D[IR1], shift);
        set_mac(c, 2, ir0 * (int16_t)D[IR2], shift);
        set_mac(c, 3, ir0 * (int16_t)D[IR3], shift);
        macs_to_irs(c, lm);
        push_color(c);
        break;
    }
    case 0x3E: { /* GPL */
        int64_t ir0 = (int16_t)D[IR0];
        int64_t m1 = (int64_t)(int32_t)D[MAC1] << shift;
        int64_t m2 = (int64_t)(int32_t)D[MAC2] << shift;
        int64_t m3 = (int64_t)(int32_t)D[MAC3] << shift;
        set_mac(c, 1, mac_check(c, 1, m1) + ir0 * (int16_t)D[IR1], shift);
        set_mac(c, 2, mac_check(c, 2, m2) + ir0 * (int16_t)D[IR2], shift);
        set_mac(c, 3, mac_check(c, 3, m3) + ir0 * (int16_t)D[IR3], shift);
        macs_to_irs(c, lm);
        push_color(c);
        break;
    }
    default:
        LOGW("gte", "unknown GTE command %07X", cmd);
        break;
    }
    if (C[FLAG] & 0x7F87E000u)
        C[FLAG] |= 0x80000000u;
}

/* ------------------------------------------------------------------ */
/* register access                                                     */

static uint32_t orgb(CPU *c) {
    int32_t r = (int16_t)D[IR1] >> 7, g = (int16_t)D[IR2] >> 7,
            b = (int16_t)D[IR3] >> 7;
    r = r < 0 ? 0 : (r > 0x1F ? 0x1F : r);
    g = g < 0 ? 0 : (g > 0x1F ? 0x1F : g);
    b = b < 0 ? 0 : (b > 0x1F ? 0x1F : b);
    return (uint32_t)(r | (g << 5) | (b << 10));
}

uint32_t gte_read_data(CPU *c, int reg) {
    switch (reg) {
    case VZ0: case VZ1: case VZ2: case IR0: case IR1: case IR2: case IR3:
        return (uint32_t)(int32_t)(int16_t)D[reg];
    case OTZ: case SZ0: case SZ1: case SZ2: case SZ3:
        return D[reg] & 0xFFFF;
    case SXYP:
        return D[SXY2];
    case IRGB: case ORGB:
        return orgb(c);
    default:
        return D[reg];
    }
}

void gte_write_data(CPU *c, int reg, uint32_t v) {
    switch (reg) {
    case SXYP:
        D[SXY0] = D[SXY1];
        D[SXY1] = D[SXY2];
        D[SXY2] = v;
        break;
    case IRGB:
        D[IRGB] = v & 0x7FFF;
        D[IR1] = (v & 0x1F) << 7;
        D[IR2] = ((v >> 5) & 0x1F) << 7;
        D[IR3] = ((v >> 10) & 0x1F) << 7;
        break;
    case ORGB:
    case LZCR:
        break;
    case LZCS: {
        D[LZCS] = v;
        uint32_t x = (v & 0x80000000u) ? ~v : v;
        D[LZCR] = x ? (uint32_t)__builtin_clz(x) : 32;
        break;
    }
    default:
        D[reg] = v;
        break;
    }
}

uint32_t gte_read_ctrl(CPU *c, int reg) {
    switch (reg) {
    case RT33: case L33: case LB3: case H: case DQA: case ZSF3: case ZSF4:
        /* 16-bit registers read back sign-extended (including H) */
        return (uint32_t)(int32_t)(int16_t)C[reg];
    default:
        return C[reg];
    }
}

void gte_write_ctrl(CPU *c, int reg, uint32_t v) {
    switch (reg) {
    case RT33: case L33: case LB3: case H: case DQA: case ZSF3: case ZSF4:
        C[reg] = v & 0xFFFF;
        break;
    case FLAG:
        C[FLAG] = v & 0x7FFFF000u;
        if (C[FLAG] & 0x7F87E000u)
            C[FLAG] |= 0x80000000u;
        break;
    default:
        C[reg] = v;
        break;
    }
}
