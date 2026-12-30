#pragma once
#include "ray_scene.h"
#include <math.h>

// Consecutive groups retain the original FaceBlock order. Test against
// the light frustum, never the camera: offscreen actors still cast shadows.
enum { PANEL_GROUP = 32 };
typedef struct { float center[3], radius[3]; } PanelBounds;

static inline void panel_bounds(PanelBounds *box, const RayFace *faces, unsigned count) {
    float lo[3], hi[3];
    for (int j=0;j<3;j++) lo[j]=hi[j]=faces->a[j];
    for (unsigned i=0;i<count;i++) {
        const RayFace *f=faces+i;
        for (int j=0;j<3;j++) {
            float a=f->a[j], b=a+f->ab[j], c=a+f->ac[j];
            float low=a<b?a:b, high=a>b?a:b;
            if (c<low) low=c;
            if (c>high) high=c;
            if (low<lo[j]) lo[j]=low;
            if (high>hi[j]) hi[j]=high;
        }
    }
    for (int j=0;j<3;j++) {
        box->center[j]=(hi[j]+lo[j])*.5f;
        box->radius[j]=(hi[j]-lo[j])*.5f;
    }
}

// Projection from panel_shadows, column-major, constant clip Z. The
// largest W and smallest absolute X,Y are conservative even for boxes
// crossing the emitter. Keep a margin for CPU/GPU rounding near seams.
static inline bool panel_intersects(const PanelBounds *box, const float m[16]) {
    float x=m[12],y=m[13],w=m[15],dx=0,dy=0,dw=0;
    for (int j=0;j<3;j++) {
        float c=box->center[j], r=box->radius[j];
        x+=m[4*j]*c;
        y+=m[4*j+1]*c;
        w+=m[4*j+3]*c;
        dx+=fabsf(m[4*j])*r;
        dy+=fabsf(m[4*j+1])*r;
        dw+=fabsf(m[4*j+3])*r;
    }
    float maxw=w+dw+1.0f;
    return !(maxw<m[14] || fabsf(x)>maxw+dx || fabsf(y)>maxw+dy);
}

// Preserve order and indices, and coalesce short gaps. Split only the
// widest empty interval to bound the command count even for a fragmented
// set of visible actors. The final group can be shorter than PANEL_GROUP.
typedef struct { unsigned start, count; } PanelSpan;
static inline unsigned panel_spans(const PanelBounds *boxes, unsigned faces,
                                   const float m[16], PanelSpan spans[2]) {
    unsigned start=faces,end=0,split=0,gap=0;
    for (unsigned i=0; i<faces; i+=PANEL_GROUP) {
        if (!panel_intersects(&boxes[i/PANEL_GROUP],m)) continue;
        if (!end) start=i;
        else if (i-end>gap) {
            gap=i-end;
            split=end;
        }
        end=i+PANEL_GROUP;
    }
    if (!end) return 0;
    if (end>faces) end=faces;
    if (gap>=4*PANEL_GROUP) {
        spans[0]=(PanelSpan){start,split-start};
        spans[1]=(PanelSpan){split+gap,end-(split+gap)};
        return 2;
    }
    spans[0]=(PanelSpan){start,end-start};
    return 1;
}
