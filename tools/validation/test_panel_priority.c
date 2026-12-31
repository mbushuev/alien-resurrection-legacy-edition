#include "panel_priority.h"
#include <assert.h>

static void test_reflected_image(void) {
    // A narrow door light ahead of the camera must remain competitive
    // against a row of nearby ceiling strips, including their 20% hold.
    PanelLight lamp={.size=31, .weight=1, .rgb={.36f,.36f,.35f},
                     .tangent={1,0,0}, .bitangent={0,-1,0}};
    float delta[]={240,72,744};
    float d2=240*240+72*72+744*744;
    float peak=panel_reflection_priority(&lamp,delta,744,d2);
    assert(peak>1.20f*.09f);
    // There is no on/off edge at a frustum boundary.
    float prev=panel_reflection_priority(&lamp,delta,-781,d2);
    for (int z=-780;z<=780;++z) {
        float image=panel_reflection_priority(&lamp,delta,(float)z,d2);
        assert(image>=prev && image-prev<.002f);
        prev=image;
    }
    float behind=panel_reflection_priority(&lamp,delta,-744,d2);
    assert(behind>0 && behind<peak);
    PanelLight broad=lamp;
    broad.size*=4;
    float fill=panel_reflection_priority(&broad,delta,-744,d2);
    assert(fill>4*behind);
    assert(panel_reflection_priority(&lamp,delta,700,d2)==peak);
    assert(panel_view_priority(-744,d2)>0);
    lamp.bitangent[1]=1;
    float away=panel_reflection_priority(&lamp,delta,744,d2);
    assert(away>0 && away<peak);
    lamp.weight=.5f;
    assert(fabsf(panel_reflection_priority(&lamp,delta,744,d2)-away*.5f)<1e-6f);
    lamp.weight=0;
    assert(panel_reflection_priority(&lamp,delta,744,d2)==0);
    float origin[3]={0};
    assert(panel_reflection_priority(&lamp,origin,0,0)==0);
}

int main(void) {
    test_reflected_image();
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
