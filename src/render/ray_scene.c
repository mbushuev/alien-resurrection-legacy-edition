/* World-space triangle cache and threaded BVH. Geometry comes from the
 * actual PGXP draws. Only repeated observations of stationary surfaces
 * survive outside the view. Never reuse the previous room on a restore. */
#include "ray_scene.h"
#include <stdbool.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(sizeof(RayNode)==32 && sizeof(RayFace)==848, "ray SSBO layout");

enum { SETS = 2048, WAYS = 4 };
typedef struct {
    RayFace face;
    float center[3];
    uint64_t seen;
    unsigned repeats;
    bool large;
} Record;

// Keep the binning loop on compact metadata instead of walking the
// 848-byte materials at every level of the dynamic tree.
typedef struct { float lo[3], hi[3]; unsigned n; } Bin;
typedef struct { const RayFace *face; float center[3]; Bin box; } Item;
static struct {
    Record cache[SETS][WAYS];
    Item *active[RAY_LIMIT], items[RAY_LIMIT];
    unsigned count;
    struct { float lo[3], hi[3]; } doors[96];
    unsigned door_count;
    uint64_t frame;
    uint32_t epoch;
    float eye[3];
} R;

void ray_scene_reset(void) { memset(&R,0,sizeof R); }

void ray_scene_begin(uint32_t epoch, uint64_t frame, const float eye[3]) {
    float d2 = 0;
    for (int j=0; j<3; j++) d2 += (eye[j]-R.eye[j])*(eye[j]-R.eye[j]);
    if (R.epoch!=epoch || frame<R.frame || d2>1200*1200) ray_scene_reset();
    if (R.frame!=frame) R.count=0;
    R.door_count=0;
    R.epoch=epoch;
    R.frame=frame;
    memcpy(R.eye,eye,sizeof R.eye);
}

static bool near3(const float *a, const float *b) {
    return fabsf(a[0]-b[0])<0.7f && fabsf(a[1]-b[1])<0.7f && fabsf(a[2]-b[2])<0.7f;
}

static bool in_door(const float p[3]);

void ray_scene_add(const RayFace *f) {
    float center[3], span=0, d2=0;
    int base[3], step[3], choices[3];
    for (int j=0; j<3; ++j) {
        center[j]=f->a[j]+(f->ab[j]+f->ac[j])/3;
        float d=center[j]-R.eye[j];
        d2+=d*d;
        span+=f->ab[j]*f->ab[j]+f->ac[j]*f->ac[j];
        if (!isfinite(center[j]) || fabsf(center[j])>1e6f) return;
        base[j]=(int)roundf(center[j]/8);
        float offset=center[j]-base[j]*8;
        step[j]=offset>0 ? 1 : -1;
        // The inverse Q12 projection can put the same point across a
        // hash boundary. The near3 tests allow up to 7/6 centroid drift.
        choices[j]=fabsf(offset)>2.8f ? 2 : 1;
    }
    if (!isfinite(span) || d2>2100*2100 || span<4 || span>12000000) return;
    Record *r=NULL;
    for (int x=0;x<choices[0];++x)
    for (int y=0;y<choices[1];++y)
    for (int z=0;z<choices[2];++z) {
        uint32_t hash=(uint32_t)(base[0]+x*step[0])*73856093u ^
                      (uint32_t)(base[1]+y*step[1])*19349663u ^
                      (uint32_t)(base[2]+z*step[2])*83492791u;
        Record *set=R.cache[(hash^(hash>>16))&(SETS-1)];
        for (int i=0;i<WAYS;++i) {
            Record *p=set+i;
            if (!(x|y|z) && (!r || !p->repeats || p->seen<r->seen)) r=p;
            if (!p->repeats || !near3(f->a,p->face.a) ||
                !near3(f->ab,p->face.ab) || !near3(f->ac,p->face.ac)) continue;
            if (p->seen==R.frame) return;
            if (R.count==RAY_LIMIT) return;
            // Keep the first stationary plane. Lighting, UV animation and
            // palette changes continue to update even on a static mesh.
            if (p->repeats<255) p->repeats++;
            // At the retention threshold remember this was a door
            // even if its bounds later disappear at full travel.
            if (p->repeats==4 && p->large && in_door(center)) p->large=false;
            p->face.a[3]=f->a[3]; p->face.ab[3]=f->ab[3]; p->face.ac[3]=f->ac[3];
            memcpy(p->face.uv,f->uv,sizeof f->uv);
            memcpy(p->face.cut,f->cut,sizeof f->cut);
            memcpy(p->face.mask,f->mask,sizeof f->mask);
            memcpy(p->face.texel,f->texel,sizeof f->texel);
            p->seen=R.frame;
            ++R.count;
            return;
        }
    }
    if (!r || R.count==RAY_LIMIT || (r->repeats && r->seen==R.frame)) return;
    *r=(Record){.face=*f,.seen=R.frame,.repeats=1,.large=span>40*40};
    memcpy(r->center,center,sizeof center);
    ++R.count;
}

// Door wings are generated from live state before appending the raster
// stream. Keep the cached wall triangles, but never retain last frame's
// door (including the guest's differently subdivided copy).
void ray_scene_door(const RayFace *faces,unsigned count) {
    if (!count || R.door_count>=96) return;
    unsigned d=R.door_count++;
    for (int j=0;j<3;j++) {
        float l=faces[0].a[j],h=l;
        for (unsigned i=0;i<count;i++) {
            float a=faces[i].a[j], b=a+faces[i].ab[j], c=a+faces[i].ac[j];
            l=fminf(l,fminf(a,fminf(b,c)));
            h=fmaxf(h,fmaxf(a,fmaxf(b,c)));
        }
        R.doors[d].lo[j]=l-1.0f;
        R.doors[d].hi[j]=h+1.0f;
    }
    for (unsigned i=0;i<count;i++) ray_scene_add(faces+i);
}

static bool in_door(const float p[3]) {
    for (unsigned i=0;i<R.door_count;i++) {
        const float *lo=R.doors[i].lo,*hi=R.doors[i].hi;
        if (p[0]>=lo[0] && p[0]<=hi[0] && p[1]>=lo[1] && p[1]<=hi[1] &&
            p[2]>=lo[2] && p[2]<=hi[2]) return true;
    }
    return false;
}

// Depth-first layout. A miss can jump to the end of any subtree in
// one step. The integer part of hi.w is the first triangle plus one.
// An extra half marks complete cutout coverage. Negative
// lo.w gives the number in a leaf. No recursion on the GPU.
typedef struct {
    RayNode *node;
    RayFace *face;
    Item **active;
    unsigned used;
    bool immutable;
} Builder;

// The input is finite guest geometry (the local cache also rejects
// non-finite centres). Keep these comparisons inline on MinGW.
static inline float lower(float a,float b) { return a<b ? a : b; }
static inline float upper(float a,float b) { return a>b ? a : b; }

static Item *item(Item *r, const RayFace *f) {
    r->face=f;
    r->box.n=1;
    for (int j=0;j<3;j++) {
        float a=f->a[j], b=a+f->ab[j], c=a+f->ac[j];
        r->center[j]=a+(f->ab[j]+f->ac[j])/3;
        r->box.lo[j]=lower(a,lower(b,c));
        r->box.hi[j]=upper(a,upper(b,c));
    }
    return r;
}
static void merge(Bin *b, const Bin *a) {
    if (!a->n) return;
    if (!b->n) { *b=*a; return; }
    for (int k=0;k<3;k++) {
        if (a->lo[k]<b->lo[k]) b->lo[k]=a->lo[k];
        if (a->hi[k]>b->hi[k]) b->hi[k]=a->hi[k];
    }
    b->n+=a->n;
}
static float cost(const Bin *b) {
    float x=b->hi[0]-b->lo[0], y=b->hi[1]-b->lo[1], z=b->hi[2]-b->lo[2];
    return (x*y+x*z+y*z)*b->n;
}
static void partition_plane(Item **r,unsigned n,const float *lo,const float *hi,
                            int *axis, float *pivot) {
    enum { BINS=8 };
    Bin bins[3][BINS]={0};
    float best=1e30f, scale[3];
    for (int j=0;j<3;j++)
        scale[j]=hi[j]>lo[j] ? BINS/(hi[j]-lo[j]) : 0;
    for (unsigned i=0;i<n;i++) {
        for (int j=0;j<3;j++) {
            unsigned k=(unsigned)((r[i]->center[j]-lo[j])*scale[j]);
            merge(&bins[j][k<BINS ? k : BINS-1],&r[i]->box);
        }
    }
    for (int j=0;j<3;j++) {
        if (!scale[j]) continue;
        Bin left={0}, right={0};
        float suffix[BINS];
        for (int i=BINS-1;i>0;i--) {
            merge(&right,&bins[j][i]);
            suffix[i]=cost(&right);
        }
        for (int i=1;i<BINS;i++) {
            merge(&left,&bins[j][i-1]);
            float v=cost(&left)+suffix[i];
            if (v<best && left.n && left.n<n) {
                best=v;
                *axis=j;
                *pivot=lo[j]+i/scale[j];
            }
        }
    }
}

static unsigned split(Builder *dst, unsigned first, unsigned end, unsigned depth) {
    unsigned id=dst->used++;
    RayNode *node=dst->node+id;
    for (int j=0;j<3;++j) { node->lo[j]=1e8f; node->hi[j]=-1e8f; }
    if (end-first<=3) {
        uint32_t opaque=UINT32_MAX;
        for (unsigned i=first;i<end;++i) {
            const RayFace *f=dst->active[i]->face;
            dst->face[i]=*f;
            for (int k=0;k<128;k++) opaque&=f->cut[k];
            for (int j=0;j<3;++j) {
                const Bin *box=&dst->active[i]->box;
                node->lo[j]=lower(node->lo[j],box->lo[j]-0.015f);
                node->hi[j]=upper(node->hi[j],box->hi[j]+0.015f);
            }
        }
        node->lo[3]=-(float)(end-first);
        // Preserve the integer face offset for shading. Binary
        // shadow queries can skip UV and mask fetches on solid leaves.
        node->hi[3]=(float)(first+1)+(opaque==UINT32_MAX ? 0.5f : 0.0f);
        return id;
    }
    float lo[3]={1e8f,1e8f,1e8f}, hi[3]={-1e8f,-1e8f,-1e8f};
    for (unsigned i=first;i<end;++i)
        for (int j=0;j<3;++j) {
            float x=dst->active[i]->center[j];
            if (x<lo[j]) lo[j]=x;
            if (x>hi[j]) hi[j]=x;
        }
    int axis=0;
    for (int j=1;j<3;++j) if (hi[j]-lo[j]>hi[axis]-lo[axis]) axis=j;
    unsigned mid=first;
    float pivot=0.5f*(lo[axis]+hi[axis]);
    if (end-first>=(dst->immutable ? 8u : 12u))
        partition_plane(dst->active+first,end-first,lo,hi,&axis,&pivot);
    for (unsigned i=first;i<end;++i) {
        Item *r=dst->active[i];
        if (r->center[axis]<pivot) { dst->active[i]=dst->active[mid]; dst->active[mid++]=r; }
    }
    if (mid==first || mid==end || depth>=22) mid=(first+end)/2;
    unsigned left=split(dst,first,mid,depth+1);
    unsigned right=split(dst,mid,end,depth+1);
    for (int j=0;j<3;++j) {
        node->lo[j]=lower(dst->node[left].lo[j],dst->node[right].lo[j]);
        node->hi[j]=upper(dst->node[left].hi[j],dst->node[right].hi[j]);
    }
    node->lo[3]=(float)dst->used;
    node->hi[3]=0;
    return id;
}

RayFace *ray_scene_staging(void) {
    static RayFace moving[RAY_LIMIT];
    return moving;
}

unsigned ray_scene_index(RayNode *nodes, RayFace *dst, const RayFace *faces, unsigned count, bool immutable) {
    if (!count || count > SECTION_LIMIT) return 0;
    // Keep hot per-frame work out of the system allocator.
    if (!immutable && count>RAY_LIMIT) return 0;
    RayFace *source=immutable ? malloc(count*sizeof *source) : ray_scene_staging();
    Item *items=immutable ? malloc(count*sizeof *items) : R.items;
    Item **active=immutable ? malloc(count*sizeof *active) : R.active;
    if (immutable && (!source || !items || !active)) {
        free(source);
        free(items);
        free(active);
        return 0;
    }
    // The section builder uses the same array for input and output.
    if (source!=faces) memcpy(source,faces,count*sizeof *source);
    for (unsigned i=0;i<count;++i) active[i]=item(items+i,source+i);
    Builder builder={nodes,dst,active,0,immutable};
    split(&builder,0,count,0);
    if (immutable) { free(source); free(items); free(active); }
    return builder.used;
}

size_t ray_scene_build(RayTree *dst, unsigned *nodes, unsigned *retained) {
    Builder builder={dst->node,dst->face,R.active,0,false};
    unsigned count=0;
    for (unsigned i=0; i<SETS; ++i)
        for (unsigned j=0; j<WAYS; ++j) {
            Record *p=&R.cache[i][j];
            if (p->repeats && p->seen==R.frame) {
                R.active[count]=item(R.items+count,&p->face);
                count++;
            }
        }
    for (unsigned i=0; i<SETS && count<RAY_LIMIT; ++i)
        for (unsigned j=0; j<WAYS && count<RAY_LIMIT; ++j) {
            Record *p=&R.cache[i][j];
            if (!p->large || p->repeats<4 || p->seen==R.frame || R.frame-p->seen>360) continue;
            float d2=0;
            for (int k=0;k<3;++k) {
                float d=R.eye[k]-p->center[k]; d2+=d*d;
            }
            if (d2<1400*1400 && !in_door(p->center) && ((unsigned)p->face.a[3]>>24)!=2) {
                R.active[count]=item(R.items+count,&p->face);
                count++;
            }
        }
    if (count) split(&builder,0,count,0);
    *nodes=builder.used;
    *retained=count-R.count;
    return count ? offsetof(RayTree,face)+count*sizeof(RayFace) : 0;
}
