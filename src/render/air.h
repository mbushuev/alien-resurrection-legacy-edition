#pragma once
#include <math.h>
#include <stdbool.h>
#include <stdint.h>

// World-space puffs are compacted before any pixel sees them. Falloff is
// continuous at the support radius. Keep density bounded in a sprite shower.
enum { AIR_PUFFS=8, AIR_HIGH=6, AIR_LOW=3 };
typedef struct {
    float centre[3], radius;
    float density, weight, pad[2];
} AirPuff;
typedef struct {
    float density, absorption, scatter_intensity, anisotropy;
} AirProfile;
typedef struct {
    AirProfile profile;
    AirPuff puff[AIR_PUFFS];
    unsigned count;
    float seconds;
} AirField;

// A beam viewed along its own axis needs a local scattering medium.
// A clear camera path should never spend a light slot on a headlamp.
static inline bool air_beam_active(const AirField *f) {
    return f->count!=0;
}

static inline void air_puff(AirField *f,const float p[3],float r,float opacity) {
    if (!(r>0 && opacity>0)) return;
    float best=1.f;
    unsigned index=f->count;
    for (unsigned i=0;i<f->count;i++) {
        AirPuff *v=f->puff+i;
        float d=0;
        for (int j=0;j<3;j++) { float a=p[j]-v->centre[j]; d+=a*a; }
        float reach=(v->radius+r)*.35f;
        float gap=d/(reach*reach);
        if (gap<best) { best=gap; index=i; }
    }
    if (index==AIR_PUFFS) {
        float floor=opacity;
        for (unsigned i=0;i<f->count;i++)
            if (floor>f->puff[i].density) { index=i; floor=f->puff[i].density; }
        if (index==AIR_PUFFS) return;
        f->puff[index]=(AirPuff){0};
    }
    if (index==f->count) f->count++;
    AirPuff *v=f->puff+index;
    v->weight+=opacity;
    for (int j=0;j<3;j++) v->centre[j]+=(p[j]-v->centre[j])*(opacity/v->weight);
    v->radius=fmaxf(v->radius,r);
    v->density=fminf(1.f,v->density+opacity*(1.f-v->density));
}

typedef struct {
    unsigned count, index[AIR_HIGH];
    float score[AIR_HIGH];
} AirSelection;

// Importance is camera-position dependent, never projected screen area.
// A flashlight, cutout or flash takes priority over ordinary practicals.
static inline void air_offer(AirSelection *s,unsigned limit,unsigned id,float score) {
    if (!(score>0.f) || !limit || limit>AIR_HIGH) return;
    unsigned i=s->count;
    if (i<limit) s->count++;
    else if (score<=s->score[--i]) return;
    while (i && s->score[i-1]<score) {
        s->score[i]=s->score[i-1]; s->index[i]=s->index[i-1]; i--;
    }
    s->score[i]=score; s->index[i]=id;
}
