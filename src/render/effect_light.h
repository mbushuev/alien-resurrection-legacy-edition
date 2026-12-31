#pragma once

#include "reborn_scene.h"
#include <math.h>
#include <stdint.h>
#include <string.h>

// Input and clustering are independent of the camera and the render rate.
// One fireball can have dozens of sprites in the same simulation tick.
enum { FX_SPARK, FX_FLASH, FX_BLAST, FX_MAX=16, FX_BUDGET=2 };
typedef struct {
    float pos[3], rgb[3], radius, weight, peak;
    unsigned kind;
} EffectLight;
typedef struct { EffectLight group[FX_MAX]; unsigned count; } EffectLights;

static inline float fx_distance2(const float a[3], const float b[3]) {
    float x=a[0]-b[0],y=a[1]-b[1],z=a[2]-b[2];
    return x*x+y*y+z*z;
}

static inline void fx_add(EffectLights *set, unsigned kind, const float p[3],
                          const float rgb[3], float range, float energy) {
    if (!(energy>0.001f && range>0)) return;
    float limit=kind==FX_BLAST ? 330 : 125;
    float best=limit*limit;
    unsigned k=set->count, weak=0;
    for (unsigned i=0;i<set->count;i++) {
        const EffectLight *l=set->group+i;
        if (l->peak<set->group[weak].peak) weak=i;
        float d=fx_distance2(l->pos,p);
        if (kind==l->kind && d<best) { k=i; best=d; }
    }
    if (k==set->count) {
        if (set->count<FX_MAX) set->count++;
        else if (energy>set->group[weak].peak) k=weak;
        else return;
        set->group[k]=(EffectLight){.kind=kind};
    }
    EffectLight *l=set->group+k;
    l->weight+=energy;
    float mix=energy/l->weight;
    for (int j=0;j<3;j++) {
        l->pos[j]+=(p[j]-l->pos[j])*mix;
        l->rgb[j]+=(rgb[j]-l->rgb[j])*mix;
    }
    l->radius=fmaxf(l->radius,range);
    l->peak=fmaxf(l->peak,energy);
}

static inline float fx_power(const EffectLight *l) {
    // A shower may grow brighter but never scales in proportion to sprite count.
    return l->peak*(1.f+0.48f*(1.f-l->peak/l->weight));
}

static inline void fx_submit(EffectLights *set, RebornParticleLight input) {
    fx_add(set,input.kind,input.pos,input.rgb,input.radius,input.energy);
}
