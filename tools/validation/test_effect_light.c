// cc -std=c11 -Isrc/render tools/validation/test_effect_light.c -lm
#include "../game/ar_particles.h"
#include <assert.h>
#include <stdio.h>

static uint8_t ram[0x200000];
static void u16(uint8_t *p,uint16_t value) { memcpy(p,&value,2); }
static void u32(uint8_t *p,uint32_t value) { memcpy(p,&value,4); }

int main(void) {
    EffectLights s={0};
    uint8_t *p=ram+0xa9038,*t=ram+0x140298;
    ram[0xa9018]=1;
    u32(p+68,0x80140298);
    u32(p,(uint32_t)(-4*4096));
    p[72]=p[73]=p[74]=112;
    p[76]=22;
    u16(p+84,4983); u16(p+86,4983);
    t[8]=t[9]=63;
    u16(t,0x2c); u16(t+2,0x763c);
    fx_sprites(&s,ram);
    assert(s.count==0 && fx_smoke(0x2c,0x763c));
    u16(t,0x2d); u16(t+2,0x75bc);
    fx_sprites(&s,ram);
    assert(s.count==1 && s.group[0].kind==FX_BLAST && s.group[0].pos[0]==-4);
    float energy=fx_power(s.group);
    assert(energy>.4f && s.group[0].rgb[0]>s.group[0].rgb[2]);
    memcpy(p+140,p,140);
    u32(p+140,4*4096);
    ram[0xa9018]=3;
    s.count=0;
    fx_sprites(&s,ram);
    assert(s.count==1 && fabsf(s.group[0].pos[0])<.0001f);
    assert(fx_power(s.group)>energy && fx_power(s.group)<1.5f*energy);
    u32(p+140,1200*4096);
    s.count=0;
    fx_sprites(&s,ram);
    assert(s.count==2);
    u32(p+140+68,0x801ffff5);
    p[76]=1;
    s.count=0;
    fx_sprites(&s,ram);
    assert(s.count==1 && fx_power(s.group)<.2f*energy);
    p[76]=0;
    s.count=0;
    fx_sprites(&s,ram);
    assert(!s.count);
    p=ram+0xb6248+63*40;
    ram[0xa8688+7]=128;
    u32(p+16,48*4096);
    p[35]=0x52; p[38]=95;
    fx_lines(&s,ram);
    assert(!s.count);
    p[38]=255;
    fx_lines(&s,ram);
    assert(s.count==1 && s.group[0].kind==FX_SPARK);
    assert(s.group[0].rgb[2]==1 && s.group[0].pos[0]==24);
    s.count=0;
    u32(p+16,5000*4096);
    fx_lines(&s,ram);
    assert(!s.count);
    for (int i=0;i<FX_MAX+40;i++) {
        float pos[3]={0,i*400,0}, rgb[3]={1,0,0};
        fx_add(&s,FX_FLASH,pos,rgb,100,.2f);
    }
    assert(s.count==FX_MAX);
    // Endpoints are real world positions, even with a white tail.
    s=(EffectLights){0};
    u32(p+16,48*4096);
    p[33]=100; p[34]=139;
    p[36]=p[37]=p[38]=255;
    fx_lines(&s,ram);
    assert(s.count==1 && s.group[0].kind==FX_ARC);
    assert(s.group[0].rgb[0]==0 && s.group[0].rgb[2]==1);
    assert(fx_distance2(s.group[0].a,s.group[0].b)==48*48);
    // The jet stays one source as its animation advances to page 2d.
    p=ram+0xa9038; ram[0xa9018]=1;
    p[72]=p[73]=p[74]=136; p[76]=18;
    u16(t,0x2e);
    s=(EffectLights){0};
    fx_sprites(&s,ram);
    u16(t,0x2d);
    p[76]=8;
    u32(p,48*4096);
    fx_sprites(&s,ram);
    assert(s.count==1 && s.group[0].kind==FX_JET);
    assert(fx_distance2(s.group[0].a,s.group[0].b)==52*52);
    u16(t,0x2e);
    p[72]=p[73]=p[74]=74; p[76]=78;
    fx_sprites(&s,ram);
    assert(s.count==2 && s.group[1].kind==FX_FIRE);
    assert(fx_smoke(0x2d,0x763c) && fx_smoke(0x2d,0x38bc));
    assert(!fx_smoke(0x2e,0x75bc) && !fx_smoke(0x2d,0x753c));

    // Laser and electrical ribbons can arrive in either endpoint order.
    EffectLights lines={0};
    float cold[3]={.1f,.4f,1}, start[3]={0,0,-240},end[3]={0,0,0};
    fx_sample(&lines,FX_LASER,start,cold,150,.4f,end);
    float behind[3]={0,0,240};
    fx_sample(&lines,FX_LASER,behind,cold,150,.4f,end);
    assert(lines.count==1 && fx_distance2(lines.group[0].a,lines.group[0].b)==480*480);
    float nearest[3];
    assert(fx_nearest(lines.group,end,nearest)==0);
    float far[3]={0,0,800};
    assert(fx_nearest(lines.group,far,nearest)==560*560 && nearest[2]==240);
    fx_add(&lines,FX_LASER,far,cold,150,.40f);
    assert(lines.count==2);
    fx_sample(&lines,FX_ARC,behind,cold,150,.40f,end);
    assert(lines.count==3);

    // A dense flame should cover the entire jet without multiplying
    // energy by the number of sprites or evicting the muzzle.
    EffectLights jet={0};
    for (int i=0;i<40;i++) {
        float v[3]={0,0,i*9.f};
        fx_add(&jet,FX_JET,v,cold,100,.3f);
    }
    assert(jet.samples==40 && jet.count==1);
    assert(fx_distance2(jet.group[0].a,jet.group[0].b)==351*351);
    EffectHistory history={0};
    fx_select(&jet,&history,FX_BUDGET);
    assert(history.count==1 && history.active[0].peak<.45f);
    float peak=history.active[0].peak;
    jet.group[0].peak=jet.group[0].weight=.25f;
    fx_select(&jet,&history,FX_BUDGET);
    assert(history.active[0].peak>.25f && history.active[0].peak<peak);
    jet.count=0;
    fx_select(&jet,&history,FX_BUDGET);
    assert(!history.count);

    // Overflow ranking is distance aware even at the input bound.
    s=(EffectLights){0};
    for (int i=1;i<=FX_MAX;i++) {
        float v[3]={i*300.f,0,0};
        fx_add(&s,FX_FLASH,v,cold,100,1);
    }
    fx_add(&s,FX_MUZZLE,end,cold,100,.22f);
    fx_select(&s,&history,100);
    assert(history.count==FX_BUDGET && history.active[0].kind==FX_MUZZLE);
    assert(history.active[0].peak==.22f);
    fx_select(&s,&history,0);
    assert(!history.count);
    // A small change in rank must not swap the winning source.
    s=(EffectLights){0};
    fx_add(&s,FX_FLASH,start,cold,200,.42f);
    fx_add(&s,FX_FLASH,behind,cold,200,.40f);
    fx_select(&s,&history,1);
    s.group[1].peak=s.group[1].weight=.44f;
    fx_select(&s,&history,1);
    assert(history.count==1 && history.active[0].pos[2]<0);
    s.group[1].peak=s.group[1].weight=.65f;
    fx_select(&s,&history,1);
    assert(history.active[0].pos[2]>0);
    puts("PASS effect clustering, atlas, bounds, decay, lines, overflow and hysteresis");
}
