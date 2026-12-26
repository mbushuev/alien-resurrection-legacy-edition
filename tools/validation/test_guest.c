/* Run the actual USA guest routines against synthetic, in-memory objects.
 * No save data, executable dumps or startup of the game are required. */
#include "psx.h"
#include "legacy.h"
#include <stdio.h>
#include <stdint.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #x); return 1; } } while (0)
#define PLAYER 0x80100000u
#define INVENTORY 0x80110000u

static CPU cpu;
static void invoke(uint32_t pc, uint32_t a0, uint32_t a1) {
    cpu.r[4] = a0;
    cpu.r[5] = a1;
    guest_call(&cpu, pc);
}

/* Speech-gated doors depend on an IRQ at the end of the last DMA
 * even if the decoder never reads another block from that address. */
static int speech_irq(void) {
    const uint32_t base=0x1f801c00, irq=1u<<IRQ_SPU;
    cpu.cycles=0;
    sched_init();
    spu_init();
    spu_write16(base+0x1a6,0x2000);
    for (unsigned block=1; block<=4; block++) {
        unsigned end=0x2000+block*256;
        spu_write16(base+0x1aa,0x8000);
        g_istat=0;
        spu_dma_write(0x180000,512);
        spu_write16(base+0x1a4,end+1);
        spu_write16(base+0x1aa,0x8040);
        CHECK(!(g_istat & irq) && !(spu_read16(base+0x1ae) & 64));
        if (block & 1) spu_write16(base+0x1aa,0x8000);
        spu_write16(base+0x1a4,end);
        if (block & 1) {
            CHECK(!(g_istat & irq));
            spu_write16(base+0x1aa,0x8040);
        }
        CHECK((g_istat & irq) && (spu_read16(base+0x1ae) & 64));
    }
    return 0;
}

static int inventory(void) {
    const uint32_t clip=INVENTORY+16, reserve=clip+16;
    mem_w8(PLAYER+0x170,50);
    mem_w16(clip,0);
    mem_w16(reserve,0);
    g_legacy_active=false;
    invoke(0x62b5c,PLAYER,0);
    CHECK(mem_r16(clip)==60 && (int16_t)mem_r16(reserve)==-60);
    g_legacy_active=true;
    mem_w16(clip,0);
    mem_w16(reserve,0);
    invoke(0x62b5c,PLAYER,0);
    CHECK(!mem_r16(clip) && !mem_r16(reserve) && !cpu.r[2]);
    mem_w16(clip,7);
    mem_w16(reserve,23);
    invoke(0x62b5c,PLAYER,0);
    CHECK(mem_r16(clip)==30 && !mem_r16(reserve));
    mem_w16(reserve,100);
    invoke(0x62b5c,PLAYER,0);
    CHECK(mem_r16(clip)==60 && mem_r16(reserve)==70);
    mem_w16(clip,0);
    mem_w16(reserve,0xffff);
    invoke(0x62b5c,PLAYER,0);
    CHECK(mem_r16(clip)==60 && mem_r16(reserve)==0xffff);
    for (unsigned extra=0; extra<=1; extra++) {
        g_extra_ammo=extra;
        mem_w16(reserve,32760);
        invoke(0x524f0,58,0);
        CHECK(mem_r16(reserve)==32767 && cpu.r[2]==32767);
    }
    g_extra_ammo=false;
    return 0;
}

/* USA rotating beacon mode 6 advances by 32 on each visit. Verify the
 * actual guest angle and the caller's step after the native hook. */
static int beacon(void) {
    const uint32_t obj=0x150000, tpl=0x151000, state=0x152000, light=0x153000;
    mem_w32(obj+124,tpl);
    mem_w32(obj+100,state);
    mem_w32(state+20,light);
    mem_w16(tpl+46,6);
    for (unsigned mode=0; mode<3; mode++) {
        unsigned step=mode==0 ? 2 : 1;
        mem_w32(0xa48c4,mode==2);
        mem_w16(obj+62,0);
        mem_w32(0xa86a4,step);
        for (unsigned t=step; t<=120; t+=step) {
            mem_w32(0xa86a8,t);
            invoke(0x80fe4,obj,0);
            CHECK(mem_r32(0xa86a4)==step);
            CHECK(mem_r16(obj+62)==32*(mode==2 ? t : t/2));
        }
    }
    mem_w32(0xa48c4,0);
    return 0;
}

static int saturated_wave(void) {
    const uint32_t pool=0x10d1d0, obj=pool+3*388, tpl=0x180000;
    mem_w8(0xa4613,8);
    mem_w32(obj+124,tpl);
    mem_w32(obj+112,1);
    mem_w16(tpl+38,0x400);
    mem_w16(tpl+42,16);
    mem_w16(tpl+46,65535);
    mem_w16(tpl+48,10);
    mem_w16(tpl+54,65535);
    for (unsigned i=0; i<96; i++) mem_w8(pool+388*i+384,1);
    for (unsigned balance=0; balance<=1; balance++) {
        g_legacy_balance=balance;
        mem_w32(obj+108,1);
        mem_w32(0xa49c4,602);
        invoke(0x76254,obj,0);
        CHECK(mem_r16(tpl+46)==65535 && !mem_r32(obj+108));
    }
    return 0;
}

int legacy_guest_test(int argc, char **argv) {
    CHECK(argc == 2);
    FILE *f = fopen(argv[1], "rb");
    CHECK(f);
    unsigned char hdr[2048];
    CHECK(!fseek(f, 58*2352+24, SEEK_SET) && fread(hdr, 1, sizeof hdr, f) == sizeof hdr);
    CHECK(!memcmp(hdr, "PS-X EXE", 8));
    for (unsigned i=0; i<305; i++) {
        CHECK(!fseek(f, (59+i)*2352+24, SEEK_SET));
        CHECK(fread(g_ram+0x10100+i*2048, 1, 2048, f) == 2048);
    }
    fclose(f);
#define SITE(name,pc,word) CHECK(mem_r32(pc) == word);
#include "legacy_sites.inc"
#undef SITE
    CHECK(mem_r32(0x3da88)==0x27bdffd8 && mem_r32(0x1c5b4)==0x27bdffe8);
    g_cpu=&cpu;
    cpu.r[29]=0x801fff00u;
    cpu.next_event=INT64_MAX;
    g_region=REGION_USA;
    legacy_configure(true,true,8);
    module_activate(module_find_by_exe("ALIEN.BIN"));
    mem_w8(0xa4612,7);
    mem_w32(0xa48c4,0);
    mem_w32(0xa49e8,PLAYER);
    mem_w32(0xa49f0,INVENTORY);
    CHECK(legacy_gameplay());
    g_legacy_active=true;
    for (unsigned balance=0; balance<2; balance++) {
        g_legacy_balance=balance;
        CHECK(!inventory());
        for (unsigned i=9; i<=10; i++) {
            uint32_t qty=INVENTORY+12+2*i;
            mem_w16(qty,2);
            invoke(0x524f0,i+48,0);
            unsigned amount=(i==9 ? (balance ? 6 : 4) : (balance ? 70 : 60));
            CHECK(mem_r16(qty)==2+amount && cpu.r[2]==2+amount);
            mem_w16(qty,0xffff);
            invoke(0x524f0,i+48,0);
            CHECK(mem_r16(qty)==0xffff);
        }
    }
    CHECK(mem_r32(0xa7a44+79*4)==4 && mem_r32(0xa7a44+80*4)==60);
    for (unsigned step=1; step<=2; step++) {
        mem_w16(PLAYER+0x148,1024);
        mem_w16(PLAYER+0x15a,(uint16_t)-5119);
        mem_w32(0xa86a4,step);
        for (unsigned tick=step; tick<=600; tick+=step) {
            mem_w32(0xa49c4,tick);
            invoke(0x3da88,PLAYER,4);
        }
        CHECK(mem_r16(PLAYER+0x148)==724);
    }
    mem_w32(0xa49c4,601);
    mem_w32(0xa86a4,1);
    invoke(0x1c5b4,PLAYER,512);
    CHECK((int16_t)mem_r16(PLAYER+0x15a)==-4607);
    CHECK(!beacon());
    CHECK(!saturated_wave());
    CHECK(!speech_irq());
    CHECK(cpu.r[29]==0x801fff00u);
    printf("%s: all site words, inventory, beacon, full pool, speech IRQ and breath passed\n",
           g_interp_only ? "interpreter" : "recompiled");
    return 0;
}
