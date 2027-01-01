#pragma once
#include <stdbool.h>
#include <math.h>
#include <string.h>

// Keep the record stride and capacity in sync with Fixtures in reflection.frag.
typedef struct {
    float center[3], size;
    float rgb[3], weight;
    float tangent[3], half_width;
    float bitangent[3], half_height;
} PanelLight;

enum { PANEL_COLS = 8, PANEL_TILE = 256, PANEL_CACHE = 256, PANEL_FADE_STEPS = 8 };

// Each active fixture owns a tile. Round up only on growth, so moving
// between connected rooms does not continually recreate the depth atlas.
static inline unsigned panel_rows(unsigned count) {
    unsigned rows=4;
    while (rows*PANEL_COLS<count && rows*PANEL_COLS<PANEL_CACHE) rows*=2;
    return rows;
}

// No ranking by view direction. Eligibility is independent for each lamp.
// Do not advance the fade twice when a frame is drawn in several batches.
static inline unsigned panel_step(unsigned level, bool eligible, bool fresh, bool advance) {
    if (!eligible) return 0;
    if (!level) return fresh ? PANEL_FADE_STEPS : 1;
    return advance && level<PANEL_FADE_STEPS ? level+1 : level;
}

// Each display page can keep its original projection while the next page
// is being built. Only the immutable section uses persistent depth.
// Live lights keep their own shade, weight and source order.
typedef struct {
    unsigned generation, count;
    float view[PANEL_CACHE][16];
} PanelProjections;

// Return the first tile that must be rasterized. Zero means clear the
// atlas. Inactive projections may be evicted, never active emitters.
static inline unsigned panel_assign(PanelProjections *a,unsigned slots,unsigned generation,
                                    const float views[][16],unsigned count,unsigned *tiles) {
    unsigned first=a->generation==generation ? a->count : 0;
    unsigned end=first;
    for (unsigned i=0;i<count;i++) {
        unsigned slot=0;
        while (slot<end && memcmp(a->view[slot],views[i],sizeof views[i])) slot++;
        if (slot==end) {
            if (end==slots) {
                first=0;
                end=count;
                memcpy(a->view,views,count*sizeof views[0]);
                for (unsigned j=0;j<count;j++) tiles[j]=j;
                break;
            }
            memcpy(a->view[end++],views[i],sizeof views[i]);
        }
        tiles[i]=slot;
    }
    a->generation=generation;
    a->count=end;
    return first;
}

// The same live geometry can only reuse its depth when all shadow
// projections still address the same tiles on this display page.
static inline bool panel_projection_match(const PanelProjections *a,unsigned generation,
                                           const float views[][16],unsigned count,const unsigned *tiles) {
    if (a->generation!=generation) return false;
    for (unsigned i=0;i<count;i++)
        if (tiles[i]>=a->count || memcmp(a->view[tiles[i]],views[i],sizeof views[i])) return false;
    return true;
}

// A conservative volume containing every possible receiver in reflection.frag.
// The farthest receiver has range 6.1 and at most 5% plane correction.
// The lamp footprint reaches 3.8 units, even for grazing glossy lobes.
typedef struct { float dx,dy,metric_y,far_z,radius; } PanelFrustum;

static inline PanelFrustum panel_frustum(const float rect[4],const float cam[4],
                                         float metric_y,float inv_fade) {
    if (!(inv_fade>0 && cam[2]>0 && cam[3]>0 && metric_y>0)) return (PanelFrustum){0};
    float dx=fmaxf(fabsf(rect[0]-cam[0]),fabsf(rect[0]+rect[2]-cam[0]))/cam[2];
    float dy=fmaxf(fabsf(rect[1]-cam[1]),fabsf(rect[1]+rect[3]-cam[1]))*metric_y/cam[3];
    return (PanelFrustum){dx,dy,metric_y,6.41f/inv_fade,3.801f/inv_fade};
}

// This test is exclusively for the direct panel resolve. It never prunes
// shadow casters, the path tracer or off-camera sources from the scene.
static inline bool panel_reaches(PanelFrustum f,const PanelLight *l,const float normal[3]) {
    if (!(f.radius>0)) return true;
    float x=l->center[0],y=l->center[1]*f.metric_y,z=l->center[2];
    float lo=fmaxf(0,z-f.radius),hi=fminf(f.far_z,z+f.radius);
    if (hi<lo || fabsf(x)>z*f.dx+f.radius*sqrtf(1+f.dx*f.dx) ||
                 fabsf(y)>z*f.dy+f.radius*sqrtf(1+f.dy*f.dy)) return false;
    // local.z > .4 * max(abs(local.xy)) must hold. Maximize each
    // half-plane over the truncated view pyramid including its near end.
    for (int i=0;i<4;i++) {
        const float *axis=i<2 ? l->tangent : l->bitangent;
        float a=(i&1) ? .4f : -.4f;
        float nx=normal[0]+a*axis[0],ny=normal[1]+a*axis[1],nz=normal[2]+a*axis[2];
        float upper=nz+fabsf(nx)*f.dx+fabsf(ny)*f.dy;
        if (x*nx+y*ny+z*nz>upper*(upper>0 ? hi : lo)+.001f*f.radius) return false;
    }
    return true;
}
