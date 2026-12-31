#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "stage6_lighting_types.h"

// Per-frame POD boundary. Point is the default, flags distinguish spot,
// finite segment, projected opening and transient. No extra upload copy.
typedef Stage6GpuLight RebornLight;

typedef struct {
    float pos[3], rgb[3], radius, energy;
    unsigned kind;
} RebornParticleLight;

typedef struct {
    float pos[3];
    uint32_t rgb;
    bool world;
} RebornLitParticle;

// Zero global density preserves the black floor of unlit scenes.
// Local volumes carry the phase of the animated medium in seconds.
typedef struct {
    float density, absorption, scatter_intensity, anisotropy;
    float centre[3], extent, seconds;
} RebornFogVolume;

// Free bits between TPAGE and cached alpha. The water bit must stay
// independent. Match the material codes in shaders/skin.glsl.
typedef enum {
    COAT_RIDGED_SHELL   = 0x0200u, COAT_WATER   = 0x0400u,
    COAT_MEMBRANE     = 0x0800u, COAT_FLEXIBLE_SHELL  = 0x0a00u,
    COAT_SOFT_LARVAL = 0x1000u, COAT_HEAVY_SHELL   = 0x1200u,
    COAT_PALE_TISSUE = 0x1800u, COAT_SOFT_TISSUE   = 0x1a00u,
    COAT_ORGANIC = 0x1a00u
} RebornMaterialTag;

// Signed distance below the MAP sheet, at the projection origin. The
// player's swim flag can lead the lens by several frames in either direction.
typedef struct {
    bool plane, tinted;
    float height, depth, immersion;
    float ray[3]; // world Y of an unprojected page ray at unit forward distance
} RebornWaterSurface;

// Each event is (world x, world z, rest level, signed age). Negative
// ages encode impacts. Entry zero carries the count and swimmer XZ + level.
enum { WATER_SLOTS=12 };
typedef struct {
    float v[WATER_SLOTS+1][4];
    float direction[WATER_SLOTS][2]; // movement XZ, two axes per vec4
    float bow[4]; // horizontal axis, strength, crest offset
} RebornWake;
