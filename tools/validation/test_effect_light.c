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
    puts("PASS effect clustering, atlas, bounds, decay, line pool, cap");
}
