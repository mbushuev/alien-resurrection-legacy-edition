/* Host audio effects. Keep this history out of the PS1 register file
 * and save payload. All samples use the original 44100 Hz SPU clock. */
#pragma once
#include <math.h>
#include <stdint.h>
#include <stdbool.h>

/* Diffuse-field KEMAR measurements, minimum-phase filters with the
 * residual interaural delays kept separately. See tools/prepare_hrtf.py. */
enum { EAR_TAPS = 64 };
typedef struct {
    int16_t azimuth, lag256, taps[2][EAR_TAPS];
} EarResponse;
#include "kemar.inc"

typedef struct {
    float state[EAR_TAPS+1], coeff[EAR_TAPS], target[EAR_TAPS];
} Ear;
typedef struct {
    Ear ear[2];
    float history[64], delay, target_delay, level;
    float direction[3];
    unsigned cursor;
    uint32_t owner;
    bool initialized, ambient;
} SpatialVoice;

/* An actorless persistent emitter carries the game's signed stereo
 * image. A temporary detach or a repeat flag on an actor alone is
 * insufficient to classify a sound as a room loop. */
static inline bool room_loop(uint32_t actor, uint32_t flags) {
    return !actor && flags==0x41;
}

static inline float cubic_sample(float a, float b, float c, float d, float t) {
    return b + .5f*t*((c-a)+t*((2*a-5*b+4*c-d)+t*(3*(b-c)+d-a)));
}

static inline float delayed(const SpatialVoice *v, float samples) {
    unsigned n=(unsigned)samples, k=v->cursor-1-n;
    return cubic_sample(v->history[(k+1)&63],v->history[k&63],
                        v->history[(k-1)&63],v->history[(k-2)&63],samples-n);
}

static inline void add_elevation(SpatialVoice *v, int row, float az, bool mirror, float weight) {
    int i=elevation_row[row], last=elevation_row[row+1]-1;
    while (i<last && responses[i+1].azimuth<=az) ++i;
    int j=i<last ? i+1 : i;
    const EarResponse *a=&responses[i], *b=&responses[j];
    /* The 50 degree ring ends at 176 degrees. Meet its mirror continuously
     * across the rear axis. The single zenith measurement is symmetric. */
    bool wrap=i==j && a->azimuth>0 && a->azimuth<180;
    float t=i!=j ? (az-a->azimuth)/(b->azimuth-a->azimuth) :
            wrap ? (az-a->azimuth)/(360-2*a->azimuth) : 0;
    float u=weight*(1-t), w=weight*t;
    v->target_delay += (mirror ? -1.f : 1.f)*(u*a->lag256 + w*(wrap?-b->lag256:b->lag256))/256.f;
    for (int k=0;k<2;k++) {
        const int16_t *f=a->taps[k^mirror], *g=b->taps[k^mirror^wrap];
        for (int n=0;n<EAR_TAPS;n++)
            v->ear[k].target[n] += (u*f[n]+w*g[n])*(1.f/20700.f);
    }
}

/* The view transform includes the GTE scale. Normalize before computing
 * azimuth and elevation, with positive camera Y pointing down. */
static inline void spatial_target(SpatialVoice *v, float x, float y, float z) {
    float norm=sqrtf(x*x+y*y+z*z);
    if (!(norm>.001f)) { v->owner=0; return; }
    x/=norm; y/=norm; z/=norm;
    if (v->initialized && x*v->direction[0]+y*v->direction[1]+z*v->direction[2]>.99999f) return;
    v->direction[0]=x; v->direction[1]=y; v->direction[2]=z;
    float az=atan2f(fabsf(x),z)*57.29578f;
    float el=atan2f(-y,sqrtf(x*x+z*z))*5.729578f;
    float idx=fmaxf(0,fminf(13,4+el));
    int row=(int)idx;
    v->target_delay=0;
    for (int k=0;k<2;k++)
        for (int n=0;n<EAR_TAPS;n++) v->ear[k].target[n]=0;
    add_elevation(v,row,az,x<0,1-(idx-row));
    if (idx>row) add_elevation(v,row+1,az,x<0,idx-row);
    if (!v->initialized) {
        v->delay=v->target_delay;
        v->level=1;
        for (int k=0;k<2;k++)
            for (int n=0;n<EAR_TAPS;n++) v->ear[k].coeff[n]=v->ear[k].target[n];
        v->initialized=true;
    }
}

static inline float filter_ear(Ear *e, float input) {
    /* Transposed FIR. The old impulse drains naturally during motion. */
    float out=e->state[0];
    for (int i=0;i<EAR_TAPS;i++) {
        e->coeff[i]+=.009f*(e->target[i]-e->coeff[i]);
        e->state[i]=e->state[i+1]+e->coeff[i]*input;
    }
    return out;
}

static inline void spatial_mix(SpatialVoice *v, float sample, float *l, float *r) {
    v->history[v->cursor++ & 63]=sample;
    if (!v->owner && v->level<.0001f) { v->level=0; return; }
    v->level+=.012f*((v->owner ? 1.f : 0.f)-v->level);
    v->delay+=.004f*(v->target_delay-v->delay);
    /* Soften pinna colour without bypassing the ear delays. */
    float dl=delayed(v,2+fmaxf(0,v->delay));
    float dr=delayed(v,2+fmaxf(0,-v->delay));
    float a=.90f*filter_ear(&v->ear[0],dl)+.10f*dl;
    float b=.90f*filter_ear(&v->ear[1],dr)+.10f*dr;
    *l+=v->level*(a-*l);
    *r+=v->level*(b-*r);
}

/* Directional first returns and a diffuse late field. Repositioning a
 * delay head every tick bends pitch. Crossfade between two fixed banks
 * instead, including the stereo gains when the listener turns. */
enum { N_WALLS=6, ROOM_HISTORY=8192, ROOM_BLEND=2048, TAIL_LINES=8 };
typedef struct {
    unsigned delay[N_WALLS][2];
    float gain[N_WALLS][2];
    float feedback[TAIL_LINES], absorption, diffusion;
} ReflectionSet;
typedef struct {
    ReflectionSet from, to;
    unsigned fade, cursor, last_probe;
    bool configured;
    float history[2][ROOM_HISTORY], low[2], hp[2];
    float diffuse[2][2][2304];
    unsigned diffuser_pos[2][2];
    float taps[TAIL_LINES][3067], damp[TAIL_LINES];
    int pos[TAIL_LINES];
} Room;
typedef struct {
    float first_l, first_r, tail_l, tail_r;
} RoomReturn;
static const unsigned room_length[TAIL_LINES]={953,1151,1429,1667,1973,2281,2663,3067};

/* The PS1 wall coefficient can invert polarity. Its magnitude describes
 * retention, not the sign of a feedback loop in a different topology. */
static inline void room_configure(Room *room, const float spans[6], const float right[3],
                                  int16_t wall, int16_t iir, int16_t apf) {
    if (room->fade) return;
    ReflectionSet *r=&room->to;
    room->from=room->to;
    float mean=0;
    for (int j=0;j<N_WALLS;j++) {
        float d=fmaxf(20,fminf(1152,spans[j]));
        float pan=right[j/2]*((j&1)?1:-1);
        pan=fmaxf(-1,fminf(1,pan));
        /* Acoustic scale ~64 world units/m. Offset the individual paths
         * slightly, breaking up identical arrivals in parallel corridors. */
        unsigned base=(unsigned)(4.02f*d)+17*j+11;
        r->delay[j][0]=base+(unsigned)fmaxf(0,pan*25);
        r->delay[j][1]=base+(unsigned)fmaxf(0,-pan*25);
        float gain=.214f/(1.f+d/322.f);
        if (j==2 || j==3) gain*=.78f;
        r->gain[j][0]=gain*sqrtf(1.f-.86f*pan);
        r->gain[j][1]=gain*sqrtf(1.f+.86f*pan);
        mean+=d;
    }
    float space=fminf(1.f,mean/(6.f*550.f));
    float retention=fabsf(wall/32768.f);
    float rt60=1.56f+.62f*retention+1.30f*space;
    for (int i=0;i<TAIL_LINES;i++)
        r->feedback[i]=expf(-6.907755f*room_length[i]/(44100.f*rt60));
    r->absorption=.38f+.14f*fabsf(iir/32768.f)-.065f*space;
    r->diffusion=.40f+.34f*fabsf(apf/32768.f);
    if (room->configured) room->fade=ROOM_BLEND;
    else room->from=room->to;
    room->configured=true;
}

static inline void first_returns(const Room *room, const ReflectionSet *r, float *l, float *rr) {
    for (int j=0;j<N_WALLS;j++) {
        unsigned k=room->cursor;
        *l+=r->gain[j][0]*room->history[0][(k-r->delay[j][0])&(ROOM_HISTORY-1)];
        *rr+=r->gain[j][1]*room->history[1][(k-r->delay[j][1])&(ROOM_HISTORY-1)];
    }
}

/* Two lossless allpasses per side spread the six geometric returns.
 * Fixed unequal lengths avoid pitch shifts when a door moves. */
static inline float diffuse_early(Room *room, int ear, float x, float gain) {
    static const unsigned lengths[2][2]={{887,1699},{1009,1879}};
    float direct=x;
    for (int j=0;j<2;j++) {
        unsigned *pos=&room->diffuser_pos[ear][j];
        float *tap=&room->diffuse[ear][j][*pos];
        float y=*tap-gain*x;
        *tap=x+gain*y;
        if (fabsf(*tap)<1e-18f) *tap=0;
        if (++*pos==lengths[ear][j]) *pos=0;
        x=y;
    }
    return .60f*direct+.58f*x;
}

static inline RoomReturn room_tick(Room *room, float in_l, float in_r) {
    RoomReturn out={0};
    float mix=(float)room->fade/ROOM_BLEND;
    const ReflectionSet *a=&room->from, *b=&room->to;
    /* Roll off rumble before feeding the steel corridor. Preserve direct
     * transients, and never feed binaural ear coloration back into the room. */
    room->hp[0]+=.0032f*(in_l-room->hp[0]);
    room->hp[1]+=.0032f*(in_r-room->hp[1]);
    in_l-=room->hp[0]; in_r-=room->hp[1];
    /* A gentle 22 Hz DC block followed by a ~4 kHz low pass. */
    room->low[0]+=.425f*(in_l-room->low[0]);
    room->low[1]+=.425f*(in_r-room->low[1]);
    /* Crossfeed keeps opposite-polarity and off-centre sends audible. */
    unsigned head=room->cursor&(ROOM_HISTORY-1);
    room->history[0][head]=.88f*room->low[0]+.12f*room->low[1];
    room->history[1][head]=.12f*room->low[0]+.88f*room->low[1];
    first_returns(room,b,&out.first_l,&out.first_r);
    if (room->fade) {
        float l=0,r=0;
        first_returns(room,a,&l,&r);
        out.first_l+=mix*(l-out.first_l);
        out.first_r+=mix*(r-out.first_r);
        --room->fade;
    }
    ++room->cursor;
    float diffusion=b->diffusion+mix*(a->diffusion-b->diffusion);
    out.first_l=diffuse_early(room,0,out.first_l,diffusion);
    out.first_r=diffuse_early(room,1,out.first_r,diffusion);

    /* Eight unequal paths with a normalized Hadamard matrix. Per-line
     * gains yield the same decay time despite different loop lengths. */
    float x[TAIL_LINES];
    float absorption=b->absorption+mix*(a->absorption-b->absorption);
    for (int i=0;i<TAIL_LINES;i++) {
        float q=room->taps[i][room->pos[i]];
        room->damp[i]+=absorption*(q-room->damp[i]);
        if (fabsf(room->damp[i])<1e-18f) room->damp[i]=0;
        x[i]=room->damp[i];
    }
    for (int width=1;width<TAIL_LINES;width*=2)
        for (int i=0;i<TAIL_LINES;i+=width*2)
            for (int j=i;j<i+width;j++) {
                float v=x[j],w=x[j+width];
                x[j]=v+w; x[j+width]=v-w;
            }
    /* Each row after the butterflies contains all eight delayed
     * signals. Pick two orthogonal rows for a diffuse stereo return. */
    out.tail_l=x[3]*.35355339f;
    out.tail_r=x[6]*.35355339f;
    float l=.23f*room->low[0]+.21f*out.first_l;
    float r=.23f*room->low[1]+.21f*out.first_r;
    float send[TAIL_LINES]={l,r,-r,l,-l,r,l,-r};
    for (int i=0;i<TAIL_LINES;i++) {
        float gain=b->feedback[i]+mix*(a->feedback[i]-b->feedback[i]);
        room->taps[i][room->pos[i]]=send[i]+.35355339f*gain*x[i];
        if (++room->pos[i]==(int)room_length[i]) room->pos[i]=0;
    }
    return out;
}

/* The original guest coefficient controls a different feedback network.
 * Change its response curve for the float network, keeping mute, polarity
 * and room-to-room variation. */
static inline float room_gain(int16_t vol) {
    float x=vol/32768.f;
    return x/(.155f+.67f*fabsf(x));
}

/* Transmission separates low-frequency leakage through a closed hatch
 * from the brighter sound diffracting around a corner. Smooth all mix
 * controls, including pan, across successive geometry samples. */
typedef struct {
    float door, bend, pan_l, pan_r, redirect, distance;
} Transmission;

typedef struct {
    Transmission now, target;
    float low, mid, air;
    bool started;
} Propagation;

static inline void propagation_target(Propagation *s, float door, float bend, float pan, float steer, float range) {
    pan=fminf(1,fmaxf(-1,pan));
    s->target=(Transmission){door,bend,sqrtf(1-.90f*pan),sqrtf(1+.90f*pan),steer,
        fminf(1.f,fmaxf(0.f,(range-64.f)/960.f))};
    if (!s->started) {
        s->now=s->target;
        s->started=true;
    }
}

static inline float propagate(Propagation *s, float x, float *l, float *r, float *send) {
    Transmission *p=&s->now;
    const float rate=.0024f;
    p->door+=rate*(s->target.door-p->door);
    p->bend+=rate*(s->target.bend-p->bend);
    p->redirect+=rate*(s->target.redirect-p->redirect);
    p->distance+=rate*(s->target.distance-p->distance);
    if (!s->target.distance && p->distance<.0001f) p->distance=0;
    p->pan_l+=rate*(s->target.pan_l-p->pan_l);
    p->pan_r+=rate*(s->target.pan_r-p->pan_r);
    if (!s->target.door && p->door<.0001f) p->door=0;
    if (!s->target.bend && p->bend<.0001f) p->bend=0;
    if (!s->target.redirect && p->redirect<.0001f) p->redirect=0;
    if (p->redirect>0) {
        float amp=sqrtf(.5f*((*l)*(*l)+(*r)*(*r)));
        *l+=p->redirect*(copysignf(amp*p->pan_l,*l)-*l);
        *r+=p->redirect*(copysignf(amp*p->pan_r,*r)-*r);
    }
    /* At 44.1 kHz these poles are near 740 Hz and 2.8 kHz. Keep the
     * filters warm on clear paths. Close unobstructed sounds pass unchanged. */
    s->low+=.10f*(x-s->low);
    s->mid+=.33f*(x-s->mid);
    if (fabsf(s->low)<1e-18f) s->low=0;
    if (fabsf(s->mid)<1e-18f) s->mid=0;
    /* The guest already attenuates gain with distance. Apply only
     * additional air absorption and a relative rise in diffuse energy. */
    s->air+=.42f*(x-s->air);
    if (fabsf(s->air)<1e-18f) s->air=0;
    float air=x+.68f*p->distance*(s->air-x);
    float room=1.f+.29f*p->distance;
    if (!p->door && !p->bend) { *send=x*room; return air; }
    float low=s->low, mid=s->mid-low, high=x-s->mid;
    float direct=1-.56f*p->door;
    float corner=1-.54f*p->bend;
    float y=low+mid*(1-.82f*p->door)*(1-.56f*p->bend)
               +high*(1-.96f*p->door)*(1-p->bend);
    /* Preserve some diffuse energy without a bright unfiltered leak. */
    *send=y*room*(1-.25f*p->door)*(1-.18f*p->bend);
    return (y+(air-x)*(1-.96f*p->door)*(1-p->bend))*direct*corner;
}

static inline int16_t finish_sample(float x) {
    float over = fabsf(x)-26500.f;
    if (over > 0) x = copysignf(26500.f+6267.f*(over/(over+6267.f)),x);
    return (int16_t)lrintf(x);
}
