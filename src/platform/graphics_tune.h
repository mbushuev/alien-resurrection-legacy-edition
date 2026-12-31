/* Shared by the launcher and its isolated AURIGA worker. No GPU-name tables. */
#pragma once
#include "settings.h"

typedef struct {
    int scale, msaa, filter, af;
    bool rt, pt, traced_shadows;
} GraphicsTier;

/* Keep local lighting, material response and shadows even at the bottom.
 * Prefer the full section and traced shadows before spending on extra MSAA. */
static const GraphicsTier graphics_tiers[] = {
    {1, 0, TEX_LINEAR,  4, false, false, false},
    {2, 0, TEX_MMPX2,   8, false, false, false},
    {2, 0, TEX_MMPX2,   8, true,  false, false},
    {2, 0, TEX_MMPX4,  16, true,  true,  false},
    {2, 0, TEX_MMPX4,  16, true,  true,  true},
    {3, 2, TEX_MMPX4,  16, true,  true,  true},
    {4, 2, TEX_MMPX4,  16, true,  true,  true},
    {4, 4, TEX_MMPX4,  16, true,  true,  true},
    {5, 4, TEX_MMPX4,  16, true,  true,  true},
    {6, 4, TEX_MMPX4,  16, true,  true,  true},
    {7, 4, TEX_MMPX4,  16, true,  true,  true},
    {8, 4, TEX_MMPX4,  16, true,  true,  true}
};
enum { GRAPHICS_COUNT = sizeof graphics_tiers / sizeof *graphics_tiers };

/* The isolated probe, preview and saved profile must agree even if the
 * previous profile was Vanilla or had individual overrides. The traced
 * family keeps the full effect set before spending on higher resolution. */
static inline RebornEffects graphics_effects(int tier) {
    RebornEffects e = reborn_effects(tier >= 1);
    e.volumetric_lighting = tier < 2 ? 0 : tier < 4 ? 1 : 2;
    e.volumetric_fog = tier >= 3;
    e.particle_lighting = tier >= 2;
    return e;
}

static inline void graphics_apply(Settings *s, int tier, int msaa) {
    const GraphicsTier *t = &graphics_tiers[tier];
    s->internal_scale = t->scale;
    s->video.msaa = msaa;
    s->video.texture_filter = t->filter;
    s->video.anisotropy = t->af;
    s->video.texture_cache = s->video.mipmaps = s->video.true_color = true;
    s->video.dithering = false;
    /* Preserve the user's choice of display and FMV scalers. */
    s->pgxp_cpu = s->pgxp_cull = s->pgxp_world = s->pgxp_depth = true;
    s->modern_lighting = s->contrast_lighting = s->dynamic_shadows = true;
    s->reflections = s->traced_reflections = true;
    s->ray_tracing = t->rt;
    s->path_tracing = t->pt;
    s->path_shadows = t->traced_shadows;
    s->effects = graphics_effects(tier);
}

/* Match the viewport fit in display_pass. A scale step is 240 lines.
 * Letterbox bars require output pixels but no extra world resolution. */
static inline int graphics_limit(int width, int height, int aspect_w, int aspect_h) {
    if (aspect_w > 0 && aspect_h > 0) {
        int64_t fit = ((int64_t)width * aspect_h + aspect_w / 2) / aspect_w;
        if (fit < height) height = (int)fit;
    }
    int last = GRAPHICS_COUNT - 1;
    while (last > 5 && (graphics_tiers[last].scale - 1) * 240 >= height) --last;
    return last;
}

typedef struct {
    int tier, msaa, hardware, frames;
    int mean_us, p95_us, worst_us;
} GraphicsResult;

/* Judge the slower of the two scenes, not the mean across load screens.
 * Short blocks smooth the CPU/GPU submission queue. 32-frame peaks guard
 * against sustained drops masked by p95. */
static inline bool graphics_fits(GraphicsResult r) {
    return r.frames > 0 && r.mean_us > 0 && r.mean_us <= 15000 &&
           r.p95_us > 0 && r.p95_us <= 16200 && r.worst_us > 0 && r.worst_us <= 16667;
}

typedef struct {
    int low, high; /* highest pass and lowest fail, exclusive of untested tiers */
    GraphicsResult choice;
} GraphicsSearch;

static inline int graphics_next(const GraphicsSearch *s) {
    /* Shadow maps and traced shadows are alternative passes. On Ray Query
     * hardware the first traced tier can run faster than the last map tier.
     * Split at that boundary before bisecting within either family, so a
     * slow shadow map cannot rule out every traced preset. */
    if (s->low < 0) {
        for (int i = 0; i < s->high; ++i)
            if (graphics_tiers[i].traced_shadows) return i;
    }
    return s->high - s->low > 1 ? (s->high + s->low) / 2 : -1;
}

static inline bool graphics_record(GraphicsSearch *s, GraphicsResult r) {
    if (r.tier < 0 || r.tier >= GRAPHICS_COUNT || r.tier != graphics_next(s) ||
        r.frames < 1000 || r.frames > 4096 || (r.hardware != 0 && r.hardware != 1) ||
        (r.msaa != 0 && r.msaa != 2 && r.msaa != 4) || r.msaa > graphics_tiers[r.tier].msaa ||
        r.mean_us <= 0 || r.p95_us <= 0 || r.worst_us <= 0) return false;
    if (graphics_fits(r)) {
        s->low = r.tier;
        s->choice = r;
    } else {
        s->high = r.tier;
        if (r.tier == 0) s->choice = r; /* only a labelled best effort */
    }
    return true;
}
