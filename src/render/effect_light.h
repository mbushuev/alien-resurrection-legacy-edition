#pragma once

#include "reborn_scene.h"
#include <math.h>
#include <stdint.h>
#include <string.h>

// Form world-space clusters before selection. Never submit one light per sprite.
enum { FX_SPARK, FX_FLASH, FX_BLAST, FX_JET, FX_FIRE, FX_LASER, FX_ARC, FX_MUZZLE,
       FX_MAX=24, FX_BUDGET=4 };
typedef struct {
    float pos[3], rgb[3], radius, weight, peak;
    float a[3], b[3]; // furthest connected samples, independent of weighted centroid
    unsigned kind;
} EffectLight;
typedef struct EffectLights {
    EffectLight group[FX_MAX];
    unsigned count, samples;
    float eye[3];
} EffectLights;

static inline float fx_distance2(const float a[3], const float b[3]) {
    float x=a[0]-b[0],y=a[1]-b[1],z=a[2]-b[2];
    return x*x+y*y+z*z;
}

static inline int fx_linear(unsigned kind) {
    return kind==FX_JET || kind==FX_LASER || kind==FX_ARC;
}

static inline float fx_nearest(const EffectLight *l,const float p[3],float nearest[3]) {
    float t=0,span[3];
    for (int k=0;k<3;k++) {
        span[k]=l->b[k]-l->a[k];
        t+=(p[k]-l->a[k])*span[k];
    }
    t=fmaxf(0,fminf(1,t/fmaxf(.001f,fx_distance2(l->a,l->b))));
    for (int k=0;k<3;k++) nearest[k]=l->a[k]+t*span[k];
    return fx_distance2(p,nearest);
}

static inline float fx_rank(float power,float radius,float d2) {
    return power*radius*radius/(radius*radius+d2);
}

static inline void fx_sample(EffectLights *set, unsigned kind, const float p[3],
                             const float rgb[3], float range, float energy, const float *end) {
    if (!(energy>0.001f && range>0)) return;
    set->samples++;
    int strip=fx_linear(kind);
    float limit=kind==FX_BLAST ? 330 : kind==FX_LASER ? 64 : kind==FX_ARC ? 54 : 125;
    float best=limit*limit;
    unsigned k=set->count;
    for (unsigned i=0;i<set->count;i++) {
        const EffectLight *l=set->group+i;
        if (kind!=l->kind) continue;
        float closest[3];
        float d=strip ? fx_nearest(l,p,closest) : fx_distance2(l->pos,p);
        if (end) d=fminf(d,fx_nearest(l,end,closest));
        if (d<best) { k=i; best=d; }
    }
    if (k==set->count) {
        if (set->count<FX_MAX) set->count++;
        else {
            float low=fx_rank(energy,range,fx_distance2(p,set->eye));
            for (unsigned i=0;i<set->count;i++) {
                const EffectLight *g=&set->group[i];
                float nearest[3],d=fx_linear(g->kind) ? fx_nearest(g,set->eye,nearest) : fx_distance2(g->pos,set->eye);
                float score=fx_rank(g->peak,g->radius,d);
                if (score<low) { low=score; k=i; }
            }
            if (k==set->count) return;
        }
        set->group[k]=(EffectLight){.kind=kind};
        memcpy(set->group[k].a,p,sizeof set->group[k].a);
        memcpy(set->group[k].b,p,sizeof set->group[k].b);
    }
    EffectLight *l=set->group+k;
    if (strip) {
        const float *samples[2]={p,end};
        for (int i=0;i<(end ? 2 : 1);i++) {
            const float *v=samples[i];
            float da=fx_distance2(l->a,v),db=fx_distance2(l->b,v);
            if (fmaxf(da,db)>fx_distance2(l->a,l->b))
                memcpy(da>db ? l->b : l->a,v,sizeof l->a);
        }
    }
    l->weight+=energy;
    float mix=energy/l->weight;
    for (int j=0;j<3;j++) {
        float centre=end ? .5f*(p[j]+end[j]) : p[j];
        l->pos[j]+=(centre-l->pos[j])*mix;
        l->rgb[j]+=(rgb[j]-l->rgb[j])*mix;
    }
    l->radius=fmaxf(l->radius,range);
    l->peak=fmaxf(l->peak,energy);
}

static inline void fx_add(EffectLights *set, unsigned kind, const float p[3],
                          const float rgb[3], float range, float energy) {
    fx_sample(set,kind,p,rgb,range,energy,NULL);
}

static inline float fx_power(const EffectLight *l) {
    // A shower may grow brighter but never scales in proportion to sprite count.
    return l->peak*(1.f+0.48f*(1.f-l->peak/l->weight));
}

static inline void fx_submit(EffectLights *set, RebornParticleLight input) {
    fx_add(set,input.kind,input.pos,input.rgb,input.radius,input.energy);
}

typedef struct {
    EffectLight active[FX_BUDGET];
    unsigned count;
} EffectHistory;

// Rank at the closest point of a finite source. Keep close ties stable
// without holding expired sprites. New flashes get full attack on frame one.
static inline void fx_select(const EffectLights *set, EffectHistory *history, unsigned budget) {
    EffectHistory next={0};
    float score[FX_MAX]={0},power_at[FX_MAX]={0};
    for (unsigned i=0;i<set->count;i++) {
        const EffectLight *f=set->group+i;
        if (f->peak<=0) continue;
        float nearest[3];
        float d2=fx_linear(f->kind) ? fx_nearest(f,set->eye,nearest) : fx_distance2(f->pos,set->eye);
        if (d2>4096.f*4096) continue;
        float power=fx_power(f);
        float dist=128.f*128;
        const EffectLight *prev=NULL;
        for (unsigned j=0;j<history->count;j++) {
            const EffectLight *h=history->active+j;
            float d=fx_distance2(h->pos,f->pos);
            if (h->kind==f->kind && d<dist) { dist=d; prev=h; }
        }
        if (prev && f->kind!=FX_MUZZLE && f->kind!=FX_FLASH) {
            float old=fminf(prev->peak,1.45f*power);
            power+=(old-power)*.32f;
        }
        power_at[i]=power;
        score[i]=fx_rank(power,f->radius,d2)*(prev ? 1.25f : 1.f);
    }
    while (next.count<FX_BUDGET && next.count<budget) {
        unsigned i=0;
        for (unsigned j=1;j<set->count;j++) if (score[j]>score[i]) i=j;
        if (score[i]<=.0003f) break;
        EffectLight *dst=&next.active[next.count++];
        *dst=set->group[i];
        dst->peak=dst->weight=power_at[i];
        score[i]=0;
    }
    *history=next;
}
