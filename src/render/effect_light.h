#pragma once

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

static inline uint16_t fx_word(const uint8_t *p) {
    uint16_t v; memcpy(&v,p,2); return v;
}
static inline uint32_t fx_dword(const uint8_t *p) {
    uint32_t v; memcpy(&v,p,4); return v;
}
static inline float fx_world(const uint8_t *p) {
    return (int32_t)fx_dword(p)/4096.f;
}

// NTSC-U effect atlas. Do not infer emission from the additive blend
// mode alone. Smoke uses the same blend mode as the explosion.
static inline int fx_smoke(unsigned page, unsigned clut) {
    return (page&511)==0x2c && clut==0x763c;
}
static inline void fx_sprites(EffectLights *set,const uint8_t *ram) {
    for (unsigned i=0;i<8;i++) {
        uint32_t bits=fx_dword(ram+0xa9018+4*i);
        for (unsigned j=0;bits;j++,bits>>=1) {
            if (!(bits&1)) continue;
            const uint8_t *p=ram+0xa9038+140*(32*i+j);
            unsigned addr=fx_dword(p+68)&0x1fffffff;
            if (!p[76] || addr<0x10000 || addr>0x200000-12) continue;
            const uint8_t *t=ram+addr;
            unsigned page=fx_word(t)&511,clut=fx_word(t+2);
            int blast=page==0x2d && clut==0x75bc;
            if (!blast && !(page==0x2c && (clut==0x747c || clut==0x767c))) continue;
            if (!t[8] || !t[9] || t[4]+t[8]>256 || t[5]+t[9]>256) continue;
            float size=fmaxf(t[8]*fx_word(p+84),t[9]*fx_word(p+86))/4096.f;
            float peak=fmaxf(p[72],fmaxf(p[73],p[74]));
            if (size<4 || peak<8) continue;
            float pos[3],rgb[3],warm[3]={1.f,blast?.49f:.77f,blast?.19f:.49f};
            for (int k=0;k<3;k++) {
                pos[k]=fx_world(p+4*k);
                rgb[k]=warm[k]*p[72+k]/peak;
            }
            float fade=blast ? fminf(1.f,p[76]/6.f) : 1.f;
            float range=blast ? 335+fminf(200,1.7f*size) : 130+fminf(140,size);
            fx_add(set,blast?FX_BLAST:FX_FLASH,pos,rgb,range,
                   (blast?.42f:.22f)*fade*fminf(1,peak/112)*fminf(1,size/64));
        }
    }
}

static inline void fx_lines(EffectLights *set,const uint8_t *ram) {
    for (int i=0;i<64;i++) {
        if (!(ram[0xa8688+i/8]&(1u<<(i%8)))) continue;
        const uint8_t *p=ram+0xb6248+i*40;
        if (p[35]!=0x52) continue;
        float a[3],b[3],rgb[3],peak=0;
        for (int j=0;j<3;j++) {
            a[j]=fx_world(p+j*4);
            b[j]=fx_world(p+16+j*4);
            rgb[j]=fmaxf(p[32+j],p[36+j]);
            peak=fmaxf(peak,rgb[j]);
        }
        float d2=fx_distance2(a,b);
        if (peak<96 || d2<0.015625f || d2>4096*4096) continue;
        float len=sqrtf(d2);
        for (int j=0;j<3;j++) {
            a[j]=(a[j]+b[j])*.5f;
            rgb[j]/=peak;
        }
        fx_add(set,FX_SPARK,a,rgb,140+fminf(165,len),.23f*(peak/255)*fminf(1,len/16));
    }
}
