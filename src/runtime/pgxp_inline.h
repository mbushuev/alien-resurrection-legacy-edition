/* Private fast paths shared by the interpreter and PGXP. Keep the
 * everyday RAM transfers inline. The full operations handle special
 * registers, unaligned merges and partially tagged values. */
#pragma once
#include "pgxp.h"
#include <stddef.h>

extern PgxpWord g_pgxp_gpr[32], g_pgxp_ram[0x200000 / 4], g_pgxp_spad[0x400 / 4];

static inline PgxpWord *pgxp_mem_slot(uint32_t a) {
    uint32_t p = a & 0x1FFFFFFFu;
    if (p < 0x00800000u)
        return &g_pgxp_ram[(p & 0x1FFFFC) >> 2];
    if ((p & 0xFFFFFC00u) == 0x1F800000u)
        return &g_pgxp_spad[(p & 0x3FC) >> 2];
    return NULL;
}

static inline void shadow_alu(uint32_t w, unsigned rs, unsigned rt, unsigned dest,
                              uint32_t a, uint32_t b, uint32_t result) {
    PgxpWord x = g_pgxp_gpr[rs], y = g_pgxp_gpr[rt];
    /* Every output tag originates in an input. An empty result still
     * invalidates the previous destination, even when it aliases a source. */
    if (!(x.byte[0] | x.byte[1] | x.byte[2] | x.byte[3] |
          y.byte[0] | y.byte[1] | y.byte[2] | y.byte[3]))
        g_pgxp_gpr[dest] = (PgxpWord){0};
    else
        pgxp_alu(w, a, b, result);
}

static inline PgxpWord shadow_load(uint32_t w, uint32_t addr, const PgxpWord *forward) {
    unsigned op = w >> 26;
    if (op == 0x23) {
        const PgxpWord *slot = pgxp_mem_slot(addr);
        return slot ? *slot : (PgxpWord){0};
    }
    if (op == 0x20 || op == 0x24) return (PgxpWord){0};
    if (op == 0x21 || op == 0x25) {
        const PgxpWord *slot = pgxp_mem_slot(addr);
        if (!g_pgxp_cpu || !slot || (addr & 1)) return (PgxpWord){0};
        unsigned k = addr & 2;
        return (PgxpWord){{slot->byte[k], slot->byte[k+1], 0, 0}};
    }
    return pgxp_load_word(w, addr, forward);
}

static inline void shadow_store(uint32_t w, uint32_t addr) {
    if ((w >> 26) == 0x2b) {
        PgxpWord *slot = pgxp_mem_slot(addr);
        if (slot) *slot = g_pgxp_gpr[(w >> 16) & 31];
    } else pgxp_store_word(w, addr);
}
