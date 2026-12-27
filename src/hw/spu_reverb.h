/* Reborn uses the game's reverb program with a separate float delay buffer.
 * Register offsets are in 8-byte units. The cursor and individual taps here
 * use 22.05 kHz samples. The integer SPU owns the cursor and save data. */
#pragma once
#include <stdint.h>
#include <math.h>

enum {
    dAPF1, dAPF2, vIIR, vCOMB1, vCOMB2, vCOMB3, vCOMB4, vWALL, vAPF1, vAPF2,
    mLSAME, mRSAME, mLCOMB1, mRCOMB1, mLCOMB2, mRCOMB2, dLSAME, dRSAME,
    mLDIFF, mRDIFF, mLCOMB3, mRCOMB3, mLCOMB4, mRCOMB4, dLDIFF, dRDIFF,
    mLAPF1, mRAPF1, mLAPF2, mRAPF2, vLIN, vRIN
};

typedef struct {
    float *memory;
    unsigned base, size, cursor;
    const uint16_t *regs;
} ReverbLine;

typedef struct {
    float history[2][4];
    float previous_side;
} ReverbOutput;

static inline float reverb_gain(const ReverbLine *r, int reg) {
    return (int16_t)r->regs[reg]*(1.f/32768.f);
}

static inline unsigned reverb_index(const ReverbLine *r, int reg, int off) {
    int pos=(int)r->cursor+4*r->regs[reg]+off-(int)r->base;
    pos%=(int)r->size;
    if (pos<0) pos+=(int)r->size;
    return r->base+pos;
}

static inline float reverb_input(const ReverbLine *r, float in, int wall, int tap) {
    float prev=r->memory[reverb_index(r,tap,-1)];
    float echo=r->memory[reverb_index(r,wall,0)]*reverb_gain(r,vWALL);
    return prev+(in+echo-prev)*reverb_gain(r,vIIR);
}

/* Leave headroom for coherent sends. Bound feedback even during a transient
 * register change to an unstable program. The normal mix uses a soft knee. */
static inline void reverb_write(const ReverbLine *r, int tap, float x) {
    r->memory[reverb_index(r,tap,0)]=fminf(1048576.f,fmaxf(-1048576.f,x));
}

static inline float reverb_combs(const ReverbLine *r, int ch) {
    const int taps[]={mLCOMB1,mLCOMB2,mLCOMB3,mLCOMB4};
    float out=0;
    for (int j=0;j<4;j++)
        out+=r->memory[reverb_index(r,taps[j]+ch,0)]*reverb_gain(r,vCOMB1+j);
    return out;
}

static inline float reverb_allpass(const ReverbLine *r, float x, int tap, int delay, int coeff) {
    unsigned src=reverb_index(r,tap,-4*r->regs[delay]);
    float k=reverb_gain(r,coeff);
    float y=x-k*r->memory[src];
    reverb_write(r,tap,y);
    return y*k+r->memory[src];
}

/* One input pair at the guest reverb rate. Order matters for overlapping
 * taps, especially during a live change of program. */
static inline void reverb_float(const ReverbLine *r, ReverbOutput *out, float l, float rr) {
    l*=reverb_gain(r,vLIN);
    rr*=reverb_gain(r,vRIN);
    float ls=reverb_input(r,l,dLSAME,mLSAME);
    float rs=reverb_input(r,rr,dRSAME,mRSAME);
    float ld=reverb_input(r,l,dRDIFF,mLDIFF);
    float rd=reverb_input(r,rr,dLDIFF,mRDIFF);
    reverb_write(r,mLSAME,ls);
    reverb_write(r,mRSAME,rs);
    reverb_write(r,mLDIFF,ld);
    reverb_write(r,mRDIFF,rd);
    float v[2]={reverb_combs(r,0),reverb_combs(r,1)};
    for (int ch=0;ch<2;ch++) v[ch]=reverb_allpass(r,v[ch],mLAPF1+ch,dAPF1,vAPF1);
    for (int ch=0;ch<2;ch++) {
        float *h=out->history[ch];
        h[0]=h[1]; h[1]=h[2]; h[2]=h[3];
        h[3]=reverb_allpass(r,v[ch],mLAPF2+ch,dAPF2,vAPF2);
    }
}

/* Four-point cubic at t=0 and t=1/2. Delay both phases equally. */
static inline float reverb_interpolate(const float *h, int midpoint) {
    return midpoint ? (9.f*(h[1]+h[2])-h[0]-h[3])*(1.f/16.f) : h[1];
}

/* Recover some of the upper stereo difference softened by resampling.
 * Opposite corrections cancel in mono. The centre, dry voices and ear
 * delays never enter this filter. */
static inline void reverb_stereo(ReverbOutput *out, float *l, float *r) {
    float side=.5f*(*l-*r);
    float correction=.25f*(side-out->previous_side);
    out->previous_side=side;
    *l+=correction;
    *r-=correction;
}
