#include "air.h"
#include <assert.h>

int main(void) {
    AirField f={0};
    float c[3]={0,0,0};
    air_puff(&f,c,-1,1);
    air_puff(&f,c,50,0);
    assert(!f.count && !air_beam_active(&f));
    air_puff(&f,c,50,.5f);
    assert(air_beam_active(&f));
    c[1]=6;
    air_puff(&f,c,51,.5f);
    assert(f.count==1 && f.puff[0].radius==51 && f.puff[0].centre[1]==3);
    assert(f.puff[0].density==.75f);
    for (unsigned i=1;i<AIR_PUFFS;i++) {
        c[0]=i*200.f;
        air_puff(&f,c,20,.2f);
    }
    c[0]=-900;
    air_puff(&f,c,20,.1f);
    assert(f.count==AIR_PUFFS && f.puff[1].centre[0]==200);
    air_puff(&f,c,30,.8f);
    assert(f.count==AIR_PUFFS && f.puff[1].centre[0]==-900);
    assert(f.puff[0].density==.75f);
    for (int i=0;i<100;i++) air_puff(&f,c,30,.7f);
    assert(f.puff[1].density<=1.f);
    AirSelection s={0};
    air_offer(&s,0,1,1);
    air_offer(&s,AIR_HIGH,2,NAN);
    assert(!s.count);
    for (unsigned i=1;i<=32;i++) air_offer(&s,AIR_LOW,i,(float)i);
    air_offer(&s,AIR_LOW,33,31);
    assert(s.count==AIR_LOW && s.index[0]==32 && s.index[1]==31 && s.index[2]==33);
    air_offer(&s,AIR_LOW,34,1);
    assert(s.index[2]==33);
    return 0;
}
