/*
 * Stage 6: Modern Per-Pixel Lighting & 2048x2048 Reverse-Z Flashlight Shadow Map Manager.
 */
#include "stage6_gpu.h"
#include "../runtime/camera.h"
#include "../runtime/psx.h"

#include <math.h>
#include <string.h>

_Static_assert(sizeof(Stage6VertUniform) == 144, "light projection layout");
_Static_assert(sizeof(Stage6FragUniform) == 80, "light parameter layout");
_Static_assert(sizeof(Stage6GpuLight) == 64, "light storage stride");

bool g_modern_lighting = false;
bool g_trace_lighting = false;
bool g_stage6_force_flashlight = false;
bool g_disable_lamp_shadows = false;

typedef struct {
    float wx, wy, wz;
    float dx, dy, dz;
    float r, g, b;
    float radius_world;
    float intensity;
    float cos_inner;
    float cos_outer;
    uint32_t flags;
} RawWorldLight;

static RawWorldLight g_raw_lights[STAGE6_MAX_LIGHTS];
static uint32_t g_raw_light_count = 0;
/* Turning the lamp off detaches its node, clears player+0x40 and
 * subtracts six intensity units per tick until the node is freed.
 * Match the detached lamp narrowly so ordinary flashes are untouched.
 * Rebuild this list from guest memory on load, including during a fade. */
static uint32_t lamp_nodes[STAGE6_MAX_LIGHTS];
static unsigned lamp_count;
static float lamp_level;

static bool lamp_node(uint32_t p, uint32_t lamp) {
    if (lamp && (p & 0x1fffffffu) == lamp)
        return true;
    return mem_r32(p + 0x10) == 0 && mem_r32(p + 0x0c) == 5 &&
           mem_r16(p + 0x24) == 6 && mem_r16(p + 0x2c) == 154 &&
           mem_r16(p + 0x2e) == 174 && mem_r16(p + 0x30) == 181;
}

static uint32_t lamp_pointer(void) {
    uint32_t ps = mem_r32(rg(0x800A49ECu)) & 0x1fffffffu;
    return ps >= 0x10000 && ps <= 0x1fffb8 ? mem_r32(ps + 0x40) & 0x1fffffffu : 0;
}

void stage6_mask_lamps(bool mask) {
    // Revalidate in case the game has already reused a node slot.
    if (!lamp_count) return;
    uint32_t lamp = lamp_pointer();
    for (unsigned i = 0; i < lamp_count; ++i) {
        uint32_t p = lamp_nodes[i];
        if (lamp_node(p, lamp))
            mem_w8(p + 0x34, mask ? 0 : 1);
    }
}

static Stage6FrameState S6 = {
    .fog_start = 2400.0f,
    .fog_end = 18000.0f,
    .world_to_gte_scale = 8.0f
};

static inline float vec3_dot(const float a[3], const float b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static inline void vec3_cross(float out[3], const float a[3], const float b[3]) {
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

static inline float vec3_norm(float v[3]) {
    float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 1e-6f) {
        v[0] /= l; v[1] /= l; v[2] /= l;
    }
    return l;
}

/* Column-major Vulkan Reverse-Z clip-space (near_z -> 1.0, far_z -> 0.0)
 * lookAt * perspective for GTE camera space (+X right, +Y down, +Z forward).
 * Reverse-Z improves floating-point depth precision at the far end of the beam. */
void stage6_build_spot_matrix(float out[16],
                              const float eye[3], const float dir[3],
                              float fov_rad, float near_z, float far_z) {
    float f[3] = {dir[0], dir[1], dir[2]};
    if (vec3_norm(f) < 1e-5f) {
        f[0] = 0.0f; f[1] = 0.0f; f[2] = 1.0f;
    }
    /* In GTE camera space, screen-down is +Y, so "up" is (0, -1, 0) */
    float up_ref[3] = {0.0f, -1.0f, 0.0f};
    if (fabsf(vec3_dot(f, up_ref)) > 0.98f) {
        up_ref[0] = 1.0f; up_ref[1] = 0.0f; up_ref[2] = 0.0f;
    }
    float r[3], u[3];
    vec3_cross(r, f, up_ref); /* for f=(0,0,1), up_ref=(0,-1,0): r = (+1, 0, 0) = screen-right */
    vec3_norm(r);
    vec3_cross(u, r, f);      /* u = (0, -1, 0) = screen-up */
    vec3_norm(u);

    float tan_half = tanf(fov_rad * 0.5f);
    float sx = 1.0f / tan_half;
    float sy = 1.0f / tan_half;

    /* Reverse-Z: cz / vz = a_z + b_z / vz, mapping vz = near_z -> 1.0, vz = far_z -> 0.0 */
    float inv_span = 1.0f / (far_z - near_z);
    float a_z = -near_z * inv_span;
    float b_z = (near_z * far_z) * inv_span;

    float tx = -vec3_dot(r, eye);
    float ty = -vec3_dot(u, eye);
    float tz = -vec3_dot(f, eye);

    /* Column-major 4x4: out[col*4 + row]
     * SDL3 GPU (Vulkan flipped viewport / D3D12 / Metal) maps NDC +Y to texture top (v=0)
     * and NDC -Y to texture bottom (v=1). Since u=(0,-1,0) points screen-up, +sy * vy puts
     * screen-up at NDC +Y (v=0) and screen-down at NDC -Y (v=1). */
    out[0]  = sx * r[0];   out[4]  = sx * r[1];   out[8]  = sx * r[2];   out[12] = sx * tx;
    out[1]  = sy * u[0];   out[5]  = sy * u[1];   out[9]  = sy * u[2];   out[13] = sy * ty;
    out[2]  = a_z * f[0];  out[6]  = a_z * f[1];  out[10] = a_z * f[2];  out[14] = a_z * tz + b_z;
    out[3]  = f[0];        out[7]  = f[1];        out[11] = f[2];        out[15] = tz;
}

static bool in_psx_ram(uint32_t a) {
    return a != 0u && (a & 0x1FFFFFFFu) < 0x1FFFC0u;
}

/* Estimate world->GTE scale from the rotation matrix row norm (exact in ALIEN.BIN: 8.0). */
static float detect_world_scale(void) {
    if (!g_camera.view_valid) return 8.0f;
    float n0 = sqrtf(g_camera.view[0][0] * g_camera.view[0][0] +
                     g_camera.view[0][1] * g_camera.view[0][1] +
                     g_camera.view[0][2] * g_camera.view[0][2]);
    if (n0 > 12.0f) return 16.0f;
    if (n0 > 5.0f)  return 8.0f;
    if (n0 > 2.5f)  return 4.0f;
    if (n0 > 1.4f)  return 2.0f;
    if (n0 > 0.25f) return 1.0f;
    return 8.0f;
}

void stage6_extract_frame_lights(void) {
    uint32_t head   = mem_r32(rg(0x800A45E8u));
    g_raw_light_count = 0;
    lamp_count = 0;
    uint32_t lamp = lamp_pointer();
    uint32_t ps = mem_r32(rg(0x800A49ECu)) & 0x1fffffffu;
    float peak = (float)mem_r32(rg(0x800A7B20u));
    if (peak < 1 || peak > 32767) peak = 768;
    float level = 0;
    // The guest adds noise to the live light at 0x627f4. Use the clean
    // charge until switch-off, then follow the fading light itself.
    if (lamp && (mem_r32(ps + 0x3c) & 0x1000u))
        level = (float)(int16_t)mem_r16(ps + 0x46);
    uint32_t p = head;
    for (uint32_t guard = 0; in_psx_ram(p) && guard < 128 && g_raw_light_count < STAGE6_MAX_LIGHTS - 1u; guard++) {
        uint8_t active_b = mem_r8(p + 0x34u);
        int16_t inten    = (int16_t)mem_r16(p + 0x22u);
        bool is_player_fl = active_b == 1 && lamp_node(p, lamp) && lamp_count < STAGE6_MAX_LIGHTS;
        if (is_player_fl) {
            lamp_nodes[lamp_count++] = p;
            if ((p & 0x1fffffffu) != lamp)
                level = fmaxf(level, (float)inten);
        }
        if (g_trace_lighting && is_player_fl)
            LOGI("beam", "%u %u %u %d %u %u %u", mem_r32(rg(0x800A49C4u)),
                 (unsigned)g_gpu_flip_counter, (unsigned)active_b, (int)inten,
                 (unsigned)(level / peak * 10000.0f + 0.5f),
                 mem_r16(p + 0x2c), mem_r16(p + 0x2e));
        if (active_b && inten > 4 && !is_player_fl) {
            int16_t wx = (int16_t)mem_r16(p + 0x18u);
            int16_t wy = (int16_t)mem_r16(p + 0x1Au);
            int16_t wz = (int16_t)mem_r16(p + 0x1Cu);
            int16_t dx = (int16_t)mem_r16(p + 0x26u);
            int16_t dy = (int16_t)mem_r16(p + 0x28u);
            int16_t dz = (int16_t)mem_r16(p + 0x2Au);
            int16_t lr = (int16_t)mem_r16(p + 0x2Cu);
            int16_t lg = (int16_t)mem_r16(p + 0x2Eu);
            int16_t lb = (int16_t)mem_r16(p + 0x30u);
            uint32_t fl = mem_r32(p + 0x0Cu);

            float cr = (float)(lr < 0 ? 0 : (lr > 255 ? 255 : lr)) / 255.0f;
            float cg = (float)(lg < 0 ? 0 : (lg > 255 ? 255 : lg)) / 255.0f;
            float cb = (float)(lb < 0 ? 0 : (lb > 255 ? 255 : lb)) / 255.0f;
            if (cr + cg + cb > 0.03f) {
                RawWorldLight *rl = &g_raw_lights[g_raw_light_count++];
                rl->wx = (float)wx;
                rl->wy = (float)wy;
                rl->wz = (float)wz;
                rl->r = cr;
                rl->g = cg;
                rl->b = cb;
                float fi = (float)inten;
                rl->radius_world = fmaxf(64.0f, fminf(520.0f, fi * 0.90f));
                rl->intensity = fminf(1.25f, 0.35f + fi / 480.0f);

                float fdx = (float)dx, fdy = (float)dy, fdz = (float)dz;
                float dlen = sqrtf(fdx * fdx + fdy * fdy + fdz * fdz);
                rl->flags = STAGE6_LIGHT_ACTIVE;
                if ((fl & 0x04u) != 0u && dlen > 1.0f) {
                    rl->flags |= STAGE6_LIGHT_SPOT;
                    rl->dx = fdx / dlen;
                    rl->dy = fdy / dlen;
                    rl->dz = fdz / dlen;
                    rl->cos_inner = 0.88f;
                    rl->cos_outer = 0.65f;
                } else {
                    rl->dx = 0.0f; rl->dy = -1.0f; rl->dz = 0.0f;
                    rl->cos_inner = -1.0f;
                    rl->cos_outer = -1.0f;
                }
            }
        }
        p = mem_r32(p);
    }
    lamp_level = fminf(1, fmaxf(0, level / peak));

}

void stage6_sync_camera_lights(void) {
    float charge = g_stage6_force_flashlight ? 1.0f : lamp_level;
    float wscale = detect_world_scale();
    S6.world_to_gte_scale = wscale;

    /* Preserve authentic PS1 deep dark shadows (never clamp shadows to room tint!) */
    S6.ambient_rgb[0] = 0.0f;
    S6.ambient_rgb[1] = 0.0f;
    S6.ambient_rgb[2] = 0.0f;

    /* Subtle dark neutral USM Auriga atmospheric haze */
    S6.fog_rgb[0] = 0.010f;
    S6.fog_rgb[1] = 0.015f;
    S6.fog_rgb[2] = 0.012f;
    S6.fog_start = 480.0f * wscale;
    S6.fog_end   = 3000.0f * wscale;

    S6.light_count = 0;
    S6.has_shadow_caster = false;

    /* Keep a fixed light frustum through the entire warm-up. Offset
     * the source just below the eye to reveal contact and parallax. */
    if (charge > 0) {
        Stage6GpuLight *L = &S6.lights[S6.light_count++];
        memset(L, 0, sizeof *L);
        L->pos[0] = 9.0f * wscale;
        L->pos[1] = 7.0f * wscale;
        L->pos[2] = 1.0f * wscale;
        L->dir[0] = -0.020f;
        L->dir[1] = -0.015f;
        L->dir[2] = 1.0f;
        vec3_norm(L->dir);
        L->radius = STAGE6_LAMP_RANGE * wscale;
        /* Match the cool bias of the native 154/174/181 light. */
        L->color[0] = 0.86f;
        L->color[1] = 0.96f;
        L->color[2] = 1.00f;
        L->intensity = 1.86f * charge;
        L->cos_inner = 0.974f;
        L->cos_outer = 0.825f;
        L->flags = STAGE6_LIGHT_ACTIVE | STAGE6_LIGHT_SPOT | STAGE6_LIGHT_CAST_SHADOW;
        stage6_build_spot_matrix(S6.light_view_proj, L->pos, L->dir,
                                 1.29f, STAGE6_LAMP_NEAR * wscale, L->radius);
        S6.has_shadow_caster = !g_disable_lamp_shadows;
    }

    /* 2. Active scene dynamic lights (emergency beacons, wall lamps, sparks, muzzle flashes)
     * transformed by THIS frame's exact g_camera.view (zero 1-frame camera lag!). */
    if (g_camera.view_valid) {
        for (uint32_t i = 0; i < g_raw_light_count && S6.light_count < STAGE6_MAX_LIGHTS; i++) {
            const RawWorldLight *rl = &g_raw_lights[i];
            float cx = g_camera.view[0][0] * rl->wx + g_camera.view[0][1] * rl->wy +
                       g_camera.view[0][2] * rl->wz + g_camera.view[0][3];
            float cy = g_camera.view[1][0] * rl->wx + g_camera.view[1][1] * rl->wy +
                       g_camera.view[1][2] * rl->wz + g_camera.view[1][3];
            float cz = g_camera.view[2][0] * rl->wx + g_camera.view[2][1] * rl->wy +
                       g_camera.view[2][2] * rl->wz + g_camera.view[2][3];
            float rad = rl->radius_world * wscale;
            /* Cull lights completely behind or far outside camera reach */
            if (cz < -rad || cz > 3000.0f * wscale + rad)
                continue;
            Stage6GpuLight *L = &S6.lights[S6.light_count++];
            memset(L, 0, sizeof *L);
            L->pos[0] = cx;
            L->pos[1] = cy;
            L->pos[2] = cz;
            L->radius = rad;
            L->color[0] = rl->r;
            L->color[1] = rl->g;
            L->color[2] = rl->b;
            L->intensity = rl->intensity;
            L->cos_inner = rl->cos_inner;
            L->cos_outer = rl->cos_outer;
            L->flags = rl->flags;
            if ((rl->flags & STAGE6_LIGHT_SPOT) != 0u) {
                L->dir[0] = g_camera.view[0][0] * rl->dx + g_camera.view[0][1] * rl->dy + g_camera.view[0][2] * rl->dz;
                L->dir[1] = g_camera.view[1][0] * rl->dx + g_camera.view[1][1] * rl->dy + g_camera.view[1][2] * rl->dz;
                L->dir[2] = g_camera.view[2][0] * rl->dx + g_camera.view[2][1] * rl->dy + g_camera.view[2][2] * rl->dz;
                vec3_norm(L->dir);
            } else {
                L->dir[0] = 0.0f; L->dir[1] = -1.0f; L->dir[2] = 0.0f;
            }
        }
    }

    if (g_trace_lighting)
        LOGI("light", "%u %u %u %u %u", (unsigned)g_gpu_flip_counter,
             (unsigned)(charge * 10000.0f + 0.5f), S6.light_count, (unsigned)S6.has_shadow_caster,
             (unsigned)wscale);
    static int s6_log_n = 0;
    if (g_trace_lighting && s6_log_n < 8 && g_camera.view_valid) {
        LOGI("stage6_cam", "f=%d wscale=%.1f fl=%d lights=%u shadow=%d R0=(%.2f,%.2f,%.2f)",
             s6_log_n++, wscale, (int)(charge > 0), S6.light_count, (int)S6.has_shadow_caster,
             g_camera.view[0][0], g_camera.view[0][1], g_camera.view[0][2]);
    }
}

const Stage6FrameState *stage6_get_frame(void) {
    return &S6;
}
