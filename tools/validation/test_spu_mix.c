/* cc -O2 tools/validation/test_spu_mix.c -lm -o test_spu_mix */
#include "../../src/hw/spu_mix.h"
#include <assert.h>
#include <stdio.h>

static void impulse(float x, float y, float z, float *l, float *r) {
    SpatialVoice v = {.owner=1};
    spatial_target(&v,x,y,z);
    for (int i=-1500; i<64; i++) {
        float a=0,b=0;
        spatial_mix(&v,i==0,&a,&b);
        if (i>=0) { l[i]=a; r[i]=b; }
    }
}

int main(void) {
    assert(cubic_sample(-1,0,1,2,.25f)==.25f);
    assert(cubic_sample(-4,7,9,17,0)==7 && cubic_sample(-4,7,9,17,1)==9);
    int last=0;
    for (int i=0; i<=1000000; i+=10) {
        int x=finish_sample(i);
        assert(x>=last && x<=32767 && finish_sample(-i)==-x);
        last=x;
    }
    float l[64],r[64],a[64],b[64];
    impulse(1,0,0,l,r);
    impulse(-1,0,0,a,b);
    int delay=0;
    for (int i=0; i<64; i++) {
        assert(l[i]==b[i] && r[i]==a[i]);
        if (fabsf(l[i])>fabsf(l[delay])) delay=i;
    }
    assert(delay>=27 && delay<=30 && r[0]>.8f);
    impulse(0,0,1,l,r);
    impulse(0,0,-1,a,b);
    assert(l[0]==r[0] && a[0]==b[0] && a[0]<l[0]);
    impulse(0,-1,1,l,r);
    impulse(0,1,1,a,b);
    assert(fabsf(l[2]-a[2])>.01f);
    Room room={0};
    float early=0,late=0;
    for (int i=0; i<44100*4; ++i) {
        float x,y;
        room_tick(&room,i==0,0,&x,&y);
        if (i<1283) assert(x==0 && y==0);
        if (i<44100) early+=x*x+y*y;
        if (i>=44100*3) late+=x*x+y*y;
    }
    assert(early>.1f && late<early*1e-8f);
    printf("SPU interpolation, limiting, spatial symmetry, elevation, rear and decay OK. Delay %d samples, tail %.3g\n",delay,late/early);
}
