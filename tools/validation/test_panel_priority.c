#include "panel_priority.h"
#include <assert.h>

int main(void) {
    // A rear light may still reach visible floor. Turning towards it
    // raises the priority smoothly and the eye itself is well defined.
    float rear=panel_view_priority(-800,800*800);
    float side=panel_view_priority(0,800*800);
    float front=panel_view_priority(800,800*800);
    assert(rear>0 && rear<side && side<front && front<=1);
    assert(panel_view_priority(-80,80*80)>rear);
    assert(panel_view_priority(0,0)==1);
    for (int z=-800;z<800;z++) {
        float a=panel_view_priority((float)z,800*800);
        float b=panel_view_priority((float)z+1,800*800);
        assert(a<=b && b-a<0.002f);
    }
    PanelLight a={.size=40, .tangent={1,0,0}, .bitangent={0,1,0}};
    PanelLight b=a;
    b.center[0]=100;
    float support=panel_support(&a,&b);
    assert(support>0 && support<1);
    b.center[0]=220;
    assert(panel_support(&a,&b)<support);
    b.center[0]=410;
    assert(panel_support(&a,&b)==0);
    b=a;
    b.center[2]=4;
    assert(panel_support(&a,&b)==0);
    b=a;
    b.bitangent[1]=-1;
    assert(panel_support(&a,&b)==0);
    unsigned level=0;
    for (unsigned i=1;i<=PANEL_FADE_STEPS;i++) {
        level=panel_step(level,true,true,true);
        assert(level==i);
        assert(panel_step(level,true,false,false)==level);
        assert(panel_step(level,false,true,true)==0);
    }
    assert(panel_step(level,true,true,true)==PANEL_FADE_STEPS);
    while (level>0) {
        unsigned next=panel_step(level,true,false,true);
        assert(next+1==level);
        level=next;
    }
    return 0;
}
