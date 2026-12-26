/* Operations which run once per game update in the USA release. No
 * changes to GAME_FRAME_COUNTER itself: object de-duplication, interrupts
 * and unrelated calls must see the real frame number. */
#include "psx.h"
#include "legacy.h"

bool g_legacy_active;
bool g_legacy_60, g_legacy_balance;

const uint8_t g_legacy_sites[0x80000 / 4] = {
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

uint32_t legacy_result(const CPU *c, LegacySite site, uint32_t original) {
    if (!g_legacy_active || !playing()) return original;
    if (site >= SITE_PISTOL)
        return g_legacy_balance ? balance_result(c, site, original) : original;
    if (!g_legacy_60) return original;
    uint32_t now = elapsed(), delta = step();
    if (!delta || delta > 8) return original;
    switch (site) {
    /* The consuming instructions test divisibility, not elapsed time. */
    case SITE_ACID: case SITE_AI_DECAY: return crossed(now, delta, 8) ? 0 : 1;
    case SITE_FIRE: return crossed(now, delta, 16) ? 0 : 1;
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
    case SITE_ANIMATION:
        /* Carry the discarded half for odd speed * step, including
         * speed 1. r3 still holds the unshifted product in its high half. */
        return original + (((c->r[3] >> 16) & 1u) && !(now & 1));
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
