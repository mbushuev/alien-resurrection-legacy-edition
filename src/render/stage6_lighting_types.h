/*
 * Alien Resurrection: Reborn — Stage 6 Per-Pixel Lighting, Shadows & VR Types
 *
 * Exact std140 / std430 ABI-matched C99 structs for SDL3 GPU shaders:
 *   - lighting_perpixel.vert / lighting_perpixel.frag
 *   - flashlight_shadow.vert / flashlight_shadow.frag
 *
 */
#pragma once

#include <math.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define STAGE6_MAX_LIGHTS 64u
#define STAGE6_ROOM_SHADOWS 4u
#define STAGE6_FACE_SIZE 384u
#define STAGE6_MAX_CELLS 4096u
#define STAGE6_LIGHT_MUZZLE (1u << 6)
#define STAGE6_LIGHT_RECESS (1u << 5)
#define STAGE6_LIGHT_EFFECT (1u << 4)
#define STAGE6_LIGHT_SEGMENT (1u << 3)

/* Stage6GpuLight flags */
#define STAGE6_LIGHT_ACTIVE      (1u << 0)
#define STAGE6_LIGHT_SPOT        (1u << 1)
#define STAGE6_LIGHT_CAST_SHADOW (1u << 2) /* Player flashlight shadow caster */

/* Stage6FragUniform flags */
#define STAGE6_F_ENABLE_LIGHTING (1u << 0)
#define STAGE6_F_ENABLE_SHADOWS  (1u << 1)
#define STAGE6_F_ENABLE_SPECULAR (1u << 2)
#define STAGE6_F_ENABLE_FOG      (1u << 3)
#define STAGE6_F_REFLECTIONS     (1u << 7)
#define STAGE6_F_CONTRAST        (1u << 6)
#define STAGE6_F_ENABLE_BOUNCE   (1u << 5)
#define STAGE6_F_DITHER_PS1      (1u << 4)
#define STAGE6_F_WATER_PLANE     (1u << 10)
#define STAGE6_F_WATER_TINT      (1u << 11)
#define STAGE6_F_SHAFTS          (1u << 12)
#define STAGE6_F_SHAFTS_HIGH     (1u << 13)
#define STAGE6_F_MATERIALS       (1u << 14)

/* Vertex Uniform Buffer (set = 1, binding = 0) — 192 bytes, std140 */
typedef struct Stage6VertUniform {
    float view_proj[16];       /* +0x00: camera/eye View*Proj (used in VR stereo or 3D pass) */
    float light_view_proj[16]; /* +0x40: flashlight shadow-map View*Proj (Reverse-Z) */
    float vram_size[2];        /* +0x80: native VRAM size (1024, 512) */
    uint32_t use_view_proj;    /* +0x88: 0 = PGXP VRAM projection, 1 = full 3D/VR view_proj */
    float pad;                 /* +0x8C */
    float view_to_world[3][4];
} Stage6VertUniform;

/* Storage Buffer Light Entry (set = 2, binding = 6) — 64 bytes, std430 */
typedef struct Stage6GpuLight {
    float pos[3];          /* +0x00: camera-space position (GTE units) */
    float radius;          /* +0x0C: attenuation radius (GTE units) */
    float color[3];        /* +0x10: linear-ish RGB (0..1+) */
    float intensity;       /* +0x1C: brightness multiplier */
    float dir[3];          /* +0x20: spot axis or unnormalized segment */
    float cos_inner;       /* +0x2C: spotlight inner cone cosine */
    float cos_outer;       /* +0x30: spotlight outer cone cosine */
    uint32_t flags;        /* +0x34: STAGE6_LIGHT_* */
    uint32_t mask;         /* +0x38: bit in guest leaf light set */
    uint32_t shadow_slot;  /* +0x3C: one-based room cubemap, 0 = none */
} Stage6GpuLight;

/* Fragment Uniform Buffer (set = 3, binding = 0) — 176 bytes, std140 */
typedef struct Stage6FragUniform {
    float metric_y, eye_z, pad0; /* +0x00: lighting space and view pivot */
    float scale;              /* +0x0C: internal resolution scale */
    float ambient_rgb[3];     /* +0x10: per-room ambient floor (from [0x800A4A00]+0x20..22) */
    float specular_strength;  /* +0x1C: 0.0..1.0 (recommended 0.28 for wet Auriga metal/xeno) */
    float fog_rgb[3];         /* +0x20: per-room fog tint */
    float fog_start;          /* +0x2C: PS1 world units where fog begins (e.g. 260.0) */
    float fog_end;            /* +0x30: PS1 world units at full fog (e.g. 1400.0) */
    float shadow_near_ratio;  /* +0x34: near / (far - near) */
    float shadow_texel_size;  /* +0x38: 1.0 / 2048.0 */
    uint32_t light_count;     /* +0x3C: active lights in SSBO (0..64) */
    uint32_t flags;           /* +0x40: STAGE6_F_* */
    uint32_t pass;            /* +0x44: PS1 semi-transparency pass (0/1/2) */
    uint32_t cell_count;      /* +0x48 */
    float lamp_tan_half;      /* +0x4C */
    float cube_axis[3][4];    /* +0x50: view to local shadow axes */
    float fluid[4];          /* phase, signed depth, view scale, water level (gun pass uses Z/W for pivot and lamp count) */
    float fog_box[4];         /* +0x90: local centre and half extent */
    float medium[4];          /* +0xa0: density, absorption, scatter gain, anisotropy */
} Stage6FragUniform;

#define STAGE6_LAMP_NEAR 2.0f
#define STAGE6_LAMP_RANGE 3300.0f
#define STAGE6_LAMP_FOV 1.29f

#ifdef __cplusplus
}
#endif
