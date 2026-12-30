#pragma once
#include <math.h>
#include <stdbool.h>

// Soft preference for emitters ahead of the eye. Near lights retain
// peripheral influence even behind the player. Never use the camera
// frustum as an eligibility test for a reflected source.
static inline float panel_view_priority(float depth,float dist2) {
    float front=fminf(1,fmaxf(0,depth/sqrtf(dist2+128*128)+0.35f));
    float proximity=128*128/(dist2+128*128);
    return 0.16f+0.84f*(proximity+(1-proximity)*front*front*(3-2*front));
}

// One physical luminaire can be painted across several polygons. Keep
// individual shadow maps, but let coplanar neighbours share priority.
typedef struct {
    float center[3], size;
    float rgb[3], weight;
    float tangent[3], half_width;
    float bitangent[3], half_height;
} PanelLight;

enum { PANEL_FADE_STEPS = 8 };

static inline float panel_support(const PanelLight *a, const PanelLight *b) {
    float dx=b->center[0]-a->center[0], dy=b->center[1]-a->center[1], dz=b->center[2]-a->center[2];
    float d2=dx*dx+dy*dy+dz*dz;
    float reach=5.0f*(a->size+b->size);
    if (d2>=reach*reach) return 0;
    const float *u=a->tangent, *v=a->bitangent;
    float x=u[1]*v[2]-u[2]*v[1], y=u[2]*v[0]-u[0]*v[2], z=u[0]*v[1]-u[1]*v[0];
    if (fabsf(dx*x+dy*y+dz*z)>2.0f) return 0;
    u=b->tangent; v=b->bitangent;
    float alignment=x*(u[1]*v[2]-u[2]*v[1])+y*(u[2]*v[0]-u[0]*v[2])+z*(u[0]*v[1]-u[1]*v[0]);
    if (alignment<0.998f) return 0;
    float w=1.0f-d2/(reach*reach);
    return 0.32f*w*w;
}

// A slot leaving the shortlist keeps its own tile until its contribution
// reaches zero. Losing eligibility (closed door or room change) bypasses
// the transition. A second draw of the same game frame must not age it.
static inline unsigned panel_step(unsigned level, bool eligible, bool wanted, bool advance) {
    if (!eligible) return 0;
    if (!advance) return level;
    if (!wanted) return level ? level-1 : 0;
    return level<PANEL_FADE_STEPS ? level+1 : level;
}
