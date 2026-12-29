/* Run the USA guest routines against synthetic, in-memory objects.
 * Optional motion cases use local snapshots created by check_motion.py. */
#include "psx.h"
#include "legacy.h"
#include "gpu.h"
#include "pgxp.h"
#include "../render/render.h"
#include <stdio.h>
#include <stdlib.h>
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

/* Replay the same actor from a local --dump-ram snapshot. Keep the
 * world frozen to remove differences in targeting, RNG and player input.
 * The leap routine calls the disc animation and collision code itself. */
static int motion(const char *file, unsigned slot, const char *mode) {
    bool pounce=!strcmp(mode,"pounce");
    bool leap=pounce || !strcmp(mode,"leap"), attack=!strcmp(mode,"attack");
    uint16_t reference[61][41][3]={0};
    unsigned compared=0, final=0, moving=0, between=0;
    CHECK(slot < 96);
    uint32_t obj=0x10d1d0 + 388*slot;
    bool single = !strcmp(mode,"hatch");
    if (single) leap = true;
    for (unsigned pass=2; pass; --pass) {
        unsigned step = single ? 1 : pass;
        FILE *f=fopen(file,"rb");
        CHECK(f);
        CHECK(fread(g_ram,1,sizeof g_ram,f)==sizeof g_ram && fgetc(f)==EOF);
        fclose(f);
        CHECK(legacy_gameplay() && mem_r8(obj+384));
        CHECK(mem_r32(0x69724)==0x27bdffb0 && mem_r32(0x4fa08)==0x27bdffb0);
        CHECK(mem_r32(0x6fe14)==0x27bdffa0 && mem_r32(0x50730)==0x27bdff78);
        memset(g_scratch,0,sizeof g_scratch);
        uint32_t anim=mem_r32(obj+96) & 0x1fffffffu;
        CHECK(anim>=0x10000 && anim<=0x1ffbd8);
        uint32_t model=mem_r32(anim+988) & 0x1fffffffu;
        CHECK(model>=0x10000 && model<=0x1ffff0);
        unsigned joints=mem_r16(model+2), events=0;
        CHECK(joints>=2 && joints<=41);
        memset(&cpu,0,sizeof cpu);
        cpu.r[28]=0x800a4574;
        cpu.r[29]=0x801fff00;
        cpu.next_event=INT64_MAX;
        /* Compare the survivor against the actual single-tick guest
         * impulse. Disable the manual boost shim on the reference run. */
        if (single) {
            CHECK(legacy_hatched(obj));
            CHECK(!mem_r16(0xa48a0)); /* no frozen hit reaction */
            cpu_budget_configure(pass == 2 ? 32 : 8);
        }
        g_legacy_active=pass==1;
        uint32_t elapsed=mem_r32(0xa49c4);
        mem_w32(0xa86a4,step);
        if (pounce) {
            /* Controlled launch from a stationary warrior. Use the
             * animation and push helpers called at 0x72f74/0x72f9c. */
            CHECK(mem_r16(obj+322)==21);
            for (unsigned i=0; i<3; i++) mem_w32(obj+68+4*i,0);
            cpu.r[6]=44;
            cpu.r[7]=1;
            invoke(0x4fd8c,obj,anim);
            invoke(0x6e80c,obj,0);
            mem_w32(obj+156,1);
        }
        bool landed=false;
        for (unsigned t=0; t<=120; t+=step) {
            events=0;
            if (t) {
                mem_w32(0xa49c4,elapsed+t);
                mem_w32(0xa49c0,mem_r32(0xa49c0)+1);
                mem_w32(0xa86a8,mem_r32(0xa86a8)+step);
                if (leap) {
                    invoke(0x69724,obj,0);
                    /* Outer object loop at 0x3be34. */
                    uint32_t mask=0;
                    for (int i=0; i<3; i++) {
                        int32_t p=(int32_t)mem_r32(obj+80+4*i);
                        for (unsigned j=0; j<step; j++) p=(int64_t)p*9/10;
                        mem_w32(obj+80+4*i,p);
                        mask|=p;
                    }
                    mem_w32(obj+92,mask);
                } else if (attack) {
                    mem_w32(0x1f800074,0);
                    invoke(0x6fe14,obj,mem_r32(obj+100));
                    if (mem_r32(0x1f800074)==0x6fb9c) {
                        printf("hit %u %u %u\n",step,t,mem_r16(0x1f80006a));
                        break;
                    }
                } else {
                    cpu.r[6]=0;
                    invoke(0x4fa08,anim,obj);
                    events=cpu.r[2];
                    CHECK(events<=9);
                    for (unsigned j=0; j<events; j++)
                        printf("event %u %u %u\n",step,t,mem_r16(anim+1000+j*2));
                }
            }
            /* 0x4ff00 interpolates three components at +0x290, stride
             * eight. Compare them directly without exporting model data. */
            /* A repeated pose could still match every even tick. For
             * each changing reference pair, check whether the extra
             * pose differs from both endpoints. Exclude an early end. */
            bool end=events && !mem_r16(anim+1000+(events-1)*2);
            if (!leap && !attack && step==1 && (t & 1) && t<final && !end) {
                bool changed=false, from_prev=false, from_next=false;
                for (unsigned j=0; j<joints; j++)
                    for (unsigned k=0; k<3; k++) {
                        uint16_t value=mem_r16(anim+0x290+j*8+k*2);
                        uint16_t prev=reference[t/2][j][k], next=reference[t/2+1][j][k];
                        changed |= prev!=next;
                        from_prev |= value!=prev;
                        from_next |= value!=next;
                    }
                if (!changed) CHECK(!from_prev);
                moving+=changed;
                between+=changed && from_prev && from_next;
            }
            if (!leap && !attack && !(t & 1)) {
                if (step==2) final=t;
                if (t<=final) {
                    for (unsigned j=0; j<joints; j++)
                        for (unsigned k=0; k<3; k++) {
                            uint16_t value=mem_r16(anim+0x290+j*8+k*2);
                            if (step==2) reference[t/2][j][k]=value;
                            else CHECK(reference[t/2][j][k]==value);
                        }
                    if (step==1 && t) compared++;
                }
            }
            printf("actor %u %u %d %d %d %d %d %d %u %u %u %u %u\n",
                   pass,t,(int32_t)mem_r32(obj+48),(int32_t)mem_r32(obj+52),
                   (int32_t)mem_r32(obj+56),(int32_t)mem_r32(obj+68),
                   (int32_t)mem_r32(obj+72),(int32_t)mem_r32(obj+76),
                   mem_r16(anim+1018),mem_r16(anim+1020),mem_r16(anim+1022),
                   mem_r16(anim+1028),cpu.r[2]);
            CHECK(cpu.r[29]==0x801fff00);
            if (leap && !mem_r32(obj+156) && (int32_t)mem_r32(obj+72)<=0) {
                landed=true;
                break;
            }
            if (end) break;
        }
        CHECK(!leap || landed);
        if (step==1 && !leap && !attack)
            printf("pose %u %u %u %u\n",joints,compared,moving,between);
    }
    return 0;
}

/* Offscreen regression for the real hardware backend. Each 64-pixel
 * column is independent. A near and a far sample of the same sloping
 * triangle must change order against a flat wall. */
static void layer(int column, unsigned flags, float left, float right, unsigned rgb) {
    GpuState s = {.area_x2 = VRAM_W-1, .area_y2 = VRAM_H-1};
    GVtx v[3] = {0};
    for (int i = 0; i < 3; i++) {
        v[i].fx = (float)(64*column + (i == 1 ? 64 : 0));
        v[i].fy = i == 2 ? 64 : 0;
        v[i].fz = i == 1 ? right : left;
        v[i].tracked = v[i].precise = true;
        v[i].view_pos[3] = 1;
        v[i].r = (uint8_t)(rgb >> 16);
        v[i].g = (uint8_t)(rgb >> 8);
        v[i].b = (uint8_t)rgb;
        v[i].u = column == 6;
        if (column >= 7) {
            v[i].grid = true;
            /* Markings use textured world triangles. A grid flag alone
             * must not promote an ordinary solid behind the wall. */
            if (column != 10) {
                unsigned u = rgb == 0xf80000 ? 2 : 3;
                v[i].grid_u = v[i].u = u;
                v[i].uv_rect = u | (u << 16);
                flags |= PRIM_TEXTURED | PRIM_RAW;
            } else {
                v[i].uv_rect = rgb;
            }
        }
    }
    g_gpu_backend->triangle(&s, v, flags | PRIM_WORLD, 0, 0x10c);
}

static int depth_test(void) {
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    RenderConfig cfg = {.headless = true, .scale = 2, .video = {.msaa = 1}};
    g_pgxp = g_pgxp_cpu = g_pgxp_world = true;
    g_pgxp_depth = false;
    g_render_driver = "vulkan";
    CHECK(render_init(NULL, &cfg));
    GpuState s = {0};
    const uint16_t texels[] = {0x83e0, 0x03e0, 0x001f, 0x7c00};
    g_gpu_backend->vram_write(&s, 768, 0, 4, 1, texels);
    const unsigned red = 0xf80000, blue = 0xf8, semi = PRIM_SEMI;
    for (int i = 0; i <= 6; i++)
        layer(i, 0, 256, 256, red);
    layer(0, 0, 128, 2048, blue);
    layer(1, semi, 128, 2048, blue);
    layer(2, semi, 256.125f, 256.125f, blue);
    layer(3, semi | PRIM_WS_SPRITE, 512, 512, blue);
    layer(4, semi, 128, 128, blue);
    layer(4, 0, 192, 192, blue);
    for (int i = 5; i <= 6; i++) {
        layer(i, semi | PRIM_TEXTURED | PRIM_RAW, 128, 128, 0);
        layer(i, 0, 192, 192, blue);
    }
    /* Same-plane markings win a rounding tie. A genuinely more distant
     * surface and a crossing plane must retain normal depth ordering. */
    layer(7, 0, 256, 256, red);
    layer(7, 0, 256.001f, 256.001f, blue);
    layer(8, 0, 256, 256, red);
    layer(8, 0, 256.125f, 256.125f, blue);
    layer(9, 0, 256, 256, red);
    layer(9, 0, 128, 2048, blue);
    layer(10, 0, 256, 256, red);
    layer(10, 0, 256.001f, 256.001f, blue);
    g_gpu_backend->vram_sync(0, 0, 704, 16);
    unsigned near[11], far[11];
    for (int i = 0; i < 11; i++) {
        near[i] = g_vram[8*VRAM_W+64*i+8] & 0x7fff;
        far[i] = g_vram[8*VRAM_W+64*i+48] & 0x7fff;
        printf("column %d pixels %04x %04x\n", i, near[i], far[i]);
    }
    render_shutdown();
    SDL_Quit();
    CHECK(near[0] == 0x7c00 && far[0] == 31);
    CHECK(near[7] == 0x7c00 && far[7] == 0x7c00);
    CHECK(near[8] == 31 && far[8] == 31);
    CHECK(near[9] == 0x7c00 && far[9] == 31);
    CHECK(near[10] == 31 && far[10] == 31);
    CHECK(near[1] > 31 && (near[1] & 31) && far[1] == 31);
    CHECK(near[2] == near[1] && near[3] == near[1]);
    CHECK(near[4] == 0x7c00 && near[5] == 0x7c00 && near[6] == 0x03e0);
    return 0;
}

int legacy_guest_test(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "--depth")) return depth_test();
    CHECK(argc == 2 || argc == 5);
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
    const unsigned transform_sites[] = {0x20e1c, 0x20f14, 0x205d4, 0x8349c, 0x834cc, 0x83500};
    for (unsigned i=0; i<sizeof transform_sites/sizeof *transform_sites; i++)
        CHECK(mem_r32(transform_sites[i]) == 0x4a486012u);
    CHECK(mem_r32(0x3da88)==0x27bdffd8 && mem_r32(0x1c5b4)==0x27bdffe8);
    g_cpu=&cpu;
    cpu.r[29]=0x801fff00u;
    cpu.next_event=INT64_MAX;
    g_region=REGION_USA;
    legacy_configure(true,true,8);
    module_activate(module_find_by_exe("ALIEN.BIN"));
    if (argc==5) {
        CHECK(!strcmp(argv[2],"hatch") || !strcmp(argv[2],"leap") || !strcmp(argv[2],"animate") ||
              !strcmp(argv[2],"attack") || !strcmp(argv[2],"pounce"));
        return motion(argv[3],(unsigned)atoi(argv[4]),argv[2]);
    }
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
    for (int mix=0; mix<3; ++mix) {
        spu_set_mix(mix,false);
        CHECK(!speech_irq());
    }
    CHECK(cpu.r[29]==0x801fff00u);
    printf("%s: all site words, inventory, beacon, full pool, speech IRQ and breath passed\n",
           g_interp_only ? "interpreter" : "recompiled");
    return 0;
}
