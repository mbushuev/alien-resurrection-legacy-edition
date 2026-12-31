#pragma once
#include "../render/effect_light.h"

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
    // Both halves of the puff sequence, including the alternate
    // palette used by the title tunnel. Never light fire or spark halos.
    page&=511;
    return ((page==0x2c || page==0x2d) && clut==0x763c) ||
           (page==0x2d && clut==0x38bc);
}
static inline void fx_sprites(EffectLights *set,const uint8_t *ram) {
    for (unsigned i=0;i<8;i++) {
        uint32_t bits=fx_dword(ram+0xa9018+4*i);
        for (unsigned j=0;bits;j++,bits>>=1) {
            if (!(bits&1)) continue;
            const uint8_t *p=ram+0xa9038+140*(32*i+j);
            unsigned addr=fx_dword(p+68)&0x1fffffff;
            if (addr<0x10000 || addr>0x200000-12) continue;
            const uint8_t *t=ram+addr;
            unsigned page=fx_word(t)&511,clut=fx_word(t+2);
            if (!t[8] || !t[9] || t[4]+t[8]>256 || t[5]+t[9]>256) continue;
            if (page<0x2c || page>0x2e) continue;
            float size=fmaxf(t[8]*fx_word(p+84),t[9]*fx_word(p+86))/4096.f;
            float peak=fmaxf(p[72],fmaxf(p[73],p[74]));
            if (size<4 || peak<8) continue;

            // Atlas cells move between pages during a single animation.
            // A zero counter still draws the terminal electric pulse.
            unsigned kind;
            float range,power;
            float tint[3]={1,.77f,.49f};
            if (clut==0x753c && p[74]>=80 && p[74]>2*p[72] && p[76]<=1) {
                kind=FX_ARC;
                range=205; power=.30f;
                tint[1]=tint[2]=1;
            } else if (!p[76]) continue;
            else if (clut==0x75bc && page>=0x2d) {
                // The jet has constant saturated modulation through both
                // phases. Expanding blast cells fade, debris lives longer.
                kind=peak>=128 && p[76]<=24 ? FX_JET : page==0x2e ? FX_FIRE : FX_BLAST;
                tint[1]=.49f; tint[2]=.19f;
                float fade=fminf(1.f,p[76]/6.f);
                if (kind==FX_BLAST) {
                    range=335+fminf(200,1.7f*size);
                    power=.42f*fade*fminf(1,size/64);
                } else {
                    range=170+fminf(150,1.35f*size);
                    power=(kind==FX_JET?.34f:.19f)*fade*fminf(1,size/46);
                }
            } else if (page<=0x2d && (clut==0x747c || clut==0x767c)) {
                kind=FX_FLASH;
                range=130+fminf(140,size);
                power=.22f*fminf(1,size/64);
            } else continue;
            RebornParticleLight l={.kind=kind,.radius=range,.energy=power*fminf(1,peak/112)};
            for (int k=0;k<3;k++) {
                l.pos[k]=fx_world(p+4*k);
                l.rgb[k]=tint[k]*p[72+k]/peak;
            }
            fx_submit(set,l);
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
        for (int j=0;j<3;j++) rgb[j]/=peak;
        // The tail can be white. Classify the emitting endpoint before
        // taking the channel-wise maxima of the gradient.
        if (p[34]>=96 && p[34]>p[32]*1.5f && (len>12 || p[33]>48)) {
            for (int j=0;j<3;j++) rgb[j]=p[32+j]/(float)p[34];
            // Blue gradient lines form the electrical discharge. Retain
            // connected endpoints instead of lighting their midpoints.
            float power=.15f*(p[34]/255.f)*fminf(1,len/9);
            fx_sample(set,FX_ARC,a,rgb,160,power,b);
        } else {
            for (int j=0;j<3;j++) a[j]=(a[j]+b[j])*.5f;
            fx_add(set,FX_SPARK,a,rgb,140+fminf(165,len),.23f*(peak/255)*fminf(1,len/16));
        }
    }
}
