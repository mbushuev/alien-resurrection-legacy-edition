/* Operations which run once per game update in the USA release. No
 * changes to GAME_FRAME_COUNTER itself: object de-duplication, interrupts
 * and unrelated calls must see the real frame number. */
#include "psx.h"
#include "legacy.h"

bool g_legacy_active, g_legacy_title, g_legacy_demo;
float g_demo_phase;
uint64_t g_demo_fields;
bool g_legacy_60, g_legacy_balance;

const uint8_t g_legacy_sites[LEGACY_SITE_END / 4] = {
#define SITE(name, pc, word) [(pc) >> 2] = SITE_##name,
#include "legacy_sites.inc"
#undef SITE
};

uint32_t legacy_site_word(LegacySite site) {
    static const uint32_t words[SITE_COUNT] = {
#define SITE(name, pc, word) [SITE_##name] = word,
#include "legacy_sites.inc"
#undef SITE
    };
    return words[site];
}

static bool playing(void) {
    if (g_region != REGION_USA || mem_r32(rg(0x800A48C4u)))
        return false;
    unsigned level = mem_r8(rg(0x800A4612u));
    uint32_t player = mem_r32(rg(0x800A49E8u)) & 0x1fffffffu;
    return level >= 1 && level <= 12 && player >= 0x10000 && player <= 0x1ffe00;
}

bool legacy_gameplay(void) {
    const Module *m = module_current();
    return m && !strcmp(m->name, "ALIEN.BIN") && playing();
}

/* Measured in the game's own elapsed VBlanks. No host accumulator
 * survives a load or needs to be added to save states. */
static uint32_t elapsed(void) { return mem_r32(rg(0x800A49C4u)); }
static uint32_t step(void) { return mem_r32(rg(0x800A86A4u)); }

/* The egg callback creates a facehugger without a level template.
 * Only its post-implantation combat runs at single-refresh speed.
 * Placed facehuggers still use the ordinary two-refresh leap. */
bool legacy_hatched(uint32_t obj) {
    return mem_r16(obj + 322) == 19 && !mem_r32(obj + 124) &&
           (mem_r32(obj + 176) == 0x6e22c || mem_r32(obj + 180) == 0x6e22c) &&
           (mem_r32(mem_r32(0xa49e8) + 40) & 0x20000000u);
}

bool legacy_skip_contact(void) {
    return g_legacy_active && g_legacy_60 && playing() && step() == 1 && (elapsed() & 1);
}

/* Fold a periodic test onto elapsed time. A long update may cross the
 * boundary without landing on it. Emit at most one event per update. */
static bool crossed(uint32_t now, uint32_t delta, uint32_t period) {
    return delta && now % period < delta;
}

static uint32_t balance_result(const CPU *c, LegacySite site, uint32_t original) {
    uint8_t level = mem_r8(rg(0x800A4612u));
    if (site == SITE_FACE_DAMAGE) {
        /* Direct contact in L08S04 can hit on both ascent and descent.
         * On Normal this gives a full-health player ten hits instead of
         * nine. Keep the guest's own difficulty scaling and hit timing. */
        uint32_t src = c->r[21] & 0x1fffffffu;
        uint32_t player = mem_r32(rg(0x800A49E8u)) & 0x1fffffffu;
        if (level == 8 && mem_r8(rg(0x800A4613u)) == 4 &&
            src >= 0x10000 && src <= 0x1ffe00 && mem_r16(src + 0x142) == 19 &&
            (c->r[4] & 0x1fffffffu) == player && original == 409) return 342;
        return original;
    }
    if (site == SITE_PISTOL)
        return original == 255 ? 256 : original;
    if (site == SITE_PICKUP) {
        /* a3 is the item number minus 48 at this load. Leave starting
         * inventory and the original negative/infinite case alone. */
        if (!g_extra_ammo && level >= 6 && level <= 9) {
            if (c->r[7] == 9 && original == 4) return 6;
            if (c->r[7] == 10 && original == 60) return 70;
        }
        return original;
    }
    /* Identify only the verified wave templates. L05S06's scripted
     * chase and unrelated scripts never go through these adjustments. */
    if (level != 7 && level != 8) return original;
    unsigned section = mem_r8(rg(0x800A4613u));
    uint32_t tpl = c->r[20] & 0x1fffffffu;
    if (tpl < 0x10000 || tpl > 0x1fffcc) return original;
    unsigned mask = mem_r16(tpl + 42), cd = mem_r16(tpl + 44);
    int alive = (int16_t)mem_r16(tpl + 48);
    unsigned initial, limit;
    if (level == 7 && section == 8 && mask == 16 && !cd && alive == 10) {
        if (site == SITE_SPAWN_MAX) return 4;
        if (site == SITE_SPAWN_WAIT) return 4;
        initial = 65535;
        limit = 6;
    } else if (level == 7 && section == 4 && mask == 1 && alive == -1 && (cd == 2 || cd == 5)) {
        initial = 15;
        limit = 8;
    } else if (level == 7 && section == 9 && mask == 1 && alive == -1 && cd == 15) {
        initial = 20;
        limit = 8;
    } else if (level == 8 && section == 4 && mask == 1 &&
               ((alive == 2 && cd == 3) || (alive == 3 && cd == 2))) {
        initial = 10;
        limit = 6;
    } else return original;
    /* The guest decrements after a successful spawn and follows its
     * normal completion path at zero. Never reinitialize a spent wave. */
    return site == SITE_SPAWN_LEFT && original == initial - limit + 1 ? 1 : original;
}

/* The pursuit loop uses max(|x|, |z|) + min(|x|, |z|)/2 at 0x36b54.
 * Preserve sub-unit precision when entering the 64-unit attack zone. */
static uint32_t face_range(uint32_t obj, uint32_t target) {
    uint32_t x = mem_r32(target + 48) - mem_r32(obj + 48);
    uint32_t z = mem_r32(target + 56) - mem_r32(obj + 56);
    if ((int32_t)x < 0) x = 0u - x;
    if ((int32_t)z < 0) z = 0u - z;
    return x > z ? x + z / 2 : z + x / 2;
}

/* Use the other active warrior's state to distinguish a solo script
 * from a crowded approach. A count by type also includes stationary
 * scenery and actors still waiting on their script. No host state to
 * rebuild on save/load. */
typedef enum { PATH_PARTNER, RUN_PARTNER, GROUP_COMBAT, GROUP_CHASE } WarriorCheck;

static bool warrior_group(uint32_t self, WarriorCheck check) {
    unsigned active = 0;
    bool chasing = false;
    for (uint32_t obj = 0x10d1d0; obj < 0x10d1d0 + 96 * 388; obj += 388) {
        if (obj == (self & 0x1fffffffu) || !mem_r8(obj + 384) || mem_r16(obj + 322) != 21)
            continue;
        uint32_t ai = mem_r32(obj + 100) & 0x1fffffffu;
        if (ai < 0x10000 || ai > 0x1fff80) continue;
        unsigned action = mem_r8(ai + 2);
        if (check == PATH_PARTNER) {
            if (action == 1 || action == 4) return true;
            continue;
        }
        if (action == 4) chasing = true;
        else if (action < 9 || action > 15) continue;
        if (check == RUN_PARTNER) return true;
        if (++active >= 2 && (check == GROUP_COMBAT || chasing)) return true;
    }
    return false;
}

uint32_t legacy_result(const CPU *c, LegacySite site, uint32_t original) {
    if (!g_legacy_active || !playing()) return original;
    /* The reload helper treats a combined total of zero like an
     * unlimited reserve. If both counts are zero, take its "full"
     * exit instead. A negative reserve still means unlimited. */
    if (site == SITE_RELOAD_CAP)
        return !c->r[7] && !c->r[6] ? 0 : original;
    if (site == SITE_PICKUP && c->r[7] >= 8 && c->r[7] < 16 && c->r[6] <= INT16_MAX) {
        uint32_t amount = g_legacy_balance ? balance_result(c, site, original) : original;
        uint32_t room = INT16_MAX - c->r[6];
        return amount > room ? room : amount;
    }
    if (site == SITE_SPAWN_MAX) {
        /* Mirror the free-slot scan at 0x3cb14. This caller uses the
         * allocator's -1 result as an index. Take its normal capacity
         * exit, so it can retry without consuming the wave. */
        unsigned i = 0;
        while (i < 96 && mem_r8(0x10d1d0 + 388*i + 384)) i++;
        if (i == 96) return 0;
    }
    if (site >= SITE_PISTOL)
        return g_legacy_balance ? balance_result(c, site, original) : original;
    if (!g_legacy_60) return original;
    uint32_t now = elapsed(), delta = step();
    if (!delta || delta > 8) return original;
    switch (site) {
    /* The consuming instructions test divisibility, not elapsed time. */
    case SITE_ACID:
        /* Acid collision checks at 0x152d8 run every four updates.
         * During group attacks those updates span three refreshes.
         * Only scan the actors when the two cadences disagree. */
        if (crossed(now, delta, 8) != crossed(now, delta, 12) && warrior_group(0, GROUP_COMBAT))
            return crossed(now, delta, 12) ? 0 : 1;
        return crossed(now, delta, 8) ? 0 : 1;
    case SITE_AI_DECAY: return crossed(now, delta, 8) ? 0 : 1;
    case SITE_SLIDE_X: case SITE_SLIDE_Z: {
        /* A slide can leave the stopped axis a few Q12 units inside
         * a wall. At the end of the wall the next plane then blocks
         * both axes. Back out to the free side of the integer plane
         * only on a clipped component while moving along the other.
         * Leave the forward component and room selection to the game. */
        uint32_t player = mem_r32(0xa49e8) & 0x1fffffffu;
        uint32_t sp = c->r[29] & 0x1fffffffu;
        if ((c->r[19] & 0x1fffffffu) != player || sp < 0x10000 || sp > 0x1fffc0)
            return original;
        unsigned axis = site == SITE_SLIDE_X ? 0 : 8;
        if (original != mem_r32(player + 48 + axis)) return original;
        int offset = (int)((original + 2048) & 4095) - 2048;
        if (!offset || offset < -64 || offset > 64) return original;
        int32_t push = (int32_t)mem_r32(sp + 32 + axis);
        int32_t along = (int32_t)(mem_r32(sp + 56 - axis) - mem_r32(player + 56 - axis));
        if ((int64_t)offset * push <= 0 || (along >= -1024 && along <= 1024))
            return original;
        return original - (uint32_t)(offset + (offset > 0 ? 1 : -1));
    }
    case SITE_EGG_READY: {
        /* The egg advances its opening animation in elapsed ticks, but
         * polls its callback only once every eight updates. During the
         * scripted ejection a missed poll can allow a second attacker
         * to leap at the player. Keep earlier polls and also check as
         * the open pose enters its second quarter. The guest still
         * checks availability and consumes the callback only on success. */
        uint32_t egg = c->r[18], state = c->r[16], player = mem_r32(0xa49e8);
        if (original && mem_r16(egg + 322) == 18 && mem_r8(egg + 369) == 3 &&
            mem_r32(state) == 0x8011c && mem_r16(state + 22) == 1024 &&
            mem_r8(player + 371) == 15 && !mem_r8(player + 369) &&
            mem_r16(state + 20) / 1024 == 1) return 0;
        return original;
    }
    case SITE_FACE_SCAN: {
        /* During pre-attachment pursuit the target countdown advances
         * once per update. Keep its two-tick reference. Otherwise a
         * scan can fall inside player immunity and the runner waits
         * an entire idle animation before moving. */
        uint32_t player = mem_r32(0xa49e8);
        if (delta == 1 && (now & 1) && mem_r16(c->r[16] + 10) == 3 &&
            mem_r8(player + 371) == 15 && !mem_r8(player + 369))
            return original + 1;
        return original;
    }
    /* The facehugger's steering helper already iterates once per
     * elapsed tick. The caller also multiplies its angular limit by
     * the step. Use the two-tick reference only for the limit. */
    case SITE_FACE_TURN:
        if (legacy_hatched(c->r[17])) return original;
        return delta == 1 ? 2 : original;
    case SITE_FACE_SOUND:
        /* Countdown for the running sound. Each emission also makes
         * two random draws shared with the attack animation selector. */
        if (delta == 1 && (c->r[31] & 0x1fffffff) == 0x6e318 &&
            original < 0xff && !legacy_hatched(c->r[16])) {
            /* Placed runners share the slower update cadence while
             * two warriors are engaged and at least one is chasing.
             * During simultaneous strikes the two-tick cadence resumes. */
            unsigned period = warrior_group(0, GROUP_CHASE) ? 3 : 2;
            if (!crossed(now, delta, period)) return original + 1;
        }
        return original;
    case SITE_FACE_CONTACT: {
        uint32_t obj = c->r[21];
        if (!legacy_hatched(obj)) return crossed(now, delta, 16) ? 0 : 1;
        /* The guest has already tested collision with the head. For a
         * vertical leap use horizontal reach, not the changing 3D range
         * at +24. Glancing contacts start half a poll later than direct
         * grabs in the original. Keep one phase throughout the jump. */
        uint32_t range = mem_r32(c->r[19] + 24);
        if (!mem_r32(obj + 68) && !mem_r32(obj + 76)) {
            range = face_range(obj, mem_r32(0xa49e8));
            if (range > (32u << 12)) now += 4;
        }
        if ((int32_t)mem_r32(obj + 72) > 0 && range >= (64u << 12))
            return 1;
        return crossed(now, delta, 8) ? 0 : 1;
    }
    case SITE_DAMAGE_FIRE:
        /* Overheat damage is 10 * elapsed, before difficulty scaling.
         * Group the player's one-tick samples at the observed three-tick
         * damage cadence. Keep the guest's own heat and immunity tests. */
        if (delta == 1 && c->r[18] == mem_r32(0xa49e8))
            return now % 3 == 1 ? 3 : 0;
        return original;
    case SITE_WARRIOR_DODGE:
        /* The approach range check leads to a 1/15 roll on the
         * shared table. Poll at the same cadence as the close run below.
         * Out of range, no roll should ever be introduced. */
        if (!original && delta == 1 && !crossed(now, delta, 3))
            return 1;
        return original;
    case SITE_NAV_DIST: {
        /* The stuck test rounds Q12 displacement before comparing with
         * two units. In a one-tick soldier walk, count slow progress down
         * to 3/16 of a unit. Scale only the small values being rounded.
         * Zero and real collisions still advance the stuck timer. */
        int32_t d = (int32_t)(original - 2048u);
        if (delta == 1 && d > -8192 && d < 8192 &&
            mem_r16(c->r[8] + 322) == 15 && mem_r16(mem_r32(c->r[8] + 100) + 6) == 6)
            return (uint32_t)(d * 8 + 2048);
        return original;
    }
    case SITE_STEP_CURSOR:
    case SITE_STEP_OFFSET: {
        /* Failed line of sight can ask for a new sidestep on every
         * update. At 60 Hz preview the next choice on the extra tick.
         * The normal 30 Hz update consumes it. Other calls to the
         * shared table, including the shot and attack, run unmodified. */
        if (delta != 1 || !(now & 1) || (c->r[31] & 0x1fffffffu) != 0x6a780 ||
            mem_r16(c->r[18] + 322) != 15 || mem_r32(c->r[18] + 100) != c->r[16])
            return original;
        if (site == SITE_STEP_CURSOR) return (original - 1) & 511;
        return (original + 2) & 1023;
    }
    case SITE_WARRIOR_TARGET:
    case SITE_WARRIOR_RANGE: {
        /* The two byte countdowns in the pursuit update run once per
         * actor update. A 60 Hz walk otherwise retargets three times
         * during the first swipe, then tests range on every short loop.
         * Preserve the initial unsigned wrap and the zero reload path. */
        uint32_t obj = c->r[17];
        if (mem_r16(obj + 322) == 21 && mem_r32(obj + 100) == c->r[16] &&
            original < 255 && !crossed(now, delta, 3))
            return original + 1;
        return original;
    }
    case SITE_AI_ACTION: return crossed(now, delta, 10) ? 0 : 1;
    case SITE_BOB_EVENT: return crossed(now, delta, 12) ? 0 : 1;
    case SITE_BARRIER: return now >> 1;
    case SITE_PULSE: {
        /* Adjust the remainder only. r2 contains the variable divisor. */
        uint32_t n = c->r[2];
        if (!n || n > 0x7fff) return original;
        return crossed(now, delta, n*2) ? 0 : 1;
    }
    case SITE_BOB_PHASE: return original - 16u + 8u*delta;
    case SITE_PATH_3D: case SITE_PATH_XZ: case SITE_PURSUIT: {
        /* All three loops divide displacement by step, then take step+1
         * strides. In the original the scripted run takes three strides
         * in two refreshes. Active combat usually takes four in three.
         * Scale only the signed copy. Keep turns, collision, stopping
         * distance and the attack decision on the game's normal path. */
        int reference = site == SITE_PURSUIT ? 3 : 2;
        /* A second runner crosses the scripted path during combat.
         * With the solo stride it reaches the end one pose too soon
         * and skips the transition into pursuit. */
        if (site != SITE_PURSUIT && mem_r16(c->r[18] + 322) == 21 &&
            warrior_group(c->r[18], PATH_PARTNER)) reference = 4;
        if (site == SITE_PURSUIT) {
            uint16_t kind = mem_r16(c->r[17] + 0x142);
            /* After implantation the survivor needs a full stride on
             * approach. Inside half the close attack radius it can
             * cross the target between steering checks. Blend the
             * single- and two-tick strides (1 and 3/4) here only.
             * Leave the leap and the actual contact test alone. */
            if (kind == 19 && delta == 1) {
                uint32_t obj = c->r[17], player = mem_r32(0xa49e8);
                if (mem_r32(player + 40) & 0x20000000u) {
                    /* Fade out the close stride over the next 16 units
                     * rather than snapping to full speed mid-turn. */
                    uint32_t d = face_range(obj, player) >> 4;
                    if (d < 48 * 256 && legacy_hatched(obj)) {
                        unsigned taper = d <= 32 * 256 ? 16 * 256 : 48 * 256 - d;
                        int32_t stride = (int32_t)original;
                        return (uint32_t)(stride - (int64_t)stride * taper / (8 * 16 * 256));
                    }
                    return original;
                }
            }
            if (kind == 21) {
                uint32_t ai = mem_r32(c->r[17] + 100) & 0x1fffffffu;
                bool close = ai >= 0x10000 && ai <= 0x1fff80 && (mem_r32(ai + 44) & 0x10000);
                /* Keep a single stride on approach. In a group, keep
                 * the final collision substep in the lunge range
                 * (0x72190) as well as during close pursuit. */
                if (!close) {
                    uint32_t range = ai >= 0x10000 && ai <= 0x1fff80 ? mem_r32(ai + 72) : 0;
                    if (range <= (464u << 12) || range >= (560u << 12) ||
                        !warrior_group(c->r[17], RUN_PARTNER))
                        return (uint32_t)((int64_t)(int32_t)original * delta / (delta + 1));
                }
            }
            if (kind == 15) {
                /* Soldiers use the shorter three-tick stride when
                 * closing (action 6). Entering attack range too late
                 * can select a different transition at the next poll. */
                uint32_t state = mem_r32(c->r[17] + 100) & 0x1fffffffu;
                if (state < 0x10000 || state > 0x1ffff8 || mem_r16(state + 6) != 6)
                    reference = 4;
            }
        }
        int64_t distance = (int64_t)(int32_t)original * (reference + 1) * delta;
        return (uint32_t)(distance / (reference * (delta + 1)));
    }
    case SITE_ANIMATION:
        /* In the soldier trace the blend into the run lasts 6 vs 9
         * ticks. Scale just that blend, never the run loop (40..50).
         * The final approach also finishes about one pose early over
         * 14 pose intervals. Keep attack clips at their own rates. */
        if (delta == 1 && (int32_t)original > 100 && mem_r16(c->r[21] + 322) == 15) {
            unsigned action = mem_r16(mem_r32(c->r[21] + 100) + 6);
            if (action == 6)
                original -= original / 14;
            else if (action == 7 && mem_r16(mem_r32(c->r[21] + 96) + 0x3fa) > 50)
                original -= original / 3;
        }
        /* Carry the discarded half for odd speed * step, including
         * speed 1. r3 still holds the unshifted product in its high half. */
        return original + (((c->r[3] >> 16) & 1u) && !(now & 1));
    case SITE_LASER_HITS:
        /* Only the continuous laser call. Keep the obstruction scan
         * and the beam draw on every refresh. The second loop sends
         * damage to the targets. Run it on the same ticks as ammo. */
        if (delta == 1 && (now & 1) && (c->r[31] & 0x1fffffffu) == 0x63808 &&
            c->r[21] == mem_r32(0xa49e8)) return 0;
        return original;
    case SITE_CONTINUOUS_COST:
        /* The callback above already restored s5 to the weapon slot.
         * The electric gun has a separate elapsed-time accumulator. */
        if (c->r[21] == 6 && c->r[19] == mem_r32(0xa49e8))
            return delta == 1 && (now & 1) ? 0 : original;
        /* On release the guest must still stop the effect immediately.
         * Do not charge a second unit one tick after the previous one. */
        return c->r[21] == 3 && delta == 1 && (now & 1) &&
               !(mem_r32(0x800BDC18u) & 1) ? 0 : original;
    case SITE_FLAME_ACTIVE: case SITE_FLAME_BUSY: {
        /* Continuous weapon 3 emits its flame and spends one fuel unit
         * per visit. Hold both on alternate refreshes, but still process
         * release, reload and hand animation. The later stack flag must
         * also report "busy" to keep the pilot sound from restarting. */
        if (c->r[21] != 3 || delta != 1 || !(now & 1) ||
            !(mem_r32(0x800BDC18u) & 1)) return original;
        uint32_t state = c->r[23] & 0x1fffffffu;
        if (state < 0x10000 || state > 0x1fffc0 || !mem_r8(state + 0x34)) return original;
        return site == SITE_FLAME_ACTIVE ? 0 : 1;
    }
    case SITE_NEAR_Q0: case SITE_NEAR_T0: case SITE_NEAR_Q1:
    case SITE_NEAR_T1: case SITE_NEAR_Q2: case SITE_NEAR_Q3:
        /* The world loops reject a polygon if max(SZ) / 2 is below
         * 256, before the hardware renderer can clip it. Keep the actual
         * depth key and leave the first 16 ordering slots for overlays. */
        if (g_pgxp && g_pgxp_cpu && c->r[14] >= 64 && c->r[14] < 256) {
            if (g_trace_pgxp) g_pgxp_stats.near_world++;
            return 64;
        }
        return original;
    case SITE_OBJECT_CD: case SITE_SPAWN_CD: {
        /* The guest already subtracted one. Count elapsed half-rate
         * ticks without skipping visibility, cleanup or moving geometry. */
        uint32_t ticks = (delta + 1u - (now & 1u)) / 2u;
        uint32_t prior = original + 1u;
        return prior <= ticks ? 0 : prior - ticks;
    }
    default: return original;
    }
}
