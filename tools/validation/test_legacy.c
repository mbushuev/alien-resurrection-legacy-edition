/* Run against the same operations used by both engines, without a disc. */
#include "psx.h"
#include "legacy.h"
#include <assert.h>
#include <stdlib.h>

uint8_t g_ram[0x200000], g_scratch[0x400];
GameRegion g_region = REGION_USA;
bool g_extra_ammo, g_pgxp, g_pgxp_cpu, g_trace_pgxp;
PgxpStats g_pgxp_stats;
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
    unsigned acid=0, face=0, act=0, decay=0, pulse=0, events=0, phase=0;
    unsigned contact=0, animation=0, cd=300, spawn=300, fast=0;
    for (unsigned now=0; now<600;) {
        unsigned delta = mode ? mode : (now % 4 == 1 ? 2 : 1);
        now += delta;
        word(0xa49c4,now);
        word(0xa86a4,delta);
        acid += !(result(SITE_ACID,7) & 3);
        face += !(result(SITE_FACE_CONTACT,7) & 7);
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
    assert(acid == 75 && face == 37 && act == 60 && decay == 75);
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
    cpu.r[21]=3;
    cpu.r[23]=0x80120000;
    word(0xbdc18,1);
    assert(result(SITE_FLAME_ACTIVE,1)==1);
    g_ram[0x120034]=1;
    assert(!result(SITE_FLAME_ACTIVE,1) && result(SITE_FLAME_BUSY,0)==1);
    assert(result(SITE_FLAME_COST,1)==1);
    word(0xbdc18,0);
    assert(result(SITE_FLAME_COST,1)==0);
    assert(result(SITE_FLAME_ACTIVE,1)==1 && !result(SITE_FLAME_BUSY,0));
    word(0xbdc18,1);
    word(0xa49c4,10);
    assert(result(SITE_FLAME_ACTIVE,1)==1 && !result(SITE_FLAME_BUSY,0));
    word(0xa49c4,9);
    word(0xa86a4,2);
    assert(result(SITE_FLAME_ACTIVE,1)==1);
    word(0xa86a4,1);
    cpu.r[21]=2;
    assert(result(SITE_FLAME_ACTIVE,1)==1);
    cpu.r[14]=64;
    assert(result(SITE_NEAR_Q0,256)==256);
    g_pgxp=g_pgxp_cpu=g_trace_pgxp=true;
    for (LegacySite site=SITE_NEAR_Q0; site<=SITE_NEAR_Q3; site++) {
        for (unsigned z=0; z<300; z++) {
            cpu.r[14]=z;
            assert(result(site,256)==(z>=64 && z<256 ? 64u : 256u));
        }
    }
    assert(g_pgxp_stats.near_world==6*192);
    cpu.r[14]=128;
    g_pgxp_cpu=false;
    assert(result(SITE_NEAR_Q0,256)==256);
    g_pgxp_cpu=true;
    for (unsigned i=0; i<96; i++) g_ram[0x10d1d0+388*i+384]=1;
    assert(!result(SITE_SPAWN_MAX,10));
    g_ram[0x10d1d0+388*95+384]=0;
    assert(result(SITE_SPAWN_MAX,10)==10);
    assert(!result(SITE_RELOAD_CAP,60));
    cpu.r[6]=0xffffffffu;
    assert(result(SITE_RELOAD_CAP,60)==60);
    cpu.r[6]=0;
    for (LegacySite site=SITE_PATH_3D; site<=SITE_PURSUIT; site++) {
        for (unsigned d=1; d<=8; d++) {
            word(0xa86a4,d);
            /* 15120 covers both denominators for steps 1 through 8. */
            int travel = site == SITE_PURSUIT ? 20160 : 22680;
            assert((int)result(site,15120)*(int)(d+1)==travel*(int)d);
            assert((int32_t)result(site,(uint32_t)-15120)*(int)(d+1)==-travel*(int)d);
            assert(!result(site,0));
        }
    }
    word(0xa86a4,1);
    assert(result(SITE_PISTOL,255)==255);
    g_ram[0xa4612]=8;
    g_ram[0xa4613]=4;
    cpu.r[4]=0x100000;
    cpu.r[21]=0x80120000;
    half(0x120142,19);
    assert(result(SITE_FACE_DAMAGE,409)==409);
    g_legacy_60=false;
    g_legacy_balance=true;
    assert(result(SITE_PURSUIT,5040)==5040);
    assert(result(SITE_FACE_DAMAGE,409)==342);
    cpu.r[4]=0x100004;
    assert(result(SITE_FACE_DAMAGE,409)==409);
    cpu.r[4]=0x80100000;
    half(0x120142,21);
    assert(result(SITE_FACE_DAMAGE,409)==409);
    half(0x120142,19);
    g_ram[0xa4613]=5;
    assert(result(SITE_FACE_DAMAGE,409)==409);
    g_ram[0xa4612]=1;
    assert(result(SITE_NEAR_Q0,256)==256);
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
