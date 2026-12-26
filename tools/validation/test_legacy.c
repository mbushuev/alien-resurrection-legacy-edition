/* Run against the same operations used by both engines, without a disc. */
#include "psx.h"
#include "legacy.h"
#include <assert.h>
#include <stdlib.h>

uint8_t g_ram[0x200000], g_scratch[0x400];
GameRegion g_region = REGION_USA;
bool g_extra_ammo;
uint32_t rg(uint32_t addr) { return addr; }
uint32_t bus_read32(uint32_t a) { (void)a; abort(); }
uint32_t bus_read16(uint32_t a) { (void)a; abort(); }
uint32_t bus_read8(uint32_t a) { (void)a; abort(); }
static Module mod = {.name="ALIEN.BIN"};
const Module *module_current(void) { return &mod; }

static void word(unsigned offset, uint32_t v) { memcpy(g_ram+offset, &v, 4); }
static void half(unsigned offset, uint16_t v) { memcpy(g_ram+offset, &v, 2); }
static CPU cpu;
static uint32_t result(LegacySite s, uint32_t v) { return legacy_result(&cpu, s, v); }

static void simulate(unsigned mode) {
    unsigned acid=0, fire=0, act=0, decay=0, pulse=0, events=0, phase=0;
    unsigned contact=0, animation=0, cd=300, spawn=300, fast=0;
    for (unsigned now=0; now<600;) {
        unsigned delta = mode ? mode : (now % 4 == 1 ? 2 : 1);
        now += delta;
        word(0xa49c4,now);
        word(0xa86a4,delta);
        acid += !(result(SITE_ACID,7) & 3);
        fire += !(result(SITE_FIRE,7) & 7);
        act += result(SITE_AI_ACTION,7) % 5 == 0;
        decay += !(result(SITE_AI_DECAY,7) & 3);
        events += result(SITE_BOB_EVENT,7) % 6 == 0;
        phase = result(SITE_BOB_PHASE,phase+16);
        assert(result(SITE_BARRIER,7) == now/2);
        cpu.r[2]=3;
        pulse += !result(SITE_PULSE,1);
        cpu.r[2]=1;
        fast += !result(SITE_PULSE,0);
        cpu.r[3]=delta<<16;
        animation += result(SITE_ANIMATION,delta/2);
        if (cd) cd = result(SITE_OBJECT_CD,cd-1);
        if (spawn) spawn = result(SITE_SPAWN_CD,spawn-1);
        contact += !legacy_skip_contact();
    }
    assert(acid == 75 && fire == 37 && act == 60 && decay == 75);
    assert(events == 50 && phase == 4800 && pulse == 100 && fast == 300);
    assert(animation == 300 && contact == 300 && !cd && !spawn);
}

static void wave(int level, int section, int mask, int wait, int count,
                 int max, int spawns) {
    unsigned tpl=0x10000;
    cpu.r[20] = 0x80000000u + tpl;
    g_ram[0xa4612]=level;
    g_ram[0xa4613]=section;
    half(tpl+42,mask);
    half(tpl+44,wait);
    half(tpl+48,max);
    assert(result(SITE_SPAWN_WAIT,wait) == (mask == 16 ? 4u : (unsigned)wait));
    assert(result(SITE_SPAWN_MAX,max) == (mask == 16 ? 4u : (unsigned)max));
    for (int i=0; i<spawns; i++) {
        assert(count > 0);
        half(tpl+46,count);
        count = (int)result(SITE_SPAWN_LEFT,count)-1;
    }
    assert(count==0);
}

int main(void) {
    word(0xa49e8,0x80100000);
    g_ram[0xa4612]=1;
    assert(legacy_gameplay());
    g_legacy_60=true;
    assert(result(SITE_ACID,9)==9);
    g_legacy_active=true;
    simulate(1);
    simulate(2);
    simulate(0);
    word(0xa49c4,9);
    word(0xa86a4,3);
    assert(result(SITE_ACID,9)==0);
    word(0xa86a4,1);
    assert(legacy_skip_contact());
    assert(result(SITE_PISTOL,255)==255);
    g_legacy_60=false;
    g_legacy_balance=true;
    assert(!legacy_skip_contact() && result(SITE_ACID,9)==9);
    assert(result(SITE_PISTOL,255)==256 && result(SITE_PISTOL,250)==250);
    cpu.r[7]=9;
    assert(result(SITE_PICKUP,4)==4);
    g_ram[0xa4612]=7;
    assert(result(SITE_PICKUP,4)==6 && result(SITE_PICKUP,60)==60);
    cpu.r[7]=10;
    assert(result(SITE_PICKUP,60)==70);
    g_extra_ammo=true;
    assert(result(SITE_PICKUP,60)==60);
    wave(7,4,1,2,15,-1,8);
    wave(7,4,1,5,15,-1,8);
    wave(7,8,16,0,65535,10,6);
    wave(7,9,1,15,20,-1,8);
    wave(8,4,1,3,10,2,6);
    wave(8,4,1,2,10,3,6);
    wave(5,6,1,1,32767,2,32767);
    wave(7,1,1,5,3,-1,3);
    wave(7,4,2,2,15,-1,15);
    word(0xa48c4,1);
    assert(!legacy_gameplay() && result(SITE_PISTOL,255)==255);
    word(0xa48c4,0);
    g_ram[0xa4612]=30;
    assert(!legacy_gameplay());
    g_ram[0xa4612]=1;
    g_region=REGION_EUROPE;
    assert(!legacy_gameplay());
    g_region=REGION_USA;
    mod.name="SLUS_006.33";
    assert(!legacy_gameplay());
    return 0;
}
