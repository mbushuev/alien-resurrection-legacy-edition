/* Standalone test of precision tracking with fabricated projection data. */
#include "psx.h"
#include "pgxp_inline.h"
#include <assert.h>
#include <math.h>
#include <stdlib.h>

uint64_t g_gpu_frame_counter = 1;
uint8_t g_ram[0x200000], g_scratch[0x400];
CPU *g_cpu;
uint32_t rg(uint32_t addr) { return addr; } /* NTSC-U address space */
void log_msg(int level, const char *sys, const char *fmt, ...) { (void)level; (void)sys; (void)fmt; }
_Noreturn void fatal(const char *fmt, ...) { (void)fmt; abort(); }
uint32_t bus_read32(uint32_t addr) { (void)addr; abort(); }

static uint32_t op(unsigned opcode, unsigned rt) { return opcode << 26 | rt << 16; }

static void write_sxy(uint32_t addr, uint32_t v) {
    if (addr >= 0x1f800000 && addr <= 0x1f8003fc)
        memcpy(g_scratch + (addr & 1023), &v, sizeof v);
    else {
        assert(addr <= sizeof g_ram - sizeof v);
        memcpy(g_ram + addr, &v, sizeof v);
    }
}

static void test_grid(unsigned cells) {
    const uint32_t base = 0x1000;
    PgxpVtx corners[4] = {0}, out;
    for (unsigned j = 0; j <= cells; j++) {
        for (unsigned i = 0; i <= cells; i++) {
            uint32_t raw = (10+i*8) | ((20+j*8) << 16);
            write_sxy(0x1f800200u + (j*5+i)*(64/cells), raw);
            write_sxy(0x1f800204u + (j*5+i)*(64/cells), (i*16) | ((j*16) << 16));
            if ((i == 0 || i == cells) && (j == 0 || j == cells)) {
                unsigned k = (unsigned)(i != 0) + 2u*(unsigned)(j != 0);
                float w = i ? 200.f : 100.f;
                corners[k] = (PgxpVtx){(10.25f+i*8)*w, (20.5f+j*8)*w, w, raw,
                                       false, false, {1,2,w,1}, 0, 0, 0, 0};
            }
        }
    }
    for (unsigned j = 0; j < cells; j++)
        for (unsigned i = 0; i < cells; i++)
            for (unsigned k = 0; k < 4; k++)
                write_sxy(base + 52*(j*cells+i) + 8 + 12*k,
                        (10+(i+(k&1))*8) | ((20+(j+(k>>1))*8) << 16));
    write_sxy(base+8, 0x00400040); /* stale first corner */
    pgxp_gt4_grid(base, cells, corners);
    assert(!pgxp_lookup(base+8, 0x00400040, &out));
    uint32_t center = base + 52*((cells/2)*(cells+1));
    uint32_t raw = (10+cells*4) | ((20+cells*4) << 16);
    assert(pgxp_lookup(center+8, raw, &out));
    assert(fabsf(out.w-400.f/3) < .001f);
    assert(fabsf(out.x/out.w - (10.25f + cells*4)) < .001f);
    assert(fabsf(out.y/out.w - (20.5f + cells*4)) < .001f);
    /* Subdivision must preserve the same perspective-correct camera
     * surface for both lighting and the shadow caster. */
    assert(out.view_pos[3] && fabsf(out.view_pos[0]-1.f) < .001f);
    assert(fabsf(out.view_pos[1]-2.f) < .001f && fabsf(out.view_pos[2]-out.w) < .001f);
    assert(out.grid_raw == (cells*8 | (cells*8 << 8)));
    assert(fabsf(out.u - cells*16.f/3) < .001f);
    assert(fabsf(out.v - cells*8.f) < .001f);
    assert(out.grid_uv == ((cells*16) << 16 | (cells*16) << 24));
    PgxpVtx neighbor;
    assert(pgxp_lookup(center-52+20, raw, &neighbor));
    assert(neighbor.x == out.x && neighbor.y == out.y && neighbor.w == out.w);
    assert(pgxp_lookup(base+52*(cells*cells-1)+44, corners[3].raw, &out));
    assert(out.view_pos[3]);
    // A shared grid corner can fall just outside the generic SXY
    // tolerance. A different UV or a generic lookup must still fail.
    for (unsigned i = 0; i < 4; i++) corners[i].x += 2.8f * corners[i].w;
    pgxp_gt4_grid(base, cells, corners);
    assert(!pgxp_lookup(center+8, raw, &out));
    assert(!pgxp_lookup_packet(center+8, raw, 3, &out));
    assert(pgxp_lookup_packet(center+8, raw, neighbor.grid_raw, &out));
    assert(!pgxp_lookup_packet(center+8, raw+1, neighbor.grid_raw, &out));
    for (unsigned i = 0; i < 4; i++) corners[i].x -= 2.8f * corners[i].w;
    corners[3].view_pos[3] = 0;
    pgxp_gt4_grid(base, cells, corners);
    assert(pgxp_lookup(center+8, raw, &out));
    assert(!out.view_pos[3]); /* Do not invent a position from three corners. */
    pgxp_reset();
}

int main(void) {
    const uint32_t a = 0x0014000a, b = 0x0028001e;
    PgxpVtx p;
    g_pgxp = g_pgxp_cpu = g_pgxp_cache = true;
    pgxp_project((PgxpVtx){1025, 2075, 100, a, false, false, {1,2,100,1}, 0, 0, 0, 0});
    pgxp_mfc2(8, 14);
    pgxp_gte_push(6100, 8050, 200, b, false);
    PgxpWord pending = pgxp_load_word(op(0x12, 8) | (14 << 11), 0, NULL);
    pgxp_sw(0x100, 8);
    assert(pgxp_lookup(0x100, a, &p)); /* delay slot still sees old value */
    assert(p.view_pos[3] && p.view_pos[2] == 100);
    pgxp_commit(9, pending);
    pgxp_alu(0x3108ffff, a, 0, 10);
    pgxp_alu(0x01214824, b, 0xffff0000, 0x280000);
    pgxp_alu(0x01094025, 10, 0x280000, 0x28000a);
    pgxp_sw(0x104, 8);
    assert(pgxp_lookup(0x104, 0x28000a, &p));
    assert(fabsf(p.x/p.w - 10.25f) < .001f && fabsf(p.y/p.w - 40.25f) < .001f);
    assert(!pgxp_lookup(0x104, b, &p));
    for (unsigned k = 1; k < 4; k++) {
        unsigned addr = 0x110 + k;
        pgxp_store_word(op(0x2e, 8), addr);
        pgxp_store_word(op(0x2a, 8), addr+3);
        PgxpWord partial = pgxp_load_word(op(0x26, 4), addr, NULL);
        pgxp_commit(4, pgxp_load_word(op(0x22, 4), addr+3, &partial));
        pgxp_sw(0x120, 4);
        assert(pgxp_lookup(0x120, 0x28000a, &p));
    }
    pgxp_commit(5, pgxp_load_word(op(0x25, 5), 0x106, NULL));
    pgxp_store_word(op(0x29, 5), 0x126);
    pgxp_store_word(op(0x29, 8), 0x124);
    assert(pgxp_lookup(0x124, 0x28000a, &p));
    assert(!p.view_pos[3]);
    pgxp_commit(6, pgxp_load_word(op(0x25, 6), 0x100, NULL));
    pgxp_alu((6<<16)|(7<<11)|(1<<6)|2, 0, 10, 5); /* SRL */
    pgxp_store_word(op(0x29, 7), 0x124);
    assert(pgxp_lookup(0x124, 0x280005, &p));
    assert(fabsf(p.x/p.w - 5.125f) < .001f);
    pgxp_alu((1<<21)|(7<<16)|(6<<11)|4, 1, 5, 10); /* SLLV */
    pgxp_store_word(op(0x29, 6), 0x124);
    assert(pgxp_lookup(0x124, 0x28000a, &p));
    assert(fabsf(p.x/p.w - 10.25f) < .001f);
    assert(pgxp_cached(a, &p));
    g_gpu_frame_counter++;
    assert(!pgxp_cached(a, &p));
    PgxpWord saved[32];
    pgxp_save_gpr(saved);
    /* Exercise the same inline helpers as generated stores, loads and
     * arithmetic. Aliased RAM and scratchpad must preserve all tags. */
    const uint32_t addr[] = {0x154, 0x80600154u, 0x1f800340, 0x1fc00000};
    for (unsigned j = 0; j < sizeof addr / sizeof *addr; ++j) {
        shadow_store(op(0x2b, 8), addr[j]);
        const unsigned loads[] = {0x20, 0x24, 0x21, 0x25, 0x23, 0x22, 0x26};
        for (unsigned k = 0; k < sizeof loads / sizeof *loads; ++k) {
            uint32_t insn = op(loads[k], 8);
            PgxpWord ref = pgxp_load_word(insn, addr[j], NULL);
            PgxpWord got = shadow_load(insn, addr[j], NULL);
            assert(!memcmp(&got, &ref, sizeof got));
            if (loads[k] == 0x23 && j < 3)
                assert(!memcmp(&got, &saved[8], sizeof got));
        }
    }
    for (unsigned cpu = 0; cpu < 2; cpu++) {
        g_pgxp_cpu = cpu != 0;
        for (unsigned j = 0; j < sizeof addr / sizeof *addr; ++j)
            for (unsigned off = 0; off < 4; off++)
                for (unsigned load = 0x21; load <= 0x25; load += 4) {
                    PgxpWord ref = pgxp_load_word(op(load, 8), addr[j] + off, NULL);
                    PgxpWord got = shadow_load(op(load, 8), addr[j] + off, NULL);
                    assert(!memcmp(&got, &ref, sizeof got));
                }
    }
    shadow_alu(op(9, 8) | 10, 0, 0, 8, 0, 0x28000a, 10);
    shadow_store(op(0x2b, 8), 0x128);
    assert(!pgxp_lookup(0x128, 0x28000a, &p));
    pgxp_restore_gpr(saved);
    shadow_alu((8u << 21) | (8u << 11) | 0x21u, 8, 0, 8, 0x28000a, 0, 0x28000a);
    shadow_store(op(0x2b, 8), 0x128);
    assert(pgxp_lookup(0x128, 0x28000a, &p));
    pgxp_restore_gpr(saved);
    /* Untagged ALU operands must invalidate a reused destination
     * even if the integer result matches the previous projection. */
    pgxp_alu((2u << 21) | (3u << 16) | (8u << 11) | 0x21u, 0x280000, 10, 0x28000a);
    pgxp_sw(0x128, 8);
    assert(!pgxp_lookup(0x128, 0x28000a, &p));
    pgxp_restore_gpr(saved);
    /* Byte loads and untagged immediates must drop the old destination. */
    pgxp_sw(0x12c, 8);
    for (unsigned opcode = 0x20; opcode <= 0x24; opcode += 4) {
        PgxpWord bytes = pgxp_load_word(op(opcode, 8), 0x12c, &saved[8]);
        assert(!(bytes.byte[0] | bytes.byte[1] | bytes.byte[2] | bytes.byte[3]));
    }
    pgxp_alu(op(9, 8) | 10, 0, 0, 10);
    pgxp_sw(0x128, 8);
    assert(!pgxp_lookup(0x128, 0x28000a, &p));
    pgxp_restore_gpr(saved);
    pgxp_commit(8, (PgxpWord){0});
    pgxp_sw(0x128, 8);
    assert(!pgxp_lookup(0x128, 0x28000a, &p));
    pgxp_restore_gpr(saved);
    pgxp_sw(0x12c, 8);
    assert(pgxp_lookup(0x12c, 0x28000a, &p));
    assert(!pgxp_lookup(0x128, 0x28000a, &p)); /* RAM isn't rolled back */

    /* Pixel 10 covers [10,11). With tolerance 2, both sides of that
     * interval should allow the same additional distance. */
    const float samples[] = {7.9f, 8.1f, 12.1f, 13.1f};
    for (unsigned i = 0; i < 4; i++) {
        pgxp_gte_push(samples[i]*100, 2000, 100, a, false);
        pgxp_mfc2(8, 14);
        pgxp_sw(0x130, 8);
        assert(pgxp_lookup(0x130, a, &p) == (i == 1 || i == 2));
        assert(!pgxp_lookup(0x130, b, &p));
    }
    pgxp_reset();
    assert(!pgxp_lookup(0x124, 0x28000a, &p));
    test_grid(2);
    test_grid(4);
    return 0;
}
