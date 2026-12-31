// cc -std=c11 -O2 -Isrc/render tools/validation/test_panel_bounds.c -lm
#include "panel_bounds.h"
#include <assert.h>
#include <stdio.h>

static unsigned seed=123;
static float random_unit(void) {
    seed=seed*1664525u+1013904223u;
    return (float)(seed>>8)*(1.f/8388608.f)-1;
}

// Check all three vertices against every homogeneous clip plane. A group
// containing even a single potentially visible triangle must be retained.
static int visible(const RayFace *f, const float m[16]) {
    unsigned outside=31;
    for (unsigned i=0;i<3;i++) {
        float x=m[12], y=m[13], w=m[15];
        for (int j=0;j<3;j++) {
            float a=f->a[j]+(i==0?0:i==1?f->ab[j]:f->ac[j]);
            x+=a*m[4*j];
            y+=a*m[4*j+1];
            w+=a*m[4*j+3];
        }
        outside &= (x>w) | ((x < -w)<<1) | ((y>w)<<2) | ((y < -w)<<3) | ((w<m[14])<<4);
    }
    return !outside;
}

// The minimum in panel_min.frag covers 16x16 texels for each 8x8
// block. Every possible PCF tap, including a clipped ring at an atlas
// seam, must be inside this region and below the early rejection bound.
static void check_blocker_bound(void) {
    for (int i=0;i<60000;i++) {
        float x=i<256 ? i : 127.5f+128*random_unit();
        float y=i<256 ? i-.5f : 127.5f+128*random_unit();
        int bx=(int)fminf(255,fmaxf(0,x))/8*8;
        int by=(int)fminf(255,fmaxf(0,y))/8*8;
        float q=exp2f(-7.f+7.f*random_unit());
        float sx=q*random_unit()*1.31f, sy=q*random_unit()*1.31f;
        float limit=q*1.043f+4.5f*(fabsf(sx)+fabsf(sy));
        float eps=q*(.0025f+fminf(.018f,.16f*q))+.16f*sqrtf(sx*sx+sy*sy);
        // The actual disk offsets are inside the square of extremes.
        for (int j=0;j<4;j++) {
            float e=.91f*(.58f+2.65f);
            int u=(int)fminf(254.999f,fmaxf(0,x+((j&1)?e:-e)));
            int v=(int)fminf(254.999f,fmaxf(0,y+((j&2)?e:-e)));
            assert(u>=bx-4 && u+1<bx+12 && v>=by-4 && v+1<by+12);
            for (int k=0;k<4;k++) {
                float plane=q+sx*(u+(k&1)-x)+sy*(v+(k>>1)-y);
                assert(plane+2*eps<limit);
            }
        }
    }
}

int main(void) {
    check_blocker_bound();
    PanelBounds boxes[(RAY_LIMIT+PANEL_GROUP-1)/PANEL_GROUP]={0};
    PanelSpan spans[2];
    float m[16]={.4f,0,0,0,0,-.4f,0,0,0,0,0,1,0,0,1,0};
    assert(!panel_spans(boxes,0,m,spans));
    for (unsigned i=0;i<RAY_LIMIT/PANEL_GROUP;i++) boxes[i].center[2]=-20;
    assert(!panel_spans(boxes,RAY_LIMIT,m,spans));
    boxes[1].center[2]=boxes[7].center[2]=10;
    assert(panel_spans(boxes,7*PANEL_GROUP+1,m,spans)==2);
    assert(spans[0].start==PANEL_GROUP && spans[0].count==PANEL_GROUP);
    assert(spans[1].start==7*PANEL_GROUP && spans[1].count==1);
    RayFace group[PANEL_GROUP]={0};
    unsigned rejected=0;
    for (unsigned t=0;t<12000;t++) {
        unsigned count=1+t%PANEL_GROUP;
        for (int j=0;j<3;j++) {
            float center=32000*random_unit();
            for (unsigned i=0;i<count;i++) {
                group[i].a[j]=center+100*random_unit();
                group[i].ab[j]=200*random_unit();
                group[i].ac[j]=200*random_unit();
            }
        }
        for (int j=0;j<16;j++) m[j]=random_unit();
        // Include near tangencies and emitters inside the group.
        for (int j=0;j<4;j++) {
            m[12+j]=600*random_unit();
            for (int k=0;k<3;k++) m[12+j]-=group[0].a[k]*m[4*k+j];
        }
        m[14]=1;
        panel_bounds(boxes,group,count);
        if (!panel_intersects(boxes,m)) {
            for (unsigned i=0;i<count;i++) assert(!visible(&group[i],m));
            rejected++;
        }
    }
    assert(rejected>1000);
    printf("PASS, %u of 12000 groups rejected conservatively\n",rejected);
    return 0;
}
