#include "panel_priority.h"
#include <assert.h>

static void check_tiles(void) {
    PanelProjections a={0};
    unsigned slots[PANEL_CACHE];
    float views[PANEL_CACHE][16]={{0}};
    for (unsigned i=0;i<PANEL_CACHE;i++) views[i][13]=(float)i;
    assert(!panel_assign(&a,128,1,views,123,slots));
    // Blink one lamp and reorder another. Both still use the same depth.
    views[0][13]=91;
    assert(panel_assign(&a,128,1,views,122,slots)==123);
    assert(slots[0]==91 && slots[91]==91 && slots[121]==121);
    assert(panel_projection_match(&a,1,views,122,slots));
    assert(!panel_projection_match(&a,2,views,122,slots));
    // Same number of emitters but a different tile or projected lamp.
    slots[1]=slots[0];
    assert(!panel_projection_match(&a,1,views,122,slots));
    slots[1]=PANEL_CACHE;
    assert(!panel_projection_match(&a,1,views,122,slots));
    slots[1]=1;
    assert(panel_projection_match(&a,1,views,122,slots));
    views[0][13]=0;
    assert(!panel_projection_match(&a,1,views,122,slots));
    assert(panel_assign(&a,128,1,views,128,slots)==123);
    assert(slots[0]==0 && a.count==128);
    views[1][15]=.01f;
    assert(!panel_assign(&a,128,1,views,119,slots));
    assert(a.count==119 && a.view[slots[1]][15]==.01f);
    assert(!panel_assign(&a,PANEL_CACHE,2,views,PANEL_CACHE,slots));
    for (unsigned i=0;i<PANEL_CACHE;i++) assert(!memcmp(a.view[slots[i]],views[i],sizeof views[i]));
}

static unsigned seed=231;
static float sample(void) {
    seed=seed*1664525u+1013904223u;
    return (seed>>8)*(1.f/16777216.f);
}

static void check_frustum(void) {
    const float rect[4]={0,0,384,240},cam[4]={192,120,384,384};
    PanelFrustum f=panel_frustum(rect,cam,1,1);
    PanelLight l={.tangent={1,0,0},.bitangent={0,1,0},.center={0,0,-2}};
    const float n[3]={0,0,1};
    assert(panel_reaches(f,&l,n)); // behind the player, facing the room
    l.center[2]=-4;
    assert(!panel_reaches(f,&l,n));
    assert(panel_reaches(panel_frustum(rect,cam,1,0),&l,n));
    for (int i=0;i<50000;i++) {
        float m=.6f+sample();
        float r[4]={sample()*7,sample()*20,360+24*sample(),200+40*sample()};
        float c[4]={156+80*sample(),90+54*sample(),135+400*sample(),150+380*sample()};
        float scale=200+4000*sample();
        f=panel_frustum(r,c,m,1/scale);
        float x=(r[0]+r[2]*sample()-c[0])/c[2];
        float y=(r[1]+r[3]*sample()-c[1])/c[3];
        float z=scale*6.1f*sample()/sqrtf(1+x*x+y*y)*(0.95f+.1f*sample());
        float point[]={x*z,y*z*m,z};
        float yaw=6.28f*sample(),pitch=6.28f*sample();
        float axis[]={cosf(yaw)*cosf(pitch),sinf(pitch),sinf(yaw)*cosf(pitch)};
        l=(PanelLight){.tangent={sinf(yaw),0,-cosf(yaw)},
                       .bitangent={-cosf(yaw)*sinf(pitch),cosf(pitch),-sinf(yaw)*sinf(pitch)}};
        // Generate only receivers within both exact shader half-angles.
        float a=4.999f*(sample()-.5f),b=4.999f*(sample()-.5f);
        float d=scale*3.8f*sample()/sqrtf(1+a*a+b*b);
        for (int j=0;j<3;j++) l.center[j]=point[j]-d*(axis[j]+l.tangent[j]*a+l.bitangent[j]*b);
        l.center[1]/=m;
        assert(panel_reaches(f,&l,axis));
    }
}

int main(void) {
    check_tiles();
    check_frustum();
    assert(sizeof(PanelLight)==64);
    assert(panel_rows(24)==4 && panel_rows(25)==4 && panel_rows(32)==4);
    assert(panel_rows(33)==8 && panel_rows(124)==16 && panel_rows(129)==32);
    unsigned level[PANEL_CACHE]={0};
    for (unsigned n=0;n<=PANEL_CACHE;n++) {
        unsigned rows=panel_rows(n);
        assert(rows>=4 && rows*PANEL_COLS>=n);
        assert(!(rows & (rows-1)) && rows*PANEL_TILE<=8192);
        for (unsigned i=0;i<n;i++) {
            level[i]=panel_step(level[i],true,i+1==n,true);
            assert(level[i]==PANEL_FADE_STEPS);
            assert(i/PANEL_COLS<rows);
        }
    }
    // Closing one door removes just that fixture, including on a split draw.
    level[24]=panel_step(level[24],false,false,false);
    assert(level[24]==0 && level[23]==PANEL_FADE_STEPS && level[25]==PANEL_FADE_STEPS);
    for (unsigned i=1;i<=PANEL_FADE_STEPS;i++) {
        level[24]=panel_step(level[24],true,false,true);
        assert(level[24]==i && panel_step(i,true,false,false)==i);
    }
    return 0;
}
