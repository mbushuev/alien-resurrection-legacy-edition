/*
 * Stage 6: Modern Per-Pixel Lighting & 2048x2048 Reverse-Z Flashlight Shadow Map Manager.
 */
#include "../render/stage6_gpu.h"
#include "ar_particles.h"
#include "ar_render_adapter.h"
#include "../render/light_cell.h"
#include <stdlib.h>
#include "ar_section_scene.h"
#include "../runtime/camera.h"
#include "../runtime/auriga.h"
#include "../runtime/psx.h"

#include <math.h>
#include <string.h>

_Static_assert(sizeof(Stage6VertUniform) == 192, "light projection layout");
_Static_assert(sizeof(Stage6FragUniform) == 176, "light parameter layout");
_Static_assert(sizeof(Stage6GpuLight) == 64, "light storage stride");

bool g_modern_lighting = false;
bool g_contrast_lighting = false;
bool g_lens_flares = false;
bool g_trace_lighting = false;
bool g_stage6_force_flashlight = false;
bool g_disable_lamp_shadows = false;
bool g_disable_room_relight = false;
bool g_disable_room_masks = false;
bool g_disable_room_shadows = false;
bool g_disable_light_bounce = false;
bool g_disable_light_specular = false;
unsigned g_disable_dynamic_rear = 0;
bool g_disable_path_rear = false;
bool g_test_pt_phase = false, g_test_shadow_phase = false;
bool g_disable_traced_reflections = false;
bool g_disable_reflections = false, g_color_grading = true, g_ray_tracing = false, g_path_tracing = false;
bool g_dynamic_shadows = true, g_path_shadows = false;

typedef struct {
    float pos[3], span[3], color[3];
    float radius_world, intensity;
    uint32_t mask;
    bool segment;
} RawWorldLight;

static RawWorldLight g_raw_lights[STAGE6_MAX_LIGHTS];
static uint32_t g_raw_light_count = 0;
/* Display-only response to the accepted switch. The native envelope
 * takes 64 fields to charge and a detached bulb can linger for 128.
 * Advance once per flip, even if several light lists are traversed. */
static float lamp_level;
static uint64_t lamp_flip;
static bool lamp_ready;

static void lamp_response(bool on, float raw) {
    uint64_t dt = g_gpu_flip_counter - lamp_flip;
    lamp_flip = g_gpu_flip_counter;
    if (!lamp_ready || dt > 16) {
        lamp_ready = true;
        lamp_level = on ? fminf(1, raw*6.0f) : 0;
    } else if (on) {
        lamp_level = fminf(1, lamp_level + (float)dt/10.0f);
    } else {
        lamp_level = fmaxf(0, lamp_level - (float)dt/6.0f);
    }
}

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

bool stage6_is_lamp(uint32_t p) {
    uint32_t addr = p & 0x1fffffffu;
    return addr >= 0x10000 && addr <= 0x1fffc8 && lamp_node(p, lamp_pointer());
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

// The guest stores parents before children. Fold only complete subtrees
// with identical masks. The fragment walk has a 48-step limit, so leave
// unfamiliar layouts and taller trees untouched.
static void fold_light_cells(uint32_t count) {
    uint8_t height[STAGE6_MAX_CELLS];
    for (uint32_t i=count;i-->0;) {
        if ((S6.cells[i][0]&65535u)==3u) {
            height[i]=1;
            continue;
        }
        uint32_t left=S6.cells[i][1]&65535u, right=S6.cells[i][1]>>16;
        if (left<=i || right<=i || left>=count || right>=count) return;
        uint8_t h=height[left]>height[right] ? height[left] : height[right];
        if (h>=48) return;
        height[i]=h+1;
    }
    for (uint32_t i=count;i-->0;) {
        if (height[i]==1) continue;
        uint32_t left=S6.cells[i][1]&65535u, right=S6.cells[i][1]>>16;
        if (height[left]==1 && height[right]==1 && S6.cells[left][1]==S6.cells[right][1]) {
            S6.cells[i][0]=3;
            S6.cells[i][1]=S6.cells[left][1];
            height[i]=1;
        }
    }
    if (height[0]==1) S6.cell_count=1;
}

/* ALIEN_8001D544 partitions level space with 20-byte nodes. Internal
 * nodes split one axis. A leaf (axis 3) stores the bitset of emitters
 * accepted by the guest this tick, before any camera-space shading. */
static void snapshot_light_cells(void) {
    S6.cell_count = 0;
    if (g_region != REGION_USA || !g_raw_light_count || g_disable_room_relight || g_disable_room_masks) return;
    uint32_t level = mem_r32(0x800A4758u) & 0x1fffffffu;
    if (level < 0x10000 || level > 0x1fffc0) return;
    uint32_t base = mem_r32(level + 36) & 0x1fffffffu;
    uint32_t count = mem_r16(level + 46);
    if (!count || count > STAGE6_MAX_CELLS || base < 0x10000 ||
        base > 0x200000 - 20 * count || (base & 3)) return;

    uint32_t active = 0;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t p = base + 20 * i;
        uint32_t split = mem_r32(p);
        uint32_t axis = split & 0xffffu;
        if (axis > 3) return;
        S6.cells[i][0] = split;
        S6.cells[i][1] = mem_r32(p + (axis == 3 ? 12 : 4));
        if (axis == 3) active |= S6.cells[i][1];
    }
    S6.cell_count = count;
    if (g_ray_tracing) fold_light_cells(count);
    if (g_trace_lighting)
        LOGI("cells", "%u %u %08x", (unsigned)g_gpu_flip_counter, count, active);
}

static uint32_t light_bit(uint32_t p) {
    /* USA pool of 56-byte light nodes. Guard against other layouts. */
    uint32_t offset = (p & 0x1fffffffu) - 0xB8AC8u;
    return g_region == REGION_USA && offset < 32u * 56u && offset % 56u == 0
        ? 1u << (offset / 56u) : 0;
}

/* Attached effects can strobe by toggling radius and RGB independently.
 * Filter their controls once per guest update. Keep the influence volume
 * while a light dips briefly, so a flicker cannot cut a plane across a wall. */
typedef struct {
    uint32_t owner, kind, frame;
    uint16_t pos[3], rgb[3], radius;
    float reach, color[3], output[3], prior[4], pair[4];
} LightPulse;

static LightPulse pulses[32];
static uint16_t pulse_section;
static EffectHistory fx_history;
static int enable_fx=-1, audit_fx;
static SectionLampHistory projectors;

void stage6_reset_history(void) {
    projectors=(SectionLampHistory){0};
    fx_history.count=0;
    memset(pulses, 0, sizeof pulses);
    pulse_section = mem_r16(rg(0x800A4612u));
    lamp_ready = false;
    ++S6.epoch;
}

static LightPulse *pulse_for(uint32_t p) {
    uint32_t offset = (p & 0x1fffffffu) - 0xB8AC8u;
    if (g_region != REGION_USA || offset >= 32u*56u || offset % 56u) return NULL;
    return &pulses[offset / 56u];
}

static bool same_node(const LightPulse *e, uint32_t p) {
    if (!e->owner || e->owner != mem_r32(p + 0x10) || e->kind != mem_r32(p + 8)) return false;
    for (int j = 0; j < 3; j++)
        if (e->pos[j] != mem_r16(p + 0x18 + 2*j)) return false;
    return true;
}

// Reject alternating frames on attached lamps before vertex and
// per-pixel lighting. A new light starts without any stale history.
static float filtered_pulse(LightPulse *e, int i, float sample, bool reset) {
    float pair = reset ? sample : 0.5f * (sample + e->prior[i]);
    float result = reset ? sample : 0.5f * (pair + e->pair[i]);
    e->prior[i] = sample;
    e->pair[i] = pair;
    return result;
}

uint16_t stage6_traversal_radius(uint32_t p, uint16_t raw) {
    if (pulse_section != mem_r16(rg(0x800A4612u))) stage6_reset_history();
    LightPulse *e = pulse_for(p);
    if (!e) return raw;
    uint32_t flags = mem_r32(p + 0x0c);
    // The owner-following effects in the USA levels have flag 2. Bit 4
    // controls detachment/decay. Never extend a detached flash or beam.
    if (!g_modern_lighting || !raw || raw > 32767 || !mem_r8(p + 0x34) ||
        !mem_r32(p + 0x10) || (flags & 6u) != 2u || mem_r32(p + 8) > 1) {
        e->owner = 0;
        return raw;
    }
    uint32_t frame = (uint32_t)g_gpu_flip_counter;
    // Attachment motion is not a new emitter. Keep its continuous
    // envelope, but still identify the scratch copy by exact position.
    bool reset = e->owner != mem_r32(p+0x10) || e->kind != mem_r32(p+8) ||
                 frame - e->frame > 1u;
    for (int j=0; j<3; j++) {
        uint16_t pos = mem_r16(p+0x18+2*j);
        int delta = (int16_t)(pos-e->pos[j]);
        if (delta < -48 || delta > 48 || (frame == e->frame && delta)) reset = true;
        e->pos[j] = pos;
    }
    if (!reset && frame == e->frame) return e->radius;
    e->owner = mem_r32(p+0x10);
    e->kind = mem_r32(p+8);
    if (reset) e->reach = raw;
    // A fast rise and a slower release retain natural changes. Attenuate
    // colour as well so an intentionally dark interval really goes dark.
    float relative = fminf(1, raw / e->reach);
    e->reach += (raw - e->reach) * (raw > e->reach ? 0.24f : 0.045f);
    e->radius = (uint16_t)(filtered_pulse(e, 3, e->reach, reset) + 0.5f);
    for (int j = 0; j < 3; j++) {
        float target = fmaxf(0,(int16_t)mem_r16(p + 0x2c + 2*j)) * relative;
        if (reset) e->color[j] = target;
        else e->color[j] += (target - e->color[j]) * (target > e->color[j] ? 0.19f : 0.085f);
        e->output[j] = filtered_pulse(e, j, e->color[j], reset);
        e->rgb[j] = (uint16_t)(e->output[j] + 0.5f);
    }
    e->frame = frame;
    if (g_trace_lighting)
        LOGI("pulse", "%u %08x %u %u %u %u %u %u %u %u", frame, light_bit(p), raw, e->radius,
             mem_r16(p+0x2c),mem_r16(p+0x2e),mem_r16(p+0x30),e->rgb[0],e->rgb[1],e->rgb[2]);
    return e->radius;
}

// The native vertex path shades a scratch copy, never the light pool.
bool stage6_vertex_light(uint32_t p, uint16_t out[4]) {
    if (g_region != REGION_USA || !g_modern_lighting || p != 0x1F800068u) return false;
    for (int i = 0; i < 32; ++i) {
        const LightPulse *e = &pulses[i];
        if (e->frame == (uint32_t)g_gpu_flip_counter && same_node(e,p)) {
            out[0] = e->radius;
            memcpy(out+1,e->rgb,sizeof e->rgb);
            return true;
        }
    }
    return false;
}

void stage6_extract_frame_lights(void) {
    // Rooms with baked panels may have no dynamic lights to traverse.
    if (pulse_section != mem_r16(rg(0x800A4612u))) stage6_reset_history();
    uint32_t head   = mem_r32(rg(0x800A45E8u));
    g_raw_light_count = 0;
    uint32_t lamp = lamp_pointer();
    uint32_t ps = mem_r32(rg(0x800A49ECu)) & 0x1fffffffu;
    float peak = (float)mem_r32(rg(0x800A7B20u));
    if (peak < 1 || peak > 32767) peak = 768;
    float level = 0;
    bool on = lamp && (mem_r32(ps + 0x3c) & 0x1000u);
    if (on)
        level = (float)(int16_t)mem_r16(ps + 0x46);
    uint32_t p = head;
    for (uint32_t guard = 0; in_psx_ram(p) && guard < 128 && g_raw_light_count < STAGE6_MAX_LIGHTS - 1u; guard++) {
        uint8_t active_b = mem_r8(p + 0x34u);
        int16_t inten    = (int16_t)mem_r16(p + 0x22u);
        bool is_player_fl = active_b && lamp_node(p, lamp);
        if (is_player_fl) {
            if ((p & 0x1fffffffu) != lamp)
                level = fmaxf(level, (float)inten);
        }
        if (g_trace_lighting && is_player_fl)
            LOGI("beam", "%u %u %u %d %u %u %u", mem_r32(rg(0x800A49C4u)),
                 (unsigned)g_gpu_flip_counter, (unsigned)active_b, (int)inten,
                 (unsigned)(level / peak * 10000.0f + 0.5f),
                 mem_r16(p + 0x2c), mem_r16(p + 0x2e));
        uint32_t kind = mem_r32(p + 8);
        if (active_b && inten > 0 && !is_player_fl && kind <= 1) {
            LightPulse *e = pulse_for(p);
            bool filtered = e && e->frame == (uint32_t)g_gpu_flip_counter && same_node(e,p);
            if (filtered) inten = (int16_t)e->radius;
            RawWorldLight *rl = &g_raw_lights[g_raw_light_count];
            float peak_rgb = 0;
            for (int j = 0; j < 3; ++j) {
                unsigned k = 2u * j;
                rl->pos[j] = (float)(int16_t)mem_r16(p + 0x18 + k);
                rl->span[j] = kind == 1 ? (float)(int16_t)mem_r16(p + 0x26 + k) : 0;
                // Overbright emergency colors exceed 255. Preserve their hue.
                float rgb = filtered ? e->output[j] : (float)(int16_t)mem_r16(p + 0x2c + k);
                rl->color[j] = fmaxf(0, rgb / 255.0f);
                peak_rgb = fmaxf(peak_rgb, rl->color[j]);
            }
            if (peak_rgb > 0) {
                float norm = 1.0f / fmaxf(1, peak_rgb);
                for (int j = 0; j < 3; ++j) rl->color[j] *= norm;
                // +0x22 bounds the influence volume. +0x0c bit 2 governs
                // owner decay, not a cone. Type 1 spans two endpoints.
                rl->radius_world = (float)inten;
                rl->intensity = fminf(1.35f, (float)inten / (inten + 96.0f) * fmaxf(1, peak_rgb));
                rl->mask = light_bit(p);
                rl->segment = kind == 1 && mem_r32(p + 0x14) > 0;
                ++g_raw_light_count;
            }
        }
        p = mem_r32(p);
    }
    snapshot_light_cells();
    if (auriga_shot) on=auriga_lamp_on();
    lamp_response(on, fminf(1, fmaxf(0, level / peak)));
}

/* World axes in scaled lighting units. Keep the non-square pixel
 * correction in this matrix for culling, rasterization and lookups. */
static void shadow_axes(void) {
    float (*axis)[4] = S6.cube_axis;
    if (g_contrast_lighting && g_camera.view_valid && !g_disable_room_relight) {
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k)
                axis[j][k] = S6.view_to_world[j][k] * S6.world_to_gte_scale;
        return;
    }
    memset(axis, 0, sizeof S6.cube_axis);
    for (int i = 0; i < 3; i++) axis[i][i] = 1;
}

void stage6_build_cube_face(float out[16], const Stage6GpuLight *l, uint32_t face) {
    float dir[3] = {0};
    dir[face / 2] = (face & 1) ? -1.0f : 1.0f;
    float eye[3];
    for (int j = 0; j < 3; ++j) eye[j] = vec3_dot(S6.cube_axis[j], l->pos);
    float m[16];
    stage6_build_spot_matrix(m, eye, dir, 1.570796327f, l->radius / 512.0f, l->radius);
    for (int col = 0; col < 3; ++col)
        for (int row = 0; row < 4; ++row)
            out[4*col+row] = m[row]   * S6.cube_axis[0][col]
                           + m[row+4] * S6.cube_axis[1][col]
                           + m[row+8] * S6.cube_axis[2][col];
    memcpy(out+12, m+12, 4*sizeof(float));
}

// Budget cubemaps for the strongest nearby point sources. Tubes
// have no single centre of projection. Leave those on the BSP path.
static void select_room_shadows(void) {
    static uint32_t previous[STAGE6_ROOM_SHADOWS];
    float ranked[STAGE6_ROOM_SHADOWS] = {0};
    S6.room_count = 0;
    uint32_t budget = g_contrast_lighting ? STAGE6_ROOM_SHADOWS : 2u;
    shadow_axes();
    if (!g_dynamic_shadows || g_disable_room_shadows) return;
    for (uint32_t i = 0; i < S6.light_count; i++) {
        Stage6GpuLight *l = &S6.lights[i];
        if (l->flags & (STAGE6_LIGHT_SPOT | STAGE6_LIGHT_SEGMENT)) continue;
        if (l->radius < 24.0f * S6.world_to_gte_scale) continue;
        if (g_contrast_lighting && l->pos[2] + l->radius < 2 * S6.world_to_gte_scale) continue;
        float range = l->radius * l->radius;
        float p[3] = {l->pos[0], l->pos[1], l->pos[2]};
        if (g_contrast_lighting) {
            p[1] *= S6.metric_y;
            p[2] -= S6.eye_z;
        }
        float d2 = vec3_dot(p, p);
        if (d2 > 6.25f * range) continue;
        float peak = fmaxf(l->color[0], fmaxf(l->color[1], l->color[2]));
        float score = peak * l->intensity * range / (range + d2);
        // A brief flash must not displace a fixture with a stable cube map.
        if (l->flags&STAGE6_LIGHT_EFFECT) score*=0.001f;
        // Keep close ties from alternating on every small camera motion.
        for (uint32_t j = 0; j < STAGE6_ROOM_SHADOWS; ++j)
            if (l->mask && previous[j] == l->mask) score *= 1.15f;
        uint32_t slot = 0;
        while (slot < budget && ranked[slot] >= score) ++slot;
        if (slot == budget) continue;
        for (uint32_t j = budget - 1; j > slot; --j) {
            ranked[j] = ranked[j-1];
            S6.room_index[j] = S6.room_index[j-1];
        }
        ranked[slot] = score;
        S6.room_index[slot] = i;
        if (S6.room_count < budget) S6.room_count++;
    }
    memset(previous, 0, sizeof previous);
    for (uint32_t j = 0; j < S6.room_count; ++j) {
        Stage6GpuLight *l = &S6.lights[S6.room_index[j]];
        l->shadow_slot = j + 1;
        previous[j] = l->mask;
        if (g_trace_lighting)
            LOGI("cube", "%u %u %08x", (unsigned)g_gpu_flip_counter, j, l->mask);
    }
}

/* The game packs pixel aspect into the view (typically 8, 6.4, 8).
 * A transpose divided by a single squared scale introduces a position
 * error proportional to distance from the level origin. Use the actual
 * inverse, including any Q12 rounding of the basis. */
static bool camera_inverse(const float m[3][4], float scale) {
    float cof[3][3];
    for (int i = 0; i < 3; i++)
        vec3_cross(cof[i], m[(i+1)%3], m[(i+2)%3]);
    float det = vec3_dot(m[0], cof[0]);
    if (fabsf(det) < 0.001f) return false;
    for (int j = 0; j < 3; j++) {
        float *row = S6.view_to_world[j];
        row[3] = 0;
        for (int k = 0; k < 3; k++) {
            row[k] = cof[k][j] / det;
            row[3] -= row[k] * m[k][3];
        }
    }
    float y = sqrtf(vec3_dot(m[1], m[1]));
    if (y > 0.65f*scale && y < 1.25f*scale) S6.metric_y = scale/y;
    /* Same +256 forward offset as observe_eye in gte.c. The projection
     * origin moves on an arc during a turn. Use the actual pivot for
     * highlights without moving geometry or the light's shadow frustum. */
    if (g_region == REGION_USA && !g_camera.flyby) S6.eye_z = 256.0f;
    return true;
}

static LightRooms light_rooms;

uint32_t stage6_connected_rooms(void) {
    return light_rooms.reachable;
}

float stage6_panel_aperture(const float p[3]) {
    return section_panel_aperture(&light_rooms,p);
}

float stage6_panel_priority(const float p[3]) {
    return section_panel_priority(&light_rooms,p);
}

bool stage6_light_reachable(const float p[3]) {
    return section_light_reachable(&light_rooms,p);
}

// The guest can represent a pulsing fixture by a stack of lights with
// identical centres and different radii. Its interpolated vertex colour
// already includes the stack. Budget the extra per-pixel energy once,
// retaining each radius, colour, BSP bit and visibility test.
static void balance_emitters(void) {
    for (unsigned i=0;i<S6.light_count;i++) {
        Stage6GpuLight *l=&S6.lights[i];
        if (l->flags & (STAGE6_LIGHT_SPOT|STAGE6_LIGHT_SEGMENT)) continue;
        unsigned copies=0;
        for (unsigned j=0;j<S6.light_count;j++) {
            const Stage6GpuLight *v=&S6.lights[j];
            if (v->flags & (STAGE6_LIGHT_SPOT|STAGE6_LIGHT_SEGMENT)) continue;
            if (l->pos[0]==v->pos[0] && l->pos[1]==v->pos[1] && l->pos[2]==v->pos[2]) ++copies;
        }
        if (copies>1) l->intensity/=1.0f+1.35f*(copies-1);
    }
}

// Anchor the mount to the actor. Looking down should rotate the axis,
// not swing the housing through the floor. In the crawl stance the eye
// is only about 25 units above the floor, versus 96 standing.
static void shoulder_lens(float pos[3], float scale) {
    if (g_region!=REGION_USA || g_camera.flyby) return;
    unsigned obj=mem_r32(0x800a49e8u)&0x1fffffffu;
    if (obj<0x10000 || obj>0x1ffe00) return;
    float base[3], right[3], delta[3];
    for (int j=0;j<3;j++) {
        const float *row=S6.view_to_world[j];
        base[j]=(float)(int32_t)mem_r32(obj+0x30+4*j)/4096;
        delta[j]=row[3]+S6.eye_z*row[2]-base[j];
        right[j]=row[0];
    }
    if (delta[1]<12 || delta[1]>128 || delta[0]*delta[0]+delta[2]*delta[2]>24*24) return;
    right[1]=0;
    if (vec3_dot(right,right)<1e-8f) return;
    vec3_norm(right);
    float h=fminf(1,delta[1]/84.0f);
    // Retain a little of the camera's lateral motion. Clamp the offset
    // inside the collision radius. Express the resulting single lens
    // position in the common basis used by shadow maps and world rays.
    float mount[3];
    for (int j=0;j<3;j++) mount[j]=(16.0f+6.0f*h)*right[j]-0.75f*delta[j];
    mount[1]=-21.0f*h;
    for (int j=0;j<3;j++)
        pos[j]=vec3_dot(g_camera.view[j],mount)+(j==2 ? S6.eye_z : 0);
    if (g_trace_lighting)
        LOGI("lens","%u %.3f %.3f %.3f %.3f %.3f %.3f",(unsigned)g_gpu_flip_counter,
             base[0]+delta[0]+mount[0],base[1]+delta[1]+mount[1],base[2]+delta[2]+mount[2],
             pos[0]/scale,pos[1]/scale,pos[2]/scale);
}


// Extra practicals live in section space. Append before visibility and
// shadow selection, preserving the indices and masks of the guest emitters.
static void practical(float x,float y,float z,float radius,
                      float r,float g,float b,float power) {
    float p[3]={x,y,z};
    if(power<.002f || S6.light_count>=STAGE6_MAX_LIGHTS || !stage6_light_reachable(p))return;
    Stage6GpuLight *light=&S6.lights[S6.light_count++];
    memset(light,0,sizeof *light);
    for(int j=0;j<3;j++)
        light->pos[j]=vec3_dot(g_camera.view[j],p)+g_camera.view[j][3];
    light->radius=radius*S6.world_to_gte_scale;
    light->intensity=power*2.1f;
    light->color[0]=r;light->color[1]=g;light->color[2]=b;
    light->flags=STAGE6_LIGHT_ACTIVE;
}

// An isolated lighting study. The campaign route never calls this.
bool ar_rig_emitter(float centre[3]) {
    if (!auriga_shot || !auriga_study || auriga_reference) return false;
    float a=auriga_ticks*(6.2831853f/565.f);
    float r=152.f+45.f*sinf(a*.78f);
    centre[0]=5380+r*cosf(a);
    centre[1]=1465+49*sinf(.74f*a);
    centre[2]=4300+r*sinf(a);
    return true;
}

static void study_lamp(void) {
    float p[3];
    if (ar_rig_emitter(p)) practical(p[0],p[1],p[2],462,.98f,.94f,.85f,.87f);
}

// Reserve the head of the SSBO for game lights. Never evict a lamp or
// allocate a separate cube map or visibility pass for every line.
static bool light_smoke;
// Dynamic ribbon geometry and first-person flashes are not in the
// sprite allocator. Only accept known additive effects, never HUD art.
void ar_particle_triangle(EffectLights *fx,unsigned page,unsigned palette,
                          const float *a,const float *b,const float *c,unsigned brightness) {
    page&=511;
    bool muzzle=page==0x3f && palette==0x7bfc;
    bool laser=page==0x2d && palette==0x7afc;
    if ((!muzzle && !laser) || brightness<8 || a[2]<=0 || b[2]<=0 || c[2]<=0) return;
    float dz=fmaxf(a[2],fmaxf(b[2],c[2]))-fminf(a[2],fminf(b[2],c[2]));
    if (laser && dz<.5f) return; // flat sight and idle muzzle use this page too
    const float *v[3]={a,b,c};
    float p[3][3];
    for (int i=0;i<3;i++)
        for (int k=0;k<3;k++) {
            const float *row=S6.view_to_world[k];
            p[i][k]=vec3_dot(row,v[i])+row[3];
        }
    float gain=fminf(1,brightness/96.f);
    if (muzzle) {
        float centre[3],tint[3]={1,.68f,.32f};
        for (int k=0;k<3;k++) centre[k]=(p[0][k]+p[1][k]+p[2][k])/3;
        if (fx_distance2(centre,fx->eye)<180*180)
            fx_add(fx,FX_MUZZLE,centre,tint,365,.48f*gain);
        return;
    }
    // The short edge crosses the beam. Submit its midpoint and the
    // opposite vertex. The complementary triangle shares both caps.
    int j=0;
    for (int i=1;i<3;i++)
        if (fx_distance2(p[i],p[(i+1)%3])<fx_distance2(p[j],p[(j+1)%3])) j=i;
    float centre[3],tint[3]={1,.075f,.038f};
    for (int k=0;k<3;k++) centre[k]=(p[j][k]+p[(j+1)%3][k])*.5f;
    float *end=p[(j+2)%3];
    if (fx_distance2(centre,end)>240*240) return;
    fx_sample(fx,FX_LASER,centre,tint,165,.21f*gain,end);
}

static void collect_effect_lights(ParticleGeometry geometry) {
    EffectLights fx={0};
    for (int k=0;k<3;k++) fx.eye[k]=S6.view_to_world[k][3]+S6.eye_z*S6.view_to_world[k][2];
    if (geometry) geometry(&fx);
    fx_sprites(&fx,g_ram);
    fx_lines(&fx,g_ram);
    for (unsigned i=0;i<fx.count;i++) {
        EffectLight *f=&fx.group[i];
        bool strip=fx_linear(f->kind);
        if (!stage6_light_reachable(f->pos) &&
            !(strip && (stage6_light_reachable(f->a) || stage6_light_reachable(f->b)))) {
            f->peak=0;
            continue;
        }
        // Existing pulses can supply part of a point source. Never
        // subtract an unrelated fixture from an entire beam or jet.
        if (strip || f->kind==FX_MUZZLE) continue;
        float power=fx_power(f),missing=power;
        for (unsigned j=0;j<g_raw_light_count;j++) {
            const RawWorldLight *raw=g_raw_lights+j;
            float d=fx_distance2(f->pos,raw->pos);
            if (!raw->segment && d<96*96)
                missing=fminf(missing,power-raw->intensity*(1-d/(96*96)));
        }
        f->peak=f->weight=missing<.002f ? 0 : missing;
    }
    fx_select(&fx,&fx_history,STAGE6_MAX_LIGHTS-S6.light_count);
    if (audit_fx && fx.samples)
        LOGI("cluster","%u %u %u %u",(unsigned)g_gpu_flip_counter,fx.samples,fx.count,fx_history.count);
    for (unsigned i=0;i<fx_history.count;i++) {
        const EffectLight *f=&fx_history.active[i];
        bool strip=fx_linear(f->kind) && fx_distance2(f->a,f->b)>1;
        const float *start=strip ? f->a : f->pos;
        Stage6GpuLight *l=S6.lights+S6.light_count++;
        memset(l,0,sizeof *l);
        float span[3];
        for (int k=0;k<3;k++) span[k]=f->b[k]-f->a[k];
        for (int k=0;k<3;k++) {
            l->pos[k]=vec3_dot(g_camera.view[k],start)+g_camera.view[k][3];
            if (strip) l->dir[k]=vec3_dot(g_camera.view[k],span);
        }
        memcpy(l->color,f->rgb,sizeof f->rgb);
        l->radius=f->radius*S6.world_to_gte_scale;
        l->intensity=f->peak;
        l->flags=STAGE6_LIGHT_ACTIVE|STAGE6_LIGHT_EFFECT;
        if (strip) l->flags|=STAGE6_LIGHT_SEGMENT;
        if (f->kind==FX_MUZZLE) l->flags|=STAGE6_LIGHT_MUZZLE;
        if (audit_fx) LOGI("fx","%u %u %.1f %.1f %.1f %.2f %.2f %.2f",
            (unsigned)g_gpu_flip_counter,f->kind,start[0],start[1],start[2],
            f->radius,l->intensity,strip ? sqrtf(vec3_dot(span,span)) : 0.f);
    }
}

// One inexpensive, bounded single-scatter estimate for the original
// additive smoke atlas. Use the same position and lamp cone for BVH
// billboards and raster vertices, without modifying the particle pool.
static uint32_t light_particle(const RebornLitParticle *particle);
uint32_t stage6_smoke_rgb(unsigned page,unsigned clut,const float pos[3],
                          uint32_t rgb,bool world) {
    if (!light_smoke || !rgb || !fx_smoke(page,clut)) return rgb;
    return light_particle(&(RebornLitParticle){{pos[0],pos[1],pos[2]},rgb,world});
}

static uint32_t light_particle(const RebornLitParticle *particle) {
    const float *pos=particle->pos;
    uint32_t rgb=particle->rgb;
    bool world=particle->world;
    float p[3],probe[3][3],sum[3]={0};
    for (int j=0;j<3;j++) {
        const float *row=S6.view_to_world[j];
        probe[0][j]=world ? pos[j] : vec3_dot(row,pos)+row[3];
        p[j]=world ? vec3_dot(g_camera.view[j],pos)+g_camera.view[j][3] : pos[j];
        probe[2][j]=probe[1][j]=probe[0][j];
    }
    if (!stage6_light_reachable(probe[0])) return rgb;
    uint32_t mask=~0u;
    light_cell_mask(S6.cells,S6.cell_count,probe,&mask);
    for (unsigned i=0;i<S6.light_count;i++) {
        const Stage6GpuLight *l=S6.lights+i;
        if (l->mask && !(l->mask&mask)) continue;
        float v[3],axis[3];
        for (int j=0;j<3;j++) {
            float m=j==1 ? S6.metric_y : 1;
            v[j]=(p[j]-l->pos[j])*m;
            axis[j]=l->dir[j]*m;
        }
        if (l->flags&STAGE6_LIGHT_RECESS) continue;
        if (l->flags&STAGE6_LIGHT_SEGMENT) {
            float t=fminf(1,fmaxf(0,vec3_dot(axis,v)/fmaxf(.001f,vec3_dot(axis,axis))));
            for (int j=0;j<3;j++) v[j]-=axis[j]*t;
        }
        float d2=vec3_dot(v,v),q=d2/(l->radius*l->radius);
        if (!(q<1)) continue;
        float gain=l->intensity*(1-q)*(1-q)/(1+2*q);
        if (l->flags&STAGE6_LIGHT_SPOT) {
            float c=vec3_dot(v,axis)/sqrtf(fmaxf(.001f,d2*vec3_dot(axis,axis)));
            float t=fminf(1,fmaxf(0,(c-l->cos_outer)/(l->cos_inner-l->cos_outer)));
            gain*=t*t*(3-2*t);
        }
        for (int j=0;j<3;j++) sum[j]+=gain*l->color[j];
    }
    uint32_t result=0;
    for (int j=0;j<3;j++) {
        float base=(rgb>>(8*j))&255;
        result|=(uint32_t)fminf(255,.5f+base*(1+.34f*sum[j]/(1+sum[j])))<<(8*j);
    }
    return result;
}

// Reconstruct only the missing direct term. Prefer live guest lamps
// (including tube endpoints) and leave the beam and effects in their slots.
static void collect_recessed_lamps(void) {
    // The final twelve bits of mask.z carry four 3-bit coverage counts
    // instead of binary flags. Never steal a bit from a native light.
    if (S6.light_count>50) return;
    SectionLamp lamps[STAGE6_ROOM_SHADOWS];
    float eye[3];
    for (int j=0;j<3;j++) eye[j]=S6.view_to_world[j][3]+S6.eye_z*S6.view_to_world[j][2];
    _Static_assert(STAGE6_ROOM_SHADOWS==SECTION_PROJECTORS,"visibility mask budget");
    unsigned count=section_projectors(g_ram,&light_rooms,eye,lamps,&projectors,g_gpu_flip_counter);
    for (unsigned i=0;i<count && S6.light_count<STAGE6_MAX_LIGHTS;i++) {
        SectionLamp *f=lamps+i;
        bool duplicate=false;
        for (unsigned k=0;k<g_raw_light_count;k++) {
            const RawWorldLight *r=g_raw_lights+k;
            float v[3];
            for (int j=0;j<3;j++) v[j]=f->pos[j]-r->pos[j];
            if (r->segment) {
                float t=vec3_dot(v,r->span)/fmaxf(1.f,vec3_dot(r->span,r->span));
                for (int j=0;j<3;j++) v[j]-=r->span[j]*fminf(1.f,fmaxf(0.f,t));
            }
            if (vec3_dot(v,v)<48*48) { duplicate=true; break; }
        }
        if (duplicate) continue;
        Stage6GpuLight l={0};
        for (int j=0;j<3;j++) {
            l.pos[j]=vec3_dot(g_camera.view[j],f->pos)+g_camera.view[j][3];
            l.color[j]=f->color[j];
            l.dir[j]=vec3_dot(g_camera.view[j],f->normal);
        }
        l.radius=f->radius*S6.world_to_gte_scale;
        if (l.pos[2]<-l.radius) continue;
        l.flags=STAGE6_LIGHT_ACTIVE|STAGE6_LIGHT_RECESS;
        // Negative inner cosine marks an area sample group on point
        // emitters. Pass a world-space aperture in the spare cone field.
        l.cos_outer=-f->aperture;
        l.cos_inner=-(float)(i+1);
        l.intensity=f->power;
        S6.lights[S6.light_count++]=l;
        if (g_trace_lighting) LOGI("recess","%u %.1f %.1f %.1f %.3f %.3f %.3f %.3f %.2f",
            (unsigned)g_gpu_flip_counter,f->pos[0],f->pos[1],f->pos[2],l.color[0],l.color[1],l.color[2],l.intensity,f->aperture);
    }
}

void stage6_sync_camera_lights(ParticleGeometry geometry) {
    light_rooms.reachable=0;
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
    S6.metric_y = 1.0f;
    S6.eye_z = 0;
    bool valid = g_camera.view_valid && camera_inverse(g_camera.view, wscale);

    /* Keep a fixed light frustum through the entire warm-up. Offset
     * the source just below the eye to reveal contact and parallax. */
    if (charge > 0) {
        Stage6GpuLight *L = &S6.lights[S6.light_count++];
        memset(L, 0, sizeof *L);
        L->pos[0] = 16.0f * wscale;
        L->pos[1] = 12.0f * wscale;
        L->pos[2] = 2.0f * wscale;
        L->dir[0] = -0.020f;
        L->dir[1] = -0.015f;
        L->dir[2] = 1.0f;
        if (g_contrast_lighting && valid) {
            /* The projection origin is behind the player's head. Place the
             * lens near the shoulder in world units, then aim it back at
             * the sight line. The Y row of the game view contains aspect. */
            L->pos[0] = 22.0f * wscale;
            L->pos[1] = 21.0f * wscale / S6.metric_y;
            L->pos[2] = S6.eye_z;
            shoulder_lens(L->pos, wscale);
            float focus = 580.0f*wscale-L->pos[2];
            L->dir[0] = -L->pos[0] / focus;
            L->dir[1] = -L->pos[1] / focus;
        }
        vec3_norm(L->dir);
        L->radius = STAGE6_LAMP_RANGE * wscale;
        /* Match the cool bias of the native 154/174/181 light. */
        L->color[0] = 0.86f;
        L->color[1] = 0.96f;
        L->color[2] = 1.00f;
        /* A short monotone rise, with immediate response on the first
         * tick. Keep the range and shadow map stable through the fade. */
        L->intensity = 1.46f * (charge * (1.35f - 0.35f*charge));
        L->cos_inner = 0.981f;
        L->cos_outer = g_contrast_lighting ? 0.853f : 0.864f;
        L->flags = STAGE6_LIGHT_ACTIVE | STAGE6_LIGHT_SPOT | STAGE6_LIGHT_CAST_SHADOW;
        stage6_build_spot_matrix(S6.light_view_proj, L->pos, L->dir,
                                 STAGE6_LAMP_FOV, STAGE6_LAMP_NEAR * wscale, L->radius);
        /* Keep the spot flag for beam shading even when no depth map is used. */
        S6.has_shadow_caster = g_dynamic_shadows && !g_disable_lamp_shadows;
    }

    if (valid && !g_disable_room_relight) {
        const float (*m)[4] = g_camera.view;
        // Room connectivity still blocks light behind doors with shadows off.
        if (g_region==REGION_USA && g_contrast_lighting && !g_disable_room_shadows) {
            float eye[3];
            for (int j=0;j<3;j++)
                eye[j]=S6.view_to_world[j][3]+S6.eye_z*S6.view_to_world[j][2];
            section_light_rooms(&light_rooms,g_ram,eye);
            float forward[3];
            for (int j=0;j<3;j++) forward[j]=m[2][j]/wscale;
            section_rank_rooms(&light_rooms,eye,forward);
            if (g_trace_lighting)
                LOGI("rooms","%u %u %08x",(unsigned)g_gpu_flip_counter,light_rooms.count,light_rooms.reachable);
        }
        if (g_trace_lighting) {
            LOGI("basis", "%u %u %.6f %.6f %.6f %.3f %.6f %.6f %.6f %.3f %.6f %.6f %.6f %.3f %.3f %.3f %.3f %.3f",
                 (unsigned)g_gpu_frame_counter, (unsigned)g_gpu_flip_counter,
                 m[0][0],m[0][1],m[0][2],m[0][3],m[1][0],m[1][1],m[1][2],m[1][3],
                 m[2][0],m[2][1],m[2][2],m[2][3],g_camera.pivot[0],g_camera.pivot[1],
                 (float)g_camera.h, wscale);
        }
        for (uint32_t i = 0; i < g_raw_light_count && S6.light_count < STAGE6_MAX_LIGHTS; i++) {
            const RawWorldLight *rl = &g_raw_lights[i];
            if (!stage6_light_reachable(rl->pos)) {
                if (!rl->segment) continue;
                float end[3];
                for (int j=0;j<3;j++) end[j]=rl->pos[j]+rl->span[j];
                if (!stage6_light_reachable(end)) continue;
            }
            Stage6GpuLight *L = &S6.lights[S6.light_count];
            memset(L, 0, sizeof *L);
            for (int j = 0; j < 3; ++j) {
                L->pos[j] = vec3_dot(m[j], rl->pos) + m[j][3];
                L->dir[j] = vec3_dot(m[j], rl->span);
                L->color[j] = rl->color[j];
            }
            float z = L->pos[2], end = z + L->dir[2];
            L->radius = rl->radius_world * wscale;
            // The specular lobe is also evaluated outside diffuse reach.
            float reach=(g_contrast_lighting && !g_disable_reflections ? 2 : 1)*L->radius;
            if (fmaxf(z, end) < -reach || fminf(z, end) > 3000 * wscale + reach)
                continue;
            L->intensity = rl->intensity;
            L->flags = STAGE6_LIGHT_ACTIVE | (rl->segment ? STAGE6_LIGHT_SEGMENT : 0);
            L->mask = rl->mask;
            ++S6.light_count;
            if (g_trace_lighting)
                LOGI("source", "%u %08x %u %.0f %.0f %.0f %.0f %.3f",
                     (unsigned)g_gpu_flip_counter, L->mask, L->flags,
                     L->pos[0], L->pos[1], L->pos[2], L->radius, L->intensity);
        }
    }

    if (valid && auriga_shot && auriga_study && !auriga_reference) study_lamp();
    if (g_contrast_lighting) balance_emitters();
    if (enable_fx<0) {
        enable_fx=getenv("REBORN_NO_PARTICLE_LIGHTING")==NULL;
        audit_fx=getenv("REBORN_LIGHT_AUDIT")!=NULL;
    }
    light_smoke=valid && g_effects.particle_lighting && enable_fx && g_region==REGION_USA && g_contrast_lighting &&
                !auriga_reference && !g_disable_room_relight;
    if (light_smoke) collect_effect_lights(geometry);
    else fx_history.count=0;
    if (g_effects.recessed_grilles && valid && g_region==REGION_USA && g_contrast_lighting &&
        !auriga_reference && !g_disable_room_relight && g_dynamic_shadows && !g_disable_room_shadows)
        collect_recessed_lamps();
    else projectors.count=0;
    select_room_shadows();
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
