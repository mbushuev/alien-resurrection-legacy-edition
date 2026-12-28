/* Run with ray_scene.c and -Isrc/render. No SDL or private assets. */
#include <assert.h>
#include <math.h>
#include <stddef.h>
#include "ray_scene.h"

static RayTree tree;
static unsigned count, leaves;

static unsigned visit(unsigned id) {
    assert(id < count);
    const RayNode *n=tree.node+id;
    for (int j=0;j<3;j++) assert(n->lo[j]<=n->hi[j]);
    if (n->lo[3]>0) {
        unsigned next=visit(visit(id+1));
        assert(next==(unsigned)n->lo[3]);
        return next;
    }
    unsigned start=(unsigned)n->hi[3]-1, size=(unsigned)-n->lo[3];
    assert(start==leaves && size>=1 && size<=3 && start+size<=RAY_LIMIT);
    leaves+=size;
    for (unsigned i=start;i<leaves;i++) {
        const RayFace *f=tree.face+i;
        for (int j=0;j<3;j++) {
            float p=f->a[j], q=p+f->ab[j], r=p+f->ac[j];
            assert(n->lo[j]<=fminf(p,fminf(q,r)));
            assert(n->hi[j]>=fmaxf(p,fmaxf(q,r)));
        }
    }
    return id+1;
}

static unsigned build(unsigned retained) {
    unsigned old;
    size_t bytes=ray_scene_build(&tree,&count,&old);
    assert(old==retained && count<RAY_NODES);
    leaves=0;
    if (!count) assert(!bytes);
    else {
        assert(visit(0)==count);
        assert(bytes==offsetof(RayTree,face)+leaves*sizeof(RayFace));
    }
    return leaves;
}

int main(void) {
    const float eye[3]={0}, warp[3]={0,0,1800};
    RayFace wall={.ab={100},.ac={0,70}};
    RayFace moving={.ab={10},.ac={0,10}};
    for (int i=1;i<=5;i++) {
        ray_scene_begin(1,i,eye);
        moving.a[2]=i*10;
        wall.texel[0]=i;
        ray_scene_add(&wall);
        ray_scene_add(&wall);
        ray_scene_add(&moving);
        assert(build(0)==2);
    }
    ray_scene_begin(1,6,eye);
    assert(build(1)==1 && tree.face[0].texel[0]==5);
    // Opposite sides of a hash boundary still represent a single face.
    RayFace boundary={.ab={96},.ac={0,70}};
    boundary.a[0]=3.9f;
    ray_scene_add(&boundary);
    boundary.a[0]=4.1f;
    ray_scene_add(&boundary);
    assert(build(1)==2);
    ray_scene_begin(1,7,warp);
    assert(build(0)==0);
    ray_scene_begin(1,8,eye);
    assert(build(0)==0);
    for (int i=0;i<10000;i++) {
        wall.a[0]=i%100*8;
        wall.a[1]=i/100*8;
        ray_scene_add(&wall);
    }
    assert(build(0)==RAY_LIMIT);
    ray_scene_begin(2,8,eye);
    assert(build(0)==0);
    for (int i=9;i<=13;i++) {
        ray_scene_begin(2,i,eye);
        ray_scene_add(&wall);
    }
    ray_scene_begin(2,400,eye);
    assert(build(0)==0);
    // A single uncovered texel in any triangle requires a real UV
    // test for the leaf. The integer range must never move.
    RayFace pair[2]={wall,moving};
    for (int i=0;i<2;++i)
        for (int j=0;j<128;++j) pair[i].cut[j]=UINT32_MAX;
    for (int mode=0;mode<2;++mode) {
        assert(ray_scene_index(tree.node,tree.face,pair,2,mode)==1);
        assert(tree.node[0].hi[3]==1.5f);
        pair[1].cut[127]^=1u<<31;
        assert(ray_scene_index(tree.node,tree.face,pair,2,mode)==1);
        assert(tree.node[0].hi[3]==1.0f);
        pair[1].cut[127]^=1u<<31;
    }
    // Dynamic models build directly in staging. Reusing the same storage
    // for a following in-place sprite index must not corrupt the first tree.
    RayFace *stage=ray_scene_staging();
    enum { SAMPLES=37 };
    for (unsigned i=0;i<SAMPLES;i++) {
        stage[i]=pair[i&1];
        stage[i].a[0]=(float)((i*13)%SAMPLES)*4-70;
        stage[i].ab[1]=-(float)i;
        stage[i].cut[17]=i;
        stage[i].texel[63]=i+100;
    }
    count=ray_scene_index(tree.node,tree.face,stage,SAMPLES,false);
    leaves=0;
    assert(visit(0)==count && leaves==SAMPLES);
    RayFace *next=tree.face+SAMPLES;
    next[0]=pair[0];
    next[1]=pair[1];
    assert(ray_scene_index(tree.node+count,next,next,2,false)==1);
    bool seen[SAMPLES]={false};
    for (unsigned i=0;i<SAMPLES;i++) {
        const RayFace *f=tree.face+i;
        unsigned id=f->cut[17];
        assert(id<SAMPLES && !seen[id]);
        assert(f->texel[63]==id+100 && f->ab[1]==-(float)id);
        seen[id]=true;
    }
    return 0;
}
