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
    CHECK(cpu.r[29]==0x801fff00u);
    printf("%s: all site words, pickups, infinite ammo, drowning and air recovery passed\n",
           g_interp_only ? "interpreter" : "recompiled");
    return 0;
}
