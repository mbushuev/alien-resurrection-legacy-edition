/* Standalone test of precision tracking with fabricated projection data. */
#include "psx.h"
#include <assert.h>
#include <math.h>
#include <stdlib.h>

uint64_t g_gpu_frame_counter = 1;
uint8_t g_ram[0x200000], g_scratch[0x400];
CPU *g_cpu;
void log_msg(int level, const char *sys, const char *fmt, ...) { (void)level; (void)sys; (void)fmt; }
_Noreturn void fatal(const char *fmt, ...) { (void)fmt; abort(); }
uint32_t bus_read32(uint32_t addr) { (void)addr; abort(); }

static uint32_t op(unsigned opcode, unsigned rt) { return opcode << 26 | rt << 16; }

int main(void) {
    const uint32_t a = 0x0014000a, b = 0x0028001e;
    PgxpVtx p;
    g_pgxp = g_pgxp_cpu = g_pgxp_cache = true;
    pgxp_project((PgxpVtx){1025, 2075, 100, a, false, false, {1,2,100,1}});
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
    pgxp_reset();
    assert(!pgxp_lookup(0x124, 0x28000a, &p));
    return 0;
}
