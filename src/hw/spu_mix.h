/* Host audio effects. Keep this history out of the PS1 register file
 * and save payload. All samples use the original 44100 Hz SPU clock. */
#pragma once
#include <math.h>
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    float history[64], shadow[2];
    float side, elevation, rear, delay, level;
    float target_side, target_elevation, target_rear, target_delay;
    unsigned cursor;
    uint32_t owner;
} SpatialVoice;

typedef struct {
    float taps[4][3163], damp[4];
    int pos[4];
} Room;

static inline float cubic_sample(float a, float b, float c, float d, float t) {
    return b + .5f*t*((c-a)+t*((2*a-5*b+4*c-d)+t*(3*(b-c)+d-a)));
}

static inline float delayed(const SpatialVoice *v, float samples) {
    unsigned n = (unsigned)samples;
    unsigned k = v->cursor-1-n;
    float a = v->history[k&63];
    return a+(samples-n)*(v->history[(k-1)&63]-a);
}

/* Analytic, non-personalized HRTF. A spherical head gives the interaural
 * delay, then a far-ear shelf and two short pinna paths shape the spectrum.
 * View X points right, view Y down, view Z forward. */
static inline void spatial_target(SpatialVoice *v, float x, float y, float z) {
    float norm = sqrtf(x*x+y*y+z*z);
    if (!(norm > .001f)) { v->owner = 0; return; }
    float s = fminf(1, fmaxf(-1, x/norm));
    v->target_side = s;
    v->target_elevation = -y/norm;
    v->target_rear = fmaxf(0,-z/norm);
    v->target_delay = (44100.f*.0875f/343.f)*(s+asinf(s));
    if (v->level == 0) {
        v->side = s;
        v->elevation = v->target_elevation;
        v->rear = v->target_rear;
        v->delay = v->target_delay;
    }
}

static inline void spatial_mix(SpatialVoice *v, float sample, float *l, float *r) {
    v->history[v->cursor&63] = sample;
    v->cursor++;
    if (!v->owner && v->level < .0001f) { v->level=0; return; }
    v->level += .012f*((v->owner ? 1.f : 0.f)-v->level);
    v->side += .004f*(v->target_side-v->side);
    v->delay += .004f*(v->target_delay-v->delay);
    v->elevation += .004f*(v->target_elevation-v->elevation);
    v->rear += .004f*(v->target_rear-v->rear);
    float ear[2];
    for (int i=0; i<2; ++i) {
        float sign = i ? -1.f : 1.f;
        float far = fmaxf(0,sign*v->side);
        float dt = fmaxf(0,sign*v->delay);
        float dry = delayed(v,dt);
        float shape = dry - (.16f+.16f*v->rear)*delayed(v,dt+3.1f-1.15f*v->elevation)
                    + (.08f+.09f*v->rear)*delayed(v,dt+7.f+2.f*v->elevation);
        v->shadow[i] += .22f*(shape-v->shadow[i]);
        shape += (.72f*far+.22f*v->rear)*(v->shadow[i]-shape);
        ear[i] = shape*(1.f-.28f*sign*v->side);
    }
    *l += v->level*(ear[0]-*l);
    *r += v->level*(ear[1]-*r);
}

/* Four unequal delays (29..72 ms), orthonormal Hadamard feedback,
 * low-pass losses in the return path. Inputs are the guest's effect sends. */
static inline void room_tick(Room *room, float in_l, float in_r, float *l, float *r) {
    static const int length[] = {1283,1747,2411,3163};
    float *d = room->damp;
    for (int i=0; i<4; ++i) {
        d[i] += .52f*(room->taps[i][room->pos[i]]-d[i]);
        if (fabsf(d[i]) < 1e-18f) d[i] = 0;
    }
    float a=d[0]+d[1], b=d[0]-d[1], c=d[2]+d[3], e=d[2]-d[3];
    float mix[4] = {in_l+.36f*(a+c),in_r+.36f*(b+e),in_r+.36f*(a-c),-in_l+.36f*(b-e)};
    for (int i=0; i<4; ++i) {
        room->taps[i][room->pos[i]]=mix[i];
        if (++room->pos[i]==length[i]) room->pos[i]=0;
    }
    *l = .31f*(a-e);
    *r = .31f*(b+c);
}

static inline int16_t finish_sample(float x) {
    float over = fabsf(x)-26500.f;
    if (over > 0) x = copysignf(26500.f+6267.f*(over/(over+6267.f)),x);
    return (int16_t)lrintf(x);
}
