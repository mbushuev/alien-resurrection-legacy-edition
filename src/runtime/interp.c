/*
 * MIPS I interpreter with branch- and load-delay semantics.
 *
 * Used (1) to run all of the game's code in interpreted builds, which
 * contain no game code (g_interp_only), (2) as a fallback when control
 * reaches an address without a recompiled function and (3) by the lockstep
 * verifier, which runs a function both ways and compares the outcome.
 *
 * Like the recompiled code it calls the native overrides (native.c) when
 * control reaches their addresses, and feeds precision geometry (PGXP) the
 * same register/memory moves of projected vertices.
 */
#include "psx.h"
#include "savestate.h"
#include "pgxp_inline.h"
#include "legacy.h"
#include "sound_path.h"

/* When true, jal/jalr targets that have recompiled code are executed
 * natively; when false everything is interpreted (verification). */
bool g_interp_call_native = true;
/* Optional per-block hook for trace comparison. */
void (*g_interp_block_hook)(uint32_t pc);

/* Retired instructions. Base cost and event checks are batched in 64s. Kept
 * across nested runs, so a save state can carry it. */
static uint64_t g_steps;

/* native overrides being run, innermost last (save states, savestate.c) */
uint32_t g_ov_chain[16];
int g_ov_depth;

void interp_state(StateIO *s) {
    state_section(s, "INTP");
    STATE(s, g_steps);
}

static inline uint32_t sx16(uint32_t v) { return (uint32_t)(int32_t)(int16_t)v; }

typedef struct {
    int reg;
    uint32_t val;
    PgxpWord shadow;
} PendingLoad;

static inline void retire_load(CPU *c, const PendingLoad *load) {
    c->r[load->reg] = load->val;
    if (g_pgxp)
        g_pgxp_gpr[load->reg] = load->shadow;
}

/* USA gameplay waits for the VBlank handler to clear gp+0x170.
 * After a taken back edge, sixteen passes of the same lw/nop/beq/nop
 * loop return to the same load, with identical registers, load delay,
 * PGXP shadow and 64-instruction phase. Skip only batches strictly
 * before the next event. The event batch still runs instruction by
 * instruction, even when the interrupt falls in a delay slot. */
static void idle_frame_wait(CPU *c) {
    if (!g_legacy_active || !g_legacy_60 || g_region != REGION_USA ||
        g_cycle_scale >= 32 || !g_cycle_scale || g_verify_count ||
        c->r[2] != 1 || c->r[3] != 1 || (c->r[28] & 0x1fffffffu) != 0xa4574 ||
        mem_r32(0xa46e4) != 1 || mem_r32(0x30e74) != 0x8f820170 ||
        mem_r32(0x30e78) || mem_r32(0x30e7c) != 0x1043fffd || mem_r32(0x30e80))
        return;
    int64_t gap = c->next_event - c->cycles;
    if (gap <= 0 || gap > PSX_NTSC_FRAME_CYCLES) return;
    uint32_t cost = (64 * g_cycle_scale) >> 4;
    uint32_t batches = (uint32_t)(gap - 1) / cost;
    c->cycles += batches * cost;
    g_steps += batches * 64;
}

void interp_run(CPU *c, uint32_t pc, uint32_t stop_ra) {
    PendingLoad pend = {0};
    uint32_t next_pc = pc + 4;
    bool observe_camera = g_pgxp || spu_uses_listener();
    uint32_t camera_return = UINT32_MAX;
    uint32_t camera_pc = rg(0x8001EEC0u) & 0x1FFFFFFFu;
    uint32_t weapon_return = UINT32_MAX;
    uint32_t weapon_pc = rg(0x80020848u) & 0x1FFFFFFFu;
    bool in_delay = false;
    uint32_t branch_target = 0;
    bool branch_taken = false;

    for (;;) {
        /* Observe the weapon pass without installing an optional override.
         * Its packets may reach DMA after the function has returned. */
        if (observe_camera && !in_delay) {
            if (pc == camera_return) {
                camera_observe(c->gte.ctrl, false);
                camera_return = UINT32_MAX;
            } else if ((pc & 0x1FFFFFFFu) == camera_pc)
                camera_return = c->r[31];
        }
        if (g_pgxp && !in_delay) {
            if (pc == weapon_return) {
                weapon_return = UINT32_MAX;
                g_camera.drawing_weapon = false;
            } else if ((pc & 0x1FFFFFFFu) == weapon_pc && !g_camera.drawing_weapon) {
                weapon_return = c->r[31];
                g_camera.drawing_weapon = true;
            }
        }
        if (pc == stop_ra && !in_delay)
            break;
        uint32_t p = pc & 0x1FFFFFFFu;
        if (p >= 0x00200000 && !(p >= 0x1FC00000))
            fatal("interpreter: pc out of RAM: %08X", pc);
        uint32_t w = mem_r32(pc);
        c->pc = pc;
        if (++g_steps % 64 == 0) {
            c->cycles += (64 * g_cycle_scale) >> (guest_timing() ? 5 : 4);
            if (c->cycles >= c->next_event)
                cpu_service_events(c);
        }

        /* Leave the preceding shadow in place until the instruction
         * actually produces a new load. On Win64, copying the entire
         * pending record through the main loop spills the tag vector. */
        int load_reg = 0;
        uint32_t load_val = 0;

        uint32_t op = w >> 26, rs = (w >> 21) & 31, rt = (w >> 16) & 31,
                 rd = (w >> 11) & 31, sa = (w >> 6) & 31, fn = w & 63;
        uint32_t imm = w & 0xFFFF, simm = sx16(w);
        uint32_t RS = c->r[rs], RT = c->r[rt];
        uint32_t wr_reg = 0, wr_val = 0;
        bool is_branch = false;
        bool take = false;
        uint32_t target = 0;
        bool link = false;
        uint32_t link_reg = 31;

        /* At stock speed start with one clock per instruction. Approximate
         * stalls from main RAM loads and a 4 KiB direct-mapped I-cache.
         * The costs are estimates from the USA trace. Scratchpad
         * and MMIO are outside the 8 MiB RAM mirror. Fetch from memory as
         * usual, even on a tag hit, so modified guest code stays visible. */
        if (guest_timing()) {
            uint32_t line = p >> 4;
            uint32_t *tag = &g_timing.icache[line & 255];
            uint32_t stall = 0;
            if (*tag != line) {
                *tag = line;
                stall = 11;
            }
            if (((op >= 0x20 && op <= 0x26) || op == 0x32) &&
                ((RS + simm) & 0x1FFFFFFFu) < 0x800000u)
                stall += 5;
            if (stall)
                c->cycles += (stall * g_cycle_scale) >> 5;
        }
        switch (op) {
        case 0x00:
            switch (fn) {
            case 0x00: wr_reg = rd; wr_val = RT << sa; break;
            case 0x02: wr_reg = rd; wr_val = RT >> sa; break;
            case 0x03: wr_reg = rd; wr_val = (uint32_t)((int32_t)RT >> sa); break;
            case 0x04: wr_reg = rd; wr_val = RT << (RS & 31); break;
            case 0x06: wr_reg = rd; wr_val = RT >> (RS & 31); break;
            case 0x07: wr_reg = rd; wr_val = (uint32_t)((int32_t)RT >> (RS & 31)); break;
            case 0x08: is_branch = true; take = true; target = RS; break;
            case 0x09: is_branch = true; take = true; target = RS; link = true; link_reg = rd; break;
            case 0x0C:
                hle_syscall(c, (w >> 6) & 0xFFFFF);
                break;
            case 0x0D: hle_break(c, pc, (w >> 6) & 0xFFFFF); break;
            case 0x10: wr_reg = rd; wr_val = c->hi; break;
            case 0x11: c->hi = RS; break;
            case 0x12: wr_reg = rd; wr_val = c->lo; break;
            case 0x13: c->lo = RS; break;
            case 0x18: { int64_t m = (int64_t)(int32_t)RS * (int32_t)RT; c->lo = (uint32_t)m; c->hi = (uint32_t)((uint64_t)m >> 32); break; }
            case 0x19: { uint64_t m = (uint64_t)RS * RT; c->lo = (uint32_t)m; c->hi = (uint32_t)(m >> 32); break; }
            case 0x1A: cpu_div(c, RS, RT); break;
            case 0x1B: cpu_divu(c, RS, RT); break;
            case 0x20: case 0x21:
                wr_reg = rd; wr_val = RS + RT;
                break;
            case 0x22: case 0x23: wr_reg = rd; wr_val = RS - RT; break;
            case 0x24: wr_reg = rd; wr_val = RS & RT; break;
            case 0x25:
                wr_reg = rd; wr_val = RS | RT;
                break;
            case 0x26: wr_reg = rd; wr_val = RS ^ RT; break;
            case 0x27: wr_reg = rd; wr_val = ~(RS | RT); break;
            case 0x2A: wr_reg = rd; wr_val = (int32_t)RS < (int32_t)RT; break;
            case 0x2B: wr_reg = rd; wr_val = RS < RT; break;
            default: hle_invalid(c, pc, w);
            }
            break;
        case 0x01: {
            bool ge = (rt & 1);
            bool cond = ge ? ((int32_t)RS >= 0) : ((int32_t)RS < 0);
            is_branch = true;
            take = cond;
            target = pc + 4 + (simm << 2);
            if ((rt & 0x1E) == 0x10) { link = true; link_reg = 31; }
            break;
        }
        case 0x02: is_branch = true; take = true; target = ((pc + 4) & 0xF0000000u) | ((w & 0x3FFFFFF) << 2); break;
        case 0x03: is_branch = true; take = true; target = ((pc + 4) & 0xF0000000u) | ((w & 0x3FFFFFF) << 2); link = true; break;
        case 0x04: is_branch = true; take = RS == RT; target = pc + 4 + (simm << 2); break;
        case 0x05: is_branch = true; take = RS != RT; target = pc + 4 + (simm << 2); break;
        case 0x06: is_branch = true; take = (int32_t)RS <= 0; target = pc + 4 + (simm << 2); break;
        case 0x07: is_branch = true; take = (int32_t)RS > 0; target = pc + 4 + (simm << 2); break;
        case 0x08: case 0x09:
            wr_reg = rt; wr_val = RS + simm;
            break;
        case 0x0A: wr_reg = rt; wr_val = (int32_t)RS < (int32_t)simm; break;
        case 0x0B: wr_reg = rt; wr_val = RS < simm; break;
        case 0x0C: wr_reg = rt; wr_val = RS & imm; break;
        case 0x0D:
            wr_reg = rt; wr_val = RS | imm;
            break;
        case 0x0E: wr_reg = rt; wr_val = RS ^ imm; break;
        case 0x0F: wr_reg = rt; wr_val = imm << 16; break;
        case 0x10:
            if (rs == 0) { load_reg = (int)rt; load_val = cop0_read(c, (int)rd); }
            else if (rs == 4) cop0_write(c, (int)rd, RT);
            else if (rs == 0x10 && fn == 0x10) cop0_rfe(c);
            break;
        case 0x12:
            if (rs & 0x10) {
                gte_command(c, w & 0x1FFFFFF);
                if (g_pgxp && g_camera.drawing_weapon && w == 0x4a486012u)
                    pgxp_weapon_matrix(c, p);
            } else if (rs == 0) {
                load_reg = (int)rt; load_val = gte_read_data(c, (int)rd);
            }
            else if (rs == 2) { load_reg = (int)rt; load_val = gte_read_ctrl(c, (int)rd); }
            else if (rs == 4) {
                gte_write_data(c, (int)rd, RT);
                if (rd >= 12 && rd <= 15)
                    PGXP_MTC2((int)rd, (int)rt);
            }
            else if (rs == 6) gte_write_ctrl(c, (int)rd, RT);
            break;
        case 0x20: load_reg = (int)rt; load_val = (uint32_t)(int32_t)(int8_t)mem_r8(RS + simm); break;
        case 0x21: load_reg = (int)rt; load_val = sx16(mem_r16(RS + simm)); break;
        case 0x22: { uint32_t base = (pend.reg == (int)rt) ? pend.val : RT; load_reg = (int)rt; load_val = mem_lwl(base, RS + simm); break; }
        case 0x23:
            load_reg = (int)rt; load_val = mem_r32(RS + simm);
            break;
        case 0x24: load_reg = (int)rt; load_val = mem_r8(RS + simm); break;
        case 0x25: load_reg = (int)rt; load_val = mem_r16(RS + simm); break;
        case 0x26: { uint32_t base = (pend.reg == (int)rt) ? pend.val : RT; load_reg = (int)rt; load_val = mem_lwr(base, RS + simm); break; }
        case 0x28: mem_w8(RS + simm, RT); break;
        case 0x29: mem_w16(RS + simm, RT); break;
        case 0x2A: mem_swl(RS + simm, RT); break;
        case 0x2B:
            mem_w32(RS + simm, RT);
            break;
        case 0x2E: mem_swr(RS + simm, RT); break;
        case 0x32:
            gte_write_data(c, (int)rt, mem_r32(RS + simm));
            if (rt >= 12 && rt <= 15)
                PGXP_LWC2((int)rt, RS + simm);
            break;
        case 0x3A:
            mem_w32(RS + simm, gte_read_data(c, (int)rt));
            break;
        default: hle_invalid(c, pc, w);
        }

        if (unlikely(g_legacy_active && p < LEGACY_SITE_END && g_legacy_sites[p >> 2])) {
            LegacySite site = (LegacySite)g_legacy_sites[p >> 2];
            if (legacy_site_word(site) == w) {
                if (load_reg) load_val = legacy_result(c, site, load_val);
                else if (wr_reg) wr_val = legacy_result(c, site, wr_val);
            }
        }
        if (g_pgxp) {
            if ((op >= 0x28 && op <= 0x2B) || op == 0x2E || op == 0x3A)
                shadow_store(w, RS + simm);
        }
        if (g_trace_pgxp && g_pgxp) {
            if ((op >= 0x28 && op <= 0x2B) || op == 0x2E || op == 0x3A)
                pgxp_trace_write(RS + simm, pc, w);
            if (wr_reg && (op == 0 || (op >= 8 && op <= 14)) &&
                wr_val != RS && wr_val != RT)
                pgxp_trace_op(pc, w, (int)rs, op == 0 ? (int)rt : 0, RS, RT);
        }
        if (wr_reg && g_pgxp)
            shadow_alu(w, rs, rt, wr_reg, RS, RT, wr_val);
        /* retire the previous load (unless this instruction overwrote it) */
        if (load_reg) {
            /* Unaligned pairs can forward the still pending value.
             * Read its shadow before retiring the preceding load. */
            PgxpWord shadow = {0};
            if (g_pgxp)
                shadow = shadow_load(w, RS + simm,
                    pend.reg == load_reg ? &pend.shadow : NULL);
            if (pend.reg) retire_load(c, &pend);
            pend.shadow = shadow;
            pend.val = load_val;
        } else {
            if (pend.reg && pend.reg != (int)wr_reg)
                retire_load(c, &pend);
            if (wr_reg)
                c->r[wr_reg] = wr_val;
        }
        pend.reg = load_reg;
        c->r[0] = 0;

        if (in_delay) {
            in_delay = false;
            if (branch_taken) {
                pc = branch_target;
                next_pc = pc + 4;
                if (g_interp_block_hook)
                    g_interp_block_hook(pc);
                else if (unlikely((pc & 0x1fffffffu) == 0x30e74 && p == 0x30e80))
                    idle_frame_wait(c);
                continue;
            }
            pc = next_pc;
            next_pc = pc + 4;
            continue;
        }
        if (is_branch) {
            if (link)
                c->r[link_reg] = pc + 8;
            uint32_t tp = target & 0x1FFFFFFFu;
            if (take && (tp == 0xA0 || tp == 0xB0 || tp == 0xC0)) {
                /* BIOS vector: run the delay slot (it sets t1), then the
                 * HLE call; continue at ra (jump) or after the call */
                uint32_t ret = pc + 8;
                interp_run(c, pc + 4, pc + 8);
                if (tp == 0xA0) bios_call_A0(c);
                else if (tp == 0xB0) bios_call_B0(c);
                else bios_call_C0(c);
                pc = link ? ret : c->r[31];
                next_pc = pc + 4;
                continue;
            }
            if (take && g_interp_only) {
                RecompFunc ov = native_lookup(target);
                if (ov) {
                    /* native override: run the delay slot, then the native
                     * function as a call (jal/jalr) or a tail call (j/jr,
                     * returning to the current ra) */
                    uint32_t ret = pc + 8;
                    interp_run(c, pc + 4, pc + 8);
                    if (link)
                        c->r[link_reg] = ret;
                    uint32_t back = link ? ret : c->r[31];
                    if (g_ov_depth < (int)(sizeof g_ov_chain / sizeof g_ov_chain[0]))
                        g_ov_chain[g_ov_depth] = target;
                    g_ov_depth++;
                    unsigned loads = g_state_loads;
                    ov(c);
                    g_ov_depth--;
                    /* a save state loaded inside the override resumes the
                     * caller it was taken in: its return address */
                    pc = loads == g_state_loads ? back : c->r[31];
                    next_pc = pc + 4;
                    if (pend.reg) {
                        retire_load(c, &pend);
                        pend.reg = 0;
                    }
                    continue;
                }
            }
            if (take && link && g_interp_call_native && !g_interp_only &&
                module_lookup(target)) {
                /* run delay slot first */
                uint32_t ds = pc + 4;
                uint32_t ret = pc + 8;
                interp_run(c, ds, ds + 4);
                c->r[link_reg] = ret;
                call_indirect(c, target);
                pc = ret;
                next_pc = pc + 4;
                if (pend.reg) {
                    retire_load(c, &pend);
                    pend.reg = 0;
                }
                continue;
            }
            in_delay = true;
            branch_taken = take;
            branch_target = target;
            pc += 4;
            next_pc = pc + 4;
            continue;
        }
        pc = next_pc;
        next_pc = pc + 4;
    }
    if (weapon_return != UINT32_MAX)
        g_camera.drawing_weapon = false;
    if (pend.reg)
        retire_load(c, &pend);
    c->r[0] = 0;
}

void interp_call(CPU *c, uint32_t addr) {
    interp_run(c, addr, c->r[31]);
}
