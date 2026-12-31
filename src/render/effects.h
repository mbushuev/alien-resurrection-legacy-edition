#pragma once
#include <stdbool.h>

// User preference and effective frame state use the same value type.
// A zero-initialised profile never adds work or radiance.
typedef struct {
    int volumetric_lighting; // 0 off, 1 low, 2 high
    bool volumetric_fog, contact_shadows, particle_lighting;
    bool water_effects, enhanced_materials, recessed_grilles;
} RebornEffects;

static inline RebornEffects reborn_effects(bool enabled) {
    RebornEffects e = {enabled ? 2 : 0, enabled, enabled, enabled, enabled, enabled, enabled};
    return e;
}

static inline bool same_effects(RebornEffects a, RebornEffects b) {
    return a.volumetric_lighting == b.volumetric_lighting &&
           a.volumetric_fog == b.volumetric_fog && a.contact_shadows == b.contact_shadows &&
           a.particle_lighting == b.particle_lighting && a.water_effects == b.water_effects &&
           a.enhanced_materials == b.enhanced_materials && a.recessed_grilles == b.recessed_grilles;
}
