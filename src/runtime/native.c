/*
 * Native replacements for recompiled functions (listed in
 * tools/overrides_*.txt, which the recompiler leaves out).
 */
#include <math.h>
#include <stdlib.h>

#include "camera.h"
#include "auriga.h"
#include "sound_path.h"
#include "enemy_damage.h"
#include "pgxp.h"
#include "legacy.h"
#include "psx.h"
#include "savestate.h"
#include "automap.h"
#include "widescreen.h"
#include "../render/hd_text.h"
#include "../render/stage6_gpu.h"
#include "../game/ar_section_scene.h"
#include "controls_stage4.h"

/* libetc VSync's wait helper: v_wait(target, n) spins until the vblank
 * counter reaches `target`, giving up after n<<15 loop iterations. That
 * iteration-based timeout fires early once the emulated CPU runs faster
 * than the original, so the native version instead advances emulated time
 * straight to the next scheduled event until the vblank interrupt has
 * bumped the counter. Besides being correct at any CPU speed, it avoids
 * burning host time in the busy-wait. */
static void vsync_wait(CPU *c, uint32_t vcount_addr) {
    int32_t target = (int32_t)c->r[4];
    int64_t limit = c->cycles + 30LL * PSX_NTSC_FRAME_CYCLES;
    while ((int32_t)mem_r32(vcount_addr) < target) {
        if (c->cycles >= limit) {
            LOGW("vsync", "wait for %d timed out (counter %d)", target,
                 (int32_t)mem_r32(vcount_addr));
            break;
        }
        if (c->next_event > c->cycles)
            c->cycles = c->next_event;
        cpu_service_events(c);
    }
}

void ALIEN_80082C4C(CPU *c) { vsync_wait(c, rg(0x8009D240u)); }
void SLUS_800163D4(CPU *c) { vsync_wait(c, rg(0x8001F6C8u)); }

/* Adaptive CPU budget. The emulated CPU gets a fixed number of instructions per
 * refresh (g_cycle_scale, the Frame rate boost setting), and a frame that uses
 * more misses the refresh and halves the frame rate. The frame routine ends by
 * waiting for the next refresh (0x80030E68, called at 0x8001FC64), so each frame's
 * work is known there: the budget follows its recent peak with some margin,
 * rising at once and falling slowly, never below the player's setting. A host
 * too slow for a boosted frame caps the boost, or it would run in slow motion.
 * Attract demos use a different wait and their recorded step. */
#define FRAME_WAIT_RA      rg(0x0001FC6Cu)
#define MIN_CYCLE_SCALE    4           /* 800%, the highest setting */
#define NO_BOOST_SCALE     32          /* 100%, the original hardware */
#define STEP_DOWN_FRAMES   60
#define HOST_LIMIT_NS      14000000ull /* of the 16.7 ms frame; the rest presents */
#define HOST_OVER_FRAMES   30          /* in a row, so a background hiccup does not count */
#define HOST_RETRY_FRAMES  1800

static uint32_t g_base_scale = NO_BOOST_SCALE;
static uint32_t g_fastest_scale = MIN_CYCLE_SCALE;
static int64_t g_frame_work_start = -1;
static uint32_t g_peak_work;
static int g_calm_frames, g_host_over, g_host_calm;

/* Compiled blocks approximate stalls. Keep the interpreter for the
 * stock budget (including the film and loads) and
 * dispatch into private recompiled functions for accelerated gameplay.
 * --interpret and non-USA discs always stay interpreted. */
static bool dynamic_dispatch;
void cpu_select_runtime(void) {
    dynamic_dispatch = !g_interp_only && !g_verify_count;
    if (dynamic_dispatch) g_interp_only = g_base_scale >= NO_BOOST_SCALE;
}

void cpu_budget_configure(uint32_t scale) {
    if (dynamic_dispatch) g_interp_only = scale >= NO_BOOST_SCALE;
    g_base_scale = g_cycle_scale = scale;
    g_fastest_scale = MIN_CYCLE_SCALE;
    g_peak_work = 0;
    g_calm_frames = g_host_over = g_host_calm = 0;
}

static void cpu_budget_set(uint32_t scale) {
    if (scale != g_cycle_scale)
        LOGD("cpu", "budget: %u instructions per refresh",
             (uint32_t)(PSX_NTSC_FRAME_CYCLES * 16 / scale));
    g_cycle_scale = scale;
}

static void cpu_budget_frame_done(int64_t cycles) {
    if (cycles < 0 || cycles > 8 * PSX_NTSC_FRAME_CYCLES) /* a save state was loaded */
        return;
    uint32_t work = (uint32_t)(cycles * 16 / g_cycle_scale);
    g_peak_work -= g_peak_work / 64;
    if (work > g_peak_work)
        g_peak_work = work;
    uint32_t wanted = g_base_scale;
    uint32_t needed = g_peak_work + g_peak_work / 4;
    if (needed > PSX_NTSC_FRAME_CYCLES * 16 / g_base_scale)
        wanted = PSX_NTSC_FRAME_CYCLES * 16 / needed;
    /* Interpreted gameplay can hit the refresh boundary on the first
     * expensive effect, before the peak estimator sees it. Reserve 8/7
     * of the usual 60 Hz budget. The host limit below still wins. */
    if (g_legacy_active && g_legacy_60 && g_interp_only && wanted > 7)
        wanted = 7;
    if (wanted < g_fastest_scale)
        wanted = g_fastest_scale;
    if (wanted < g_cycle_scale) {
        cpu_budget_set(wanted);
        g_calm_frames = 0;
    } else if (wanted > g_cycle_scale && ++g_calm_frames >= STEP_DOWN_FRAMES) {
        cpu_budget_set(g_cycle_scale + 1);
        g_calm_frames = 0;
    }
}

/* host time this frame took, without presenting it */
void cpu_budget_host_time(uint64_t ns) {
    if (ns > HOST_LIMIT_NS && g_cycle_scale < g_base_scale) {
        g_host_calm = 0;
        if (++g_host_over >= HOST_OVER_FRAMES) {
            g_host_over = 0;
            g_fastest_scale = g_cycle_scale + 1;
            cpu_budget_set(g_fastest_scale);
            LOGI("cpu", "host too slow for more budget: %u instructions per refresh at most",
                 (uint32_t)(PSX_NTSC_FRAME_CYCLES * 16 / g_fastest_scale));
        }
    } else {
        g_host_over = 0;
        if (g_fastest_scale > MIN_CYCLE_SCALE && ++g_host_calm >= HOST_RETRY_FRAMES) {
            g_host_calm = 0;
            g_fastest_scale--;
        }
    }
}

/* Separate budgets for the title loop and live gameplay. */
static uint32_t configured_scale = NO_BOOST_SCALE;
static uint64_t demo_boundary;

void legacy_configure(bool fps60, bool balance, uint32_t scale) {
    g_legacy_60 = fps60;
    g_legacy_balance = balance;
    g_legacy_active = g_legacy_title = g_legacy_demo = false;
    g_demo_phase = 0;
    demo_boundary = 0;
    configured_scale = scale;
    cpu_budget_configure(scale);
    g_frame_work_start = -1;
}

/* VSync can be called midway through the frame. Restore both the peak
 * estimator and the work already spent on that frame. Keep the host's
 * own speed limit and the user's current frame rate preference.
 *
 * The old TIME record ends with two card bits in a 32-bit word and
 * four bytes of padding. Keep the layout, including the low two bits.
 * Store the scale in bits 4..7, cycles + 1 in 8..31 (zero means idle),
 * peak work in bits 0..24 of the last word and calm frames in 25..30.
 * Older saves have zero scale, regardless of their padding. */
#define MAX_FRAME_WORK (8u * PSX_NTSC_FRAME_CYCLES * 16u / MIN_CYCLE_SCALE)
_Static_assert(MAX_FRAME_WORK < (1u << 25) && STEP_DOWN_FRAMES <= 64,
               "CPU budget no longer fits in TIME");

void legacy_save_budget(uint32_t *mask, uint32_t *work) {
    *mask &= 3;
    *work = 0;
    if (!g_legacy_active || !g_legacy_60) return;
    if (g_frame_work_start >= 0 && g_frame_work_start <= now_cycles()) {
        int64_t elapsed = now_cycles() - g_frame_work_start;
        if (elapsed <= 8 * PSX_NTSC_FRAME_CYCLES)
            *mask |= (uint32_t)(elapsed + 1) << 8;
    }
    *mask |= g_cycle_scale << 4;
    *work = g_peak_work | ((uint32_t)g_calm_frames << 25);
}

static void legacy_frame(bool start);

void legacy_load_budget(uint32_t mask, uint32_t work) {
    if (!g_legacy_60) return;
    uint32_t scale = (mask >> 4) & 15, used = mask >> 8;
    /* A quick load from the menu can precede the first gameplay wait.
     * Re-evaluate the restored player before the next update. Older
     * saves have no recorded scale and still need the gameplay budget. */
    legacy_frame(true);
    if (!g_legacy_active) return;
    uint32_t peak = work & 0x1ffffffu, calm = work >> 25;
    g_frame_work_start = -1;
    g_peak_work = 0;
    g_calm_frames = 0;
    if (scale >= MIN_CYCLE_SCALE && scale <= g_base_scale &&
        peak <= MAX_FRAME_WORK && calm < STEP_DOWN_FRAMES) {
        if (used && used - 1 <= 8 * PSX_NTSC_FRAME_CYCLES && used - 1 <= now_cycles())
            g_frame_work_start = now_cycles() - (used - 1);
        g_peak_work = peak;
        g_calm_frames = (int)calm;
    } else {
        scale = g_base_scale;
    }
    cpu_budget_set(scale < g_fastest_scale ? g_fastest_scale : scale);
}

/* Selecting New Game changes the level bytes before the menu object
 * is released. Do not start a level on that outgoing object. */
static uint32_t menu_player;
static void legacy_frame(bool start) {
    if (!(g_legacy_60 || g_legacy_balance)) return;
    bool active = (start || g_legacy_active) && legacy_gameplay() &&
                  mem_r32(rg(0x800A49E8u)) != menu_player;
    if (active == g_legacy_active) return;
    g_legacy_active = active;
    uint32_t scale = active && g_legacy_60 ? 8 : configured_scale;
    cpu_budget_configure(scale);
    g_frame_work_start = -1;
    LOGI("legacy", "playing=%u target60=%u balance=%u scale=%u engine=%s",
         active, g_legacy_60, g_legacy_balance, scale, g_interp_only ? "interp" : "recompiled");
}

void legacy_vblank(void) {
    if (!(g_legacy_60 || g_legacy_balance) || g_region != REGION_USA) return;
    uint32_t player = mem_r32(rg(0x800A49E8u));
    unsigned level = mem_r8(rg(0x800A4612u));
    /* 8001EB68 cycles the attract menu through 30..33. */
    bool menu = level >= 30 && level < 34;
    if (!player || menu) menu_player = player;
    if (g_legacy_active) legacy_frame(false);

    const Module *m = module_current();
    uint32_t addr = player & 0x1fffffffu;
    bool valid = g_legacy_60 && !g_legacy_active && m && !strcmp(m->name, "ALIEN.BIN") &&
                 addr >= 0x10000 && addr <= 0x1ffe00;
    g_legacy_demo = valid && level >= 1 && level <= 12 && mem_r32(rg(0x800A48C4u));
    if (!g_legacy_demo) demo_boundary = 0;
    bool title = (valid && menu) || g_legacy_demo;
    if (title != g_legacy_title) {
        g_legacy_title = title;
        if (!g_legacy_active)
            cpu_budget_configure(title && configured_scale > 8 ? 8 : configured_scale);
        g_frame_work_start = -1;
    }
    /* A pending menu load must reach the interpreter's VSync stack. */
    if (title && dynamic_dispatch) g_interp_only = state_request_pending();
}

/* This call dispatches only continuous liquid/gas effects. Other callers
 * of the breath helper include one-shot pickups and damage messages. */
void ALIEN_8003DA88__orig(CPU *c);
void ALIEN_8003DA88(CPU *c) {
    if (!legacy_skip_contact()) ALIEN_8003DA88__orig(c);
}

void ALIEN_80030E68__orig(CPU *c);
void ALIEN_80030E68(CPU *c) {
    bool gameplay_wait = (c->r[31] & 0x1FFFFFFFu) == FRAME_WAIT_RA;
    if (gameplay_wait) legacy_frame(true);
    bool frame = gameplay_wait && g_base_scale < NO_BOOST_SCALE;
    if (frame && g_frame_work_start >= 0)
        cpu_budget_frame_done(c->cycles - g_frame_work_start);
    bool replay = g_legacy_demo && (c->r[31] & 0x1fffffffu) == 0x1fb9cu;
    if (replay) {
        /* One input and path packet per recorded step. Wait for the
         * remaining fields without polling input or advancing AI twice. */
        uint32_t step = mem_r32(0x800A86A4u);
        if (step < 1 || step > 8) step = 1;
        /* Drawing may already have crossed a VBlank before this wait
         * (e.g. record 248 of 8.5). Charge it to the current step. */
        uint64_t spent = g_gpu_frame_counter - demo_boundary;
        if (demo_boundary) step = spent < step ? step - (uint32_t)spent : 1;
        uint64_t start = g_gpu_frame_counter;
        int64_t limit = c->cycles + 10LL * PSX_NTSC_FRAME_CYCLES;
        while (g_legacy_demo && g_gpu_frame_counter - start + 1 < step &&
               c->cycles < limit) {
            g_demo_phase = (float)(g_gpu_frame_counter - start) / (float)step;
            if (c->next_event > c->cycles) c->cycles = c->next_event;
            cpu_service_events(c);
        }
        g_demo_phase = g_legacy_demo ? (float)(step - 1) / (float)step : 0;
    }
    ALIEN_80030E68__orig(c);
    if (replay && g_legacy_demo) demo_boundary = g_gpu_frame_counter;
    g_demo_phase = 0;
    g_frame_work_start = frame ? c->cycles : -1;
}

/* return address (physical: the interpreter runs the game from KUSEG) of
 * the frame routine's VSync(3), its 20 fps cap while a level section loads
 * (flag at 0x800A4A14, see FINDINGS.md) */
#define SECTION_LOAD_CAP_RA rg(0x0001FC40u)

/* libetc VSync(mode): the menus wait in it and gameplay polls it with -1
 * every frame, so its entry is where save states are taken and restored
 * (savestate.c). The section-load cap went unnoticed at the PS1's 20-30
 * fps but drops the port from 60 to 20 fps until the player walks into the
 * new section; the load does not need it, so the counter is read instead. */
void ALIEN_80082AD4__orig(CPU *c);
void ALIEN_80082AD4(CPU *c) {
    state_safe_point(c);
    if (g_base_scale < NO_BOOST_SCALE && (c->r[31] & 0x1FFFFFFFu) == SECTION_LOAD_CAP_RA &&
        !mem_r32(rg(0x800A48C4u)) && (int32_t)c->r[4] == 3)
        c->r[4] = (uint32_t)-1;
    /* The USA path search stops after ten scanlines. The per-node
     * cost otherwise changes with the CPU backend and adaptive scale,
     * changing the next waypoint after a load. Use one scanline for
     * each expansion. For alien paths also count continuing callbacks
     * but not the final reply. Leave VSync bookkeeping untouched. */
    bool search = (c->r[31] & 0x1fffffffu) == 0x4a140 && c->r[4] == 1 &&
                  g_legacy_60 && g_legacy_active && legacy_gameplay() &&
                  mem_r32(0xa86a4) == 1;
    ALIEN_80082AD4__orig(c);
    if (search) {
        uint32_t path = c->r[16], obj = mem_r32(path + 96);
        uint16_t kind = obj ? mem_r16(obj + 322) : 0;
        if (mem_r8(path + 238) == 6)
            c->r[2] = c->r[19] + 1;
        else if (kind == 19 || kind == 21)
            c->r[2] = c->r[19] + (c->r[17] != 0);
    }
}

/* The game subdivides a GT4 in screen space, interpolating colour and
 * UV on its own grid. Keep that work (and its guest time) in CPU mode.
 * Snapshot the input before the routine overwrites it with the first
 * of up to 16 consecutive 13-word packets. Behind the eye there is no
 * valid screen midpoint, so continue to clip the original quad there. */
void ALIEN_800A81BC__orig(CPU *c);
void ALIEN_800A81BC(CPU *c) {
    uint32_t pkt = c->r[4], levels = c->r[6];
    PgxpVtx corners[4];
    unsigned cells = 0;
    if (g_pgxp && (int32_t)levels > 0) {
        bool tracked = true, projectable = true;
        float near_z = 0, far_z = 0;
        for (unsigned i = 0; i < 4; i++) {
            uint32_t addr = pkt + 8 + 12*i;
            if (!pgxp_lookup(addr, mem_r32(addr), &corners[i])) {
                tracked = false;
                break;
            }
            float x, y;
            /* Interpolating saturated SXY can pull a distant endpoint
             * into view. Keep the original in that case. */
            if (!pgxp_screen(&corners[i], &x, &y) ||
                x < -1024 || x >= 1024 || y < -1024 || y >= 1024)
                projectable = false;
            float z = corners[i].w;
            if (!i || z < near_z) near_z = z;
            if (!i || z > far_z) far_z = z;
        }
        if (tracked) {
            /* Nearly front-facing surfaces have little variation in
             * perspective. Avoid integer midpoint rounding when depth
             * varies by at most 1/16 of the nearest corner's depth. */
            if (g_pgxp_cpu && projectable && levels <= 2 &&
                far_z - near_z > near_z / 16.0f)
                cells = 1u << levels;
            else
                c->r[6] = 0;
        }
    }
    ALIEN_800A81BC__orig(c);
    if (cells && c->r[2] == cells*cells*13)
        pgxp_gt4_grid(pkt, cells, corners);
}

/* Player movement speed (0x8005E8E8, called from the player update
 * 0x8005ECBC): move_delta(obj, dir, target, accel, out). `target` is the
 * stick deflection times the stance's top speed (7.2 units/frame standing,
 * 2.8 crouched, 3.5 swimming; 20.12 fixed point) and `accel` the ramp rate:
 * obj+0x88 approaches `target` by accel/8 per vblank, and the per-frame
 * displacement written to `out` follows from it. Sprint scales both, so
 * the ramp takes as long as a normal start and releasing Shift eases back
 * down to walking speed. Only the player, only standing (stance byte
 * obj+0x171 = 0), never during attract-mode demo playback. */
#define PLAYER_OBJ_PTR rg(0x800A49E8u) /* gp+0x474 */
#define DEMO_PLAYBACK  rg(0x800A48C4u)

bool g_sprint, g_sprint_enabled;
bool g_mouse_look, g_scripted_mouse;
int g_sprint_pct = 100;

void ALIEN_8005E8E8__orig(CPU *c);
void ALIEN_8005E8E8(CPU *c) {
    uint32_t obj = c->r[4];
    if (obj && obj == mem_r32(PLAYER_OBJ_PTR) && mem_r32(DEMO_PLAYBACK) == 0) {
        int fs = (int)(int32_t)mem_r32(rg(0x800A86A4u)); /* FRAME_STEP */
        if (fs < 1) fs = 1;
        bool moving = ((int32_t)c->r[6] != 0);
        bool can_sprint = g_modern_controls
            ? stage4_sprint_allow(obj, g_sprint, moving, fs)
            : (g_sprint_enabled && g_sprint && mem_r8(obj + 0x171) == 0);
        int pct = (g_sprint_pct > 100) ? g_sprint_pct : (g_modern_controls ? 185 : 100);
        if (can_sprint && pct != 100) {
            c->r[6] = (uint32_t)((int64_t)(int32_t)c->r[6] * pct / 100);
            c->r[7] = (uint32_t)((int64_t)(int32_t)c->r[7] * pct / 100);
        }
    }
    ALIEN_8005E8E8__orig(c);
}

/* Flashlight update (0x800625CC, every frame for the player; a1 = the
 * player's state block, also at gp+0x478). While the light is on (state
 * +0x40 holds the light object) the battery, kept as the flashlight item's
 * amount in the inventory (+0x44), drains one unit per vblank and the light
 * goes out when it reaches 0; while off it recharges two units per vblank
 * up to the capacity, and an empty flashlight cannot be switched on.
 * Infinite flashlight keeps the battery full around the update, so it never
 * runs down (the HUD shows 100%). Not during attract-mode demo playback. */
#define INVENTORY_PTR       rg(0x800A49F0u) /* gp+0x47C */
#define FLASHLIGHT_CAPACITY rg(0x800A7B10u) /* 1200 vblanks of light */

bool g_infinite_flashlight;
bool g_extra_ammo;
bool g_limit_flashes;
bool g_automap_enabled;

static void flashlight_fill(void) {
    uint32_t inv = mem_r32(INVENTORY_PTR);
    if (inv)
        mem_w16(inv + 0x44, (uint16_t)mem_r32(FLASHLIGHT_CAPACITY));
}

/* Ammo pickups, rebalanced (0x800524F0, the one place pickups are counted). The
 * game's amount table at 0x800A7A44 also sets starting ammo at level start, so
 * it stays as it is and the difference is added here. Item codes as in
 * FINDINGS.md; a negative count means infinite. */
#define PICKUP_AMOUNTS rg(0x800A7A44u)

static int ammo_pickup_amount(uint32_t code) {
    switch (code) {
    case 57: return 8;  /* shotgun shells */
    case 58: return 90; /* pulse rifle clip */
    case 61: return 9;  /* grenade shells */
    case 62: return 80; /* laser energy clip */
    case 63: return 8;  /* rocket shells */
    default: return 0;
    }
}

void ALIEN_800524F0__orig(CPU *c);
void ALIEN_800524F0(CPU *c) {
    uint32_t code = c->r[4];
    ALIEN_800524F0__orig(c);
    if (!g_extra_ammo)
        return;
    int amount = ammo_pickup_amount(code);
    int32_t count = (int16_t)c->r[2];
    if (!amount || count < 0 || mem_r32(DEMO_PLAYBACK))
        return;
    count += amount - (int32_t)mem_r32(PICKUP_AMOUNTS + (code + 22) * 4);
    if (g_legacy_active && legacy_gameplay() && count > INT16_MAX) count = INT16_MAX;
    mem_w16(mem_r32(INVENTORY_PTR) + 12 + (code - 48) * 2, (uint16_t)count);
    c->r[2] = (uint32_t)count;
}

void ALIEN_800625CC__orig(CPU *c);
void ALIEN_800625CC(CPU *c) {
    bool keep = g_infinite_flashlight && mem_r32(DEMO_PLAYBACK) == 0;
    if (keep)
        flashlight_fill();
    ALIEN_800625CC__orig(c);
    if (keep)
        flashlight_fill();
}

/* Enemy damage. Everything that hurts an object goes through
 * damage(obj, amount, kind) at 0x800519D0, which for the player scales the
 * amount by the difficulty (options +4: Easy 1.0, Normal 1.2, Hard 1.5,
 * Deadly 2.0, from the table at 0x800A7A44) and subtracts it from health
 * (obj+0x148, 4096 = full). Enemy attacks reach the player as messages,
 * delivered by 0x8004DEA8(target, msg): code 4 (hit, e.g. a melee strike:
 * 0x8006FB9C sends 4096 / hits-to-kill), 7, and 402 (explosion). Their
 * damage is msg+0x14 and the sender's object type msg+0x0A (the message
 * constructor 0x8004D9B0 fills both). Acid blood (kind 2: message 8 from an
 * alien that is hit, and acid particles, 0x800152C4) calls damage()
 * directly. Falls, drowning and other hazards are left alone, as are
 * explosions the player causes. */
#define MSG_TYPE   0x0A  /* sender's object type (obj+0x142) */
#define MSG_DAMAGE 0x14
#define MSG_CODE   0x24
#define MSG_SENDER 0x2C

int g_enemy_damage_pct = 100;
int g_enemy_damage_group_pct[DMG_GROUP_COUNT] = {100, 100, 100, 100, 100, 100, 100, 100};

/* Object types (obj+0x142; names in the table at 0x8009905C). Returns the
 * group, DMG_GROUP_COUNT for other creatures (eggs, clones, egg sac: only
 * the "all enemies" value applies), or -1 for anything that is not an
 * enemy (playable characters, level objects). */
static int enemy_group(uint32_t type) {
    switch (type) {
    case 19: return DMG_FACEHUGGERS;
    case 20: return DMG_CHESTBURSTERS;
    case 21: case 22: return DMG_ALIENS;
    case 23: return DMG_NEWBORN;
    case 24: case 25: return DMG_QUEEN;
    case 33: return DMG_SENTRY_TANK;
    case 18: case 34: return DMG_GROUP_COUNT;
    default:
        if ((type >= 9 && type <= 17) || (type >= 35 && type <= 39))
            return DMG_MARINES;
        if (type >= 26 && type <= 32)
            return DMG_GROUP_COUNT;
        return -1;
    }
}

static uint32_t enemy_damage(uint32_t amount, int group) {
    int64_t pct = (int64_t)g_enemy_damage_pct *
                  (group < DMG_GROUP_COUNT ? g_enemy_damage_group_pct[group] : 100);
    int32_t a = (int32_t)amount;
    if (pct == 10000 || a <= 0)
        return amount;
    int64_t v = ((int64_t)a * pct + 5000) / 10000;
    if (v < 1 && pct > 0)
        v = 1; /* a hit still registers */
    return (uint32_t)(v > 0x7FFF ? 0x7FFF : v);
}

static bool hurts_player(uint32_t obj) {
    return obj && obj == mem_r32(PLAYER_OBJ_PTR) && mem_r32(DEMO_PLAYBACK) == 0;
}

static bool damage_enabled(void) {
    if (g_enemy_damage_pct != 100)
        return true;
    for (int i = 0; i < DMG_GROUP_COUNT; i++)
        if (g_enemy_damage_group_pct[i] != 100)
            return true;
    return false;
}

void ALIEN_8004DEA8__orig(CPU *c);
void ALIEN_8004DEA8(CPU *c) {
    uint32_t msg = c->r[5];
    if(auriga_shot && auriga_trace && msg && (mem_r16(msg+MSG_CODE)==4 || mem_r16(msg+MSG_CODE)==7 || mem_r16(msg+MSG_CODE)==402))
        LOGI("impact","%u type %u to %u hp %d dmg %d",auriga_ticks,mem_r16(msg+MSG_TYPE),
              mem_r16(c->r[4]+322),(int16_t)mem_r16(c->r[4]+328),(int)mem_r32(msg+MSG_DAMAGE));
    if (damage_enabled() && msg && hurts_player(c->r[4])) {
        uint32_t code = mem_r16(msg + MSG_CODE);
        if ((code == 4 || code == 7 || code == 402) && mem_r32(msg + MSG_SENDER) != c->r[4]) {
            uint32_t type = mem_r16(msg + MSG_TYPE);
            int group = enemy_group(type);
            if (group >= 0) {
                uint32_t a = mem_r32(msg + MSG_DAMAGE), b = enemy_damage(a, group);
                if (b != a) {
                    mem_w32(msg + MSG_DAMAGE, b);
                    LOGD("damage", "message %u from type %u: %d -> %d", code, type, (int)a,
                         (int)b);
                }
            }
        }
    }
    ALIEN_8004DEA8__orig(c);
}

void ALIEN_800519D0__orig(CPU *c);
void ALIEN_800519D0(CPU *c) {
    if (auriga_shot && hurts_player(c->r[4]) && !(auriga_chapter==AURIGA_DIVE && auriga_room()==6)) { c->r[2]=0; return; }
    if (damage_enabled() && c->r[6] == 2 && hurts_player(c->r[4])) {
        uint32_t a = c->r[5];
        c->r[5] = enemy_damage(a, DMG_ACID);
        if (c->r[5] != a)
            LOGD("damage", "acid: %d -> %d", (int)a, (int)c->r[5]);
    }
    ALIEN_800519D0__orig(c);
}

/* Camera. Each frame the main loop processes the pads (0x80031594) and
 * builds the gameplay command block at 0x800BDBE0 (0x80032530): +0x00 turn
 * and +0x04 look, -4096..4096 (full right / full up = -4096). The player
 * update (0x8005ECBC) then turns by turn * rate >> 12, rate = TURN SPEED
 * (options +0x11) * 27 / 8 + 13, or * 5 / 2 + 10 while swimming (stance
 * 3), times the frame step; and looks up/down (camera pitch, clamped to
 * +-600) by look * rate >> 12, rate = LOOK SPEED (+0x12) * 11 / 4 + 16 --
 * when +0x18 is set (dual-stick layouts); otherwise the stick sets a target
 * pitch. Controller input reaches the command block two frames late (libpad
 * buffering, then the next frame's processing), averaged over samples, and
 * only past a dead zone of 38% of the stick's travel at the default STICK
 * DEAD ZONE (+0x10). The wrapper puts in the right stick as read at the last
 * vblank, with its own dead zone, curve and speed, and adds mouse look
 * converted with the inverse of the rate, so the camera turns by exactly
 * the mouse movement. */
#define CMD_TURN       rg(0x800BDBE0u)
#define CMD_LOOK       rg(0x800BDBE4u)
#define CMD_LOOK_RATE  rg(0x800BDBF8u)
#define CMD_VARIANT_A  rg(0x800BDC20u) /* select the control type's alternate */
#define CMD_VARIANT_B  rg(0x800BDC28u) /* axis mappings */
#define PAD0_AXES      rg(0x800BDAF0u) /* processed: left X, left Y, right X, right Y */
#define CONTROL_CONFIG rg(0x800A4704u) /* gp+0x190; +0xC8: command slot of each axis */
#define OPTIONS        rg(0x80096BBCu) /* +0x0E invert Y, +0x11/+0x12 turn/look speed */
#define FRAME_STEP     rg(0x800A86A4u) /* gp+0x4130: vblanks since the last frame */

float g_cam_mouse_x, g_cam_mouse_y;
int g_cam_mouse_age;
bool g_stick_direct, g_modern_pad_look, g_invert_stick_y;
int g_stick_dead_zone = 10;
float g_cam_stick_curve = 1.5f;
int g_cam_stick_speed = 150;

/* Raw stick bytes (0x80 = centre) to -1..1 with a radial dead zone and a
 * response curve. At or past the edge the values are kept as they are, so
 * full diagonals (keyboard) are full on both axes, as in the game. */
static void stick_shape(uint8_t rawx, uint8_t rawy, float curve, float *x, float *y) {
    float fx = (float)(rawx - 128) / 127.0f, fy = (float)(rawy - 128) / 127.0f;
    fx = fx < -1 ? -1 : fx > 1 ? 1 : fx;
    fy = fy < -1 ? -1 : fy > 1 ? 1 : fy;
    float m = sqrtf(fx * fx + fy * fy), dz = (float)g_stick_dead_zone / 100.0f, s = 0;
    if (m >= 1)
        s = 1;
    else if (m > dz)
        s = powf((m - dz) / (1 - dz), curve) / m;
    *x = fx * s, *y = fy * s;
}

/* command slot of analog axis `axis` in the current control type */
static int axis_slot(int axis) {
    uint32_t cfg = mem_r32(CONTROL_CONFIG);
    if (!cfg)
        return -1;
    int v = mem_r32(CMD_VARIANT_A) ? 1 : mem_r32(CMD_VARIANT_B) ? 2 : 0;
    return (int32_t)mem_r32(cfg + 0xC8 + (uint32_t)(v * 16 + axis * 4));
}

/* The fresh stick value replaces what the game made of the same axis (it
 * equals the processed, older value); anything else mapped to the slot,
 * such as the d-pad, wins when larger, as in the game's own builder. */
static void stick_to_slot(uint32_t slot, int axis, int32_t v) {
    int32_t game = (int32_t)mem_r32(slot);
    int32_t old = (int32_t)mem_r32(PAD0_AXES + (uint32_t)axis * 4);
    if (game != old && abs(game) > abs(v))
        return;
    mem_w32(slot, (uint32_t)v);
}

static void camera_stick(void) {
    uint8_t rx, ry, lx, ly;
    float x, y;
    pad_get_sticks(0, &rx, &ry, &lx, &ly);
    stick_shape(rx, ry, g_cam_stick_curve, &x, &y);
    float k = 4096.0f * (float)g_cam_stick_speed / 100.0f;
    int32_t turn = (int32_t)lroundf(-x * k), look = (int32_t)lroundf(y * k);
    if (g_modern_pad_look ? g_invert_stick_y : mem_r8(OPTIONS + 0x0E))
        look = -look;
    if (axis_slot(2) == 0) {
        if (g_modern_pad_look) mem_w32(CMD_TURN, (uint32_t)turn);
        else stick_to_slot(CMD_TURN, 2, turn);
    }
    if (axis_slot(3) == 1) {
        /* The guest can have a delayed, already inverted sample in this
         * slot. Never let it kick the camera back on release. */
        if (g_modern_pad_look) mem_w32(CMD_LOOK, (uint32_t)look);
        else stick_to_slot(CMD_LOOK, 3, look);
    }
}

/* Movement stick: the left stick's processed values (pad state +0x00
 * left X, +0x04 left Y; right/up = -4096/+4096) are replaced with the stick
 * as it is now, linear past the dead zone, right before the command block
 * is built from them (0x80032530), which maps them through the control
 * type and derives the move direction (+0x10, ratan2) and magnitude
 * (+0x14). */
static void movement_stick(void) {
    uint8_t rx, ry, lx, ly;
    float x, y;
    pad_get_sticks(0, &rx, &ry, &lx, &ly);
    stick_shape(lx, ly, 1.0f, &x, &y);
    mem_w32(PAD0_AXES + 0, (uint32_t)(int32_t)lroundf(-x * 4096.0f));
    mem_w32(PAD0_AXES + 4, (uint32_t)(int32_t)lroundf(-y * 4096.0f));
}

static bool player_input_live(void) {
    return mem_r32(PLAYER_OBJ_PTR) && mem_r32(DEMO_PLAYBACK) == 0;
}

void ALIEN_80032530__orig(CPU *c);
void ALIEN_80032530(CPU *c) {
    if (g_stick_direct && player_input_live())
        movement_stick();
    ALIEN_80032530__orig(c);
    if (g_modern_controls)
        stage4_on_cmd_block();
}

/* command value that changes the game's (cmd * rate) >> 12 by exactly
 * `delta` (the smallest one that rounds down to the target) */
static int32_t cmd_for_delta(int32_t cmd, int rate, int32_t delta) {
    int64_t p = (int64_t)cmd * rate;
    int64_t t = (p >= 0 ? p / 4096 : -((-p + 4095) / 4096)) + delta; /* floor + delta */
    int64_t a = t * 4096;
    return (int32_t)(a >= 0 ? (a + rate - 1) / rate : a / rate); /* ceil(a / rate) */
}

static void camera_mouse(uint32_t player) {
    float mx = g_cam_mouse_x, my = g_cam_mouse_y;
    g_cam_mouse_age = 0;
    if (mx == 0 && my == 0)
        return;
    int fs = (int32_t)mem_r32(FRAME_STEP);
    fs = fs < 1 ? 1 : fs;
    int ts = (int)mem_r8(OPTIONS + 0x11), ls = (int)mem_r8(OPTIONS + 0x12);
    bool swim = (int8_t)mem_r8(player + 0x171) == 3;
    int turn_rate = (swim ? ((ts * 5) >> 1) + 10 : ((ts * 27) >> 3) + 13) * fs;
    int look_rate = (swim ? ((ts * 5) >> 1) + 10 : ((ls * 11) >> 2) + 16) * fs;

    /* whole units now, the rest next frame; turning right lowers the yaw */
    int32_t d = (int32_t)lroundf(mx);
    mem_w32(CMD_TURN, (uint32_t)cmd_for_delta((int32_t)mem_r32(CMD_TURN), turn_rate, -d));
    g_cam_mouse_x = mx - (float)d;

    if (swim || mem_r32(CMD_LOOK_RATE)) {
        float inv = mem_r8(OPTIONS + 0x0E) ? -1.0f : 1.0f; /* the game's Invert Y */
        int32_t l = (int32_t)lroundf(my * inv);
        mem_w32(CMD_LOOK, (uint32_t)cmd_for_delta((int32_t)mem_r32(CMD_LOOK), look_rate, l));
        g_cam_mouse_y = my - (float)l * inv;
    } else {
        g_cam_mouse_y = 0; /* the stick sets a target pitch here: no mouse look */
    }
}

void ALIEN_8005ECBC__orig(CPU *c);
void ALIEN_8005ECBC(CPU *c) {
    uint32_t obj = c->r[4];
    bool is_live_player = (obj && obj == mem_r32(PLAYER_OBJ_PTR) && mem_r32(DEMO_PLAYBACK) == 0);
    if (is_live_player && (g_stick_direct || g_mouse_look || g_scripted_mouse)) {
        if (g_stick_direct)
            camera_stick();
        if (g_mouse_look || g_scripted_mouse)
            camera_mouse(obj);
    }
    if (is_live_player && g_modern_controls)
        stage4_on_player_update(c, obj);
    ALIEN_8005ECBC__orig(c);
}

// Sample the game's finite hitscan segment before the material and damage
// routines reuse their scratch vectors. Each shotgun pellet has its own end.
// A discarded casing (actor 240) or a dry trigger is not a shot.
static void ballistic_contact(uint32_t shooter,uint32_t end) {
    if (!g_effects.water_effects) return;
    if (g_region!=REGION_USA || !g_modern_lighting || !g_contrast_lighting) return;
    shooter &= 0x1fffffffu;
    end &= 0x1fffffffu;
    if (shooter<0x10000 || shooter>0x1ffe00 || end<0x10000 || end>0x1ffff4) return;
    float a[3],b[3];
    for (int k=0;k<3;k++) {
        a[k]=(int32_t)mem_r32(shooter+216+4*k)/4096.f;
        b[k]=(int32_t)mem_r32(end+4*k)/4096.f;
    }
    bool wet=section_water_shot(a,b,mem_r16(0xa4612),g_gpu_flip_counter);
    if (g_trace_lighting) LOGI("water_ray","%u %d %.1f %.1f %.1f %.1f %.1f %.1f",
        (unsigned)g_gpu_flip_counter,wet,a[0],a[1],a[2],b[0],b[1],b[2]);
}
void ALIEN_80053554__orig(CPU *c);
void ALIEN_80053554(CPU *c) {
    ballistic_contact(c->r[4],c->r[5]);
    ALIEN_80053554__orig(c);
}
void ALIEN_8001B3F0__orig(CPU *c);
void ALIEN_8001B3F0(CPU *c) {
    // Other callers use this routine for non-ballistic particle effects.
    switch (c->r[31]) {
    case 0x80053F68: case 0x80054150: case 0x800544C4: case 0x800546B8:
        ballistic_contact(c->r[5]-232,c->r[5]);
        break;
    }
    ALIEN_8001B3F0__orig(c);
}

/* Stage 4: weapon_update (0x80062F04) — split ACT_INTERACT vs ACT_RELOAD */
void ALIEN_80062F04__orig(CPU *c);
void ALIEN_80062F04(CPU *c) {
    if (!g_modern_controls || mem_r32(DEMO_PLAYBACK) != 0) {
        ALIEN_80062F04__orig(c);
        return;
    }
    uint32_t saved_cur = 0, saved_prev = 0;
    uint16_t saved_int = 0;
    stage4_weapon_update_enter(&saved_cur, &saved_prev, &saved_int);
    ALIEN_80062F04__orig(c);
    stage4_weapon_update_exit(saved_cur, saved_prev, saved_int);
}

/* Field of view. In game the frame's camera setup (0x8001EEC0) sets the
 * GTE projection distance H to 384 + the s16 at 0x800A476E, an offset the
 * game itself always leaves at 0 (reset at level start by 0x8005BF1C). The
 * 3D screen is 384 x 240 pixels (OFX 192, OFY 120) and the camera matrix
 * scales the vertical axis by 0.8, so the horizontal field of view is
 * 2 atan(192 / (H k)) -- 53 degrees at 4:3, 67 with the 16:9 widescreen
 * scale k -- and the vertical one 2 atan(120 / (0.8 H)), 43 degrees. A wider
 * view is a smaller H: written into that offset before the setup runs, so
 * everything the game projects in the frame (and PGXP) uses it.
 *
 * The first-person weapon (0x80020848, drawn through 0x80020544) is kept at
 * the original H: the models are built for that framing, and a wider one
 * shows parts that were always off screen. */
#define CAMERA_H_OFFSET rg(0x800A476Eu)
#define CAMERA_H        384.0
#define SCREEN_HALF_W   192.0
#define FOV_PI          3.14159265358979323846


void camera_set_fov(int degrees) {
    if (g_camera.fov_deg > 0 && !degrees && module_current() &&
        module_current() == module_find_by_exe("ALIEN.BIN"))
        mem_w16(CAMERA_H_OFFSET, 0);
    g_camera.fov_deg = degrees;
}

double fov_original_deg(double ws_k) {
    return 2.0 * atan(SCREEN_HALF_W / (CAMERA_H * ws_k)) * 180.0 / FOV_PI;
}

static int fov_h_offset(void) {
    double k = g_ws_k > 0 ? g_ws_k : 1.0;
    int deg = g_camera.fov_deg > FOV_MAX_DEG ? FOV_MAX_DEG : g_camera.fov_deg;
    if (deg <= fov_original_deg(k))
        return 0;
    double h = SCREEN_HALF_W / (k * tan(deg * FOV_PI / 360.0));
    return (int)lround(h - CAMERA_H);
}

void ALIEN_8001EEC0__orig(CPU *c);
/* The standing camera follows the ground plane's normal. At a seam its
 * horizontal offset can change by 30 world units in a single tick even
 * with steady movement. Filter only the offset in the horizontal plane.
 * Vertical steps use a shorter absolute filter to catch one-tick pits.
 * Apply only to the PGXP render copy, never to the simulation or gun. */
void camera_settle_eye(bool reset) {
    static uint32_t previous, actor, room, last_move;
    static float base[3], first[3], second[3], last_y;
    uint32_t p = mem_r32(PLAYER_OBJ_PTR) & 0x1fffffu;
    uint32_t cam = mem_r32(0xa49fc) & 0x1fffffu;
    uint32_t tick = mem_r32(0xa86a8);
    uint32_t area = mem_r16(0xa4612);
    for (int j = 0; j < 3; j++) g_camera.step[j] = 0;
    if (auriga_shot || !g_modern_controls || !g_pgxp_cpu || g_region != REGION_USA ||
        p < 0x10000 || p > 0x1ffe00 || cam < 0x10000 || cam > 0x1fffc0 ||
        mem_r8(p + 0x171) != 0 || !stage4_is_gameplay_live()) {
        actor = 0;
        return;
    }
    unsigned dt = tick - previous;
    reset |= actor != p || area != room || dt > 4;
    float target[3], origin[3], delta[3];
    for (int j = 0; j < 3; ++j) {
        origin[j] = (int32_t)mem_r32(p + 48 + 4*j) / 4096.0f;
        float eye = (int32_t)mem_r32(cam + 48 + 4*j) / 4096.0f;
        target[j] = j == 1 ? eye : eye - origin[j];
        if (fabsf(origin[j] - base[j]) > 0.125f) last_move = tick;
        if (fabsf(origin[j] - base[j]) > 48 || fabsf(eye - origin[j]) > (j == 1 ? 155 : 52))
            reset = true;
    }
    /* Idle turns already have a correct eye pivot. Give the filter time
     * to settle after a stop, but don't delay the pivot while standing. */
    if (reset) last_move = tick - 40;
    reset |= tick - last_move >= 40;
    for (int j = 0; j < 3; ++j) {
        base[j] = origin[j];
        /* A short vertical impulse at a lip would otherwise move the
         * eye before we know whether the next tread continues upward. */
        float a = j == 1 ? (fabsf(target[1] - last_y) > 8 ? 0.24f : 0.43f) : 0.22f;
        if (reset) first[j] = second[j] = target[j];
        else for (unsigned n = 0; n < dt; ++n) {
            first[j] += a * (target[j] - first[j]);
            second[j] += a * (first[j] - second[j]);
        }
        delta[j] = target[j] - second[j];
    }
    last_y = target[1];
    previous = tick;
    actor = p;
    room = area;
    for (int i = 0; i < 3; ++i) {
        const float *v = g_camera.view[i];
        g_camera.step[i] = v[0]*delta[0] + v[1]*delta[1] + v[2]*delta[2];
        g_camera.view[i][3] += g_camera.step[i];
    }
    if (g_trace_hud_layout)
        LOGI("ground", "%u %u %.3f %.3f %.3f %.3f %.3f %.3f", tick, (unsigned)g_gpu_flip_counter,
             origin[0]+second[0], second[1], origin[2]+second[2],
             g_camera.step[0], g_camera.step[1], g_camera.step[2]);
}

void ALIEN_8001EEC0(CPU *c) {
    if (g_camera.fov_deg > 0)
        mem_w16(CAMERA_H_OFFSET, (uint16_t)(int16_t)fov_h_offset());
    ALIEN_8001EEC0__orig(c);
    if (g_pgxp) {
        /* Setup can still expose the previous view. Wait for a world
         * projection that agrees with the current Q12 eye before applying
         * the correction to the draw list and its lighting. */
        g_camera.reset_filter = !g_camera.view_valid || g_camera.await_world;
        g_camera.await_world = g_modern_controls && g_pgxp_cpu && g_region == REGION_USA;
        for (int j = 0; j < 3; j++) g_camera.step[j] = 0;
    }
    if (g_pgxp || spu_uses_listener())
        camera_observe(c->gte.ctrl, false);
}

void ALIEN_80020848__orig(CPU *c);
void ALIEN_80020848(CPU *c) {
    if (auriga_shot && !auriga_attached()) return;
    bool old = g_camera.drawing_weapon;
    g_camera.drawing_weapon = g_pgxp;
    if (g_camera.fov_deg <= 0) {
        ALIEN_80020848__orig(c);
        g_camera.drawing_weapon = old;
        return;
    }
    /* the offset this frame's H was set up with */
    int32_t off = (int16_t)mem_r16(CAMERA_H_OFFSET);
    uint32_t h = gte_read_ctrl(c, 26);
    if (off)
        gte_write_ctrl(c, 26, (uint32_t)((int32_t)h - off));
    ALIEN_80020848__orig(c);
    g_camera.drawing_weapon = old;
    if (off)
        gte_write_ctrl(c, 26, h);
}

/* Widescreen HUD. The renderer squashes overlays around the middle of the
 * 384-wide buffer, which leaves the HUD in the old 4:3 box. Moving its packets
 * right after they are built puts it at the screen edges. The game shows 368
 * columns of that buffer, so raw x 384 is mapped to the right edge and 0 to the
 * left one. Menus and text do not come through here and stay centred. */
#define PACKET_PTR     0x1F800044u /* next free byte of the packet buffer */
#define DISPLAY_W      368.0f
#define HUD_MIDDLE     192
#define POLY_FT4       0x2Cu       /* xy words 2, 4, 6, 8 */
#define LINE_F2        0x40u       /* xy words 2, 3 */
#define CROSSHAIR_X_GP 16856       /* smoothed x of the projected aim point */
#define TRACKER_DOWN   4           /* bottom level with the ammo panel's, y 224 */

static void shift_packets(uint32_t from, uint32_t to, int left_dx, int right_dx, int dy) {
    for (uint32_t p = from; p < to; p += ((mem_r32(p) >> 24) + 1) * 4) {
        uint32_t cmd = (mem_r32(p + 4) >> 24) & 0xFC;
        if (cmd != POLY_FT4 && cmd != LINE_F2)
            continue;
        bool quad = cmd == POLY_FT4;
        int dx = (int16_t)mem_r32(p + 8) < HUD_MIDDLE ? left_dx : right_dx;
        for (int i = 0; i < (quad ? 4 : 2); i++) {
            uint32_t a = p + 8 + (uint32_t)i * (quad ? 8 : 4), xy = mem_r32(a);
            mem_w32(a, ((xy + ((uint32_t)dy << 16)) & 0xFFFF0000u) |
                           ((xy + (uint32_t)dx) & 0xFFFFu));
        }
    }
}

/* run a HUD routine and send what it drew to the nearest screen edge */
static void draw_at_edges(CPU *c, void (*draw)(CPU *), int dy) {
    if (!g_ws_enabled) {
        draw(c);
        return;
    }
    uint32_t from = mem_r32(PACKET_PTR);
    draw(c);
    if (!g_ws_wide_display)
        return;
    float k = g_ws_k;
    int left = (int)lroundf(-HUD_MIDDLE * (1.0f - k) / k);
    int right = (int)lroundf((DISPLAY_W - HUD_MIDDLE) / k - HUD_MIDDLE);
    shift_packets(from, mem_r32(PACKET_PTR), left, right, dy);
}

/* Stock panel digits must move with the packet span in draw_at_edges.
 * Queued HD text is projected separately and would stay at its 4:3 X. */
static bool drawing_stock_panel;

void ALIEN_80033A9C__orig(CPU *c);
void ALIEN_80033A9C(CPU *c) {
    if (g_automap_enabled)
        automap_game_frame();
    if (mem_r32(DEMO_PLAYBACK) == 0 && mem_r32(rg(0x800A48CCu)) == 0) {
        stage4_mark_hud_frame(c->r[4], c->r[5]);
        if (stage4_hide_native_hud())
            return;
    }
    uint32_t before = g_trace_hud_layout ? mem_r32(PACKET_PTR) : 0;
    drawing_stock_panel = true;
    draw_at_edges(c, ALIEN_80033A9C__orig, 0);
    drawing_stock_panel = false;
    if (g_trace_hud_layout && mem_r32(PACKET_PTR) != before)
        LOGI("stock", "panel %u %u", mem_r32(DEMO_PLAYBACK), mem_r32(rg(0x800A48CCu)));
}

void ALIEN_800343FC__orig(CPU *c);
void ALIEN_800343FC(CPU *c) {
    if (mem_r32(DEMO_PLAYBACK) != 0 || !stage4_hide_native_hud()) {
        uint32_t before = g_trace_hud_layout ? mem_r32(PACKET_PTR) : 0;
        draw_at_edges(c, ALIEN_800343FC__orig, TRACKER_DOWN);
        if (g_trace_hud_layout && mem_r32(PACKET_PTR) != before)
            LOGI("stock", "tracker %u %u", mem_r32(DEMO_PLAYBACK), mem_r32(rg(0x800A48CCu)));
        return;
    }
    /* Run original radar + ping SFX logic, capture exact live enemy blips, and suppress pixelated PS1 tracker quads */
    uint32_t from = mem_r32(PACKET_PTR);
    ALIEN_800343FC__orig(c);
    uint32_t to = mem_r32(PACKET_PTR);

    int cx = 0, cy = 0;
    bool have_center = false;
    int bx[16], by[16], nb = 0;
    for (uint32_t p = from; p < to; p += ((mem_r32(p) >> 24) + 1) * 4) {
        uint32_t cmd = (mem_r32(p + 4) >> 24) & 0xFC;
        if (cmd != POLY_FT4 && cmd != LINE_F2)
            continue;
        if (cmd == POLY_FT4) {
            int x0 = (int16_t)(mem_r32(p + 8) & 0xFFFFu);
            int y0 = (int16_t)(mem_r32(p + 8) >> 16);
            int x1 = (int16_t)(mem_r32(p + 16) & 0xFFFFu);
            int y2 = (int16_t)(mem_r32(p + 24) >> 16);
            int w = x1 - x0;
            int h = y2 - y0;
            /* During deployment 3373C clamps the left edge to zero.
             * The right edge is still signed and carries the original X.
             * Only the player and contacts have heights of 2 and 7. */
            if (h == 2 && (w == 2 || (x0 == 0 && w < 2))) {
                have_center = true;
                cx = x1 - 2;
                cy = y0;
            } else if (h == 7 && (w == 7 || (x0 == 0 && w < 7)) && nb < 16) {
                bx[nb] = x1 - 4;
                by[nb] = y0 + 3;
                nb++;
            }
            /* Collapse PS1 tracker packet vertices so our 2K Motion Tracker replaces it cleanly */
            for (int i = 0; i < 4; i++)
                mem_w32(p + 8 + (uint32_t)i * 8, 0u);
        } else {
            mem_w32(p + 8, 0u);
            mem_w32(p + 12, 0u);
        }
    }
    if (have_center) {
        Stage4TrackerBlip blips[16];
        for (int i = 0; i < nb; i++) {
            float nx = (float)(bx[i] - cx) / 26.0f;
            float ny = (float)(by[i] - cy) / 20.0f;
            if (nx < -1.0f) nx = -1.0f;
            if (nx > 1.0f)  nx = 1.0f;
            if (ny < -1.0f) ny = -1.0f;
            if (ny > 1.0f)  ny = 1.0f;
            blips[i].nx = nx;
            blips[i].ny = ny;
        }
        /* gp+444 selects the actual pair of PS1 scan textures. */
        unsigned phase = mem_r32(c->r[28] + 444u);
        stage4_mark_tracker_frame(phase, blips, nb);
    }
}

/* The crosshair is at a GTE projection, already wide, so only its shape may be
 * squashed: the shift cancels what the squash does to its position. */
void ALIEN_80034A50__orig(CPU *c);
void ALIEN_80034A50(CPU *c) {
    uint32_t from = mem_r32(PACKET_PTR);
    ALIEN_80034A50__orig(c);
    int x = (int16_t)mem_r16(c->r[28] + CROSSHAIR_X_GP);
    int y = (int16_t)mem_r16(c->r[28] + CROSSHAIR_X_GP + 2);
    uint32_t end = mem_r32(PACKET_PTR);
    /* Let the game project and smooth the target, including aim assist.
     * Suppress only its eight line packets, keeping every OT link intact.
     * Unknown packet layouts fall back to the original. */
    bool replace = g_modern_hud && g_crosshair && end - from == 128;
    for (uint32_t p = from; replace && p != end; p += 16)
        replace = mem_r32(p) >> 24 == 3 && (mem_r32(p+4) >> 24 & 0xfc) == LINE_F2;
    if (g_trace_hud_layout)
        LOGI("aim", "%u %d %d %u %d %08x", (unsigned)g_gpu_flip_counter, x, y, end-from,
             (int)replace, c->r[28] + CROSSHAIR_X_GP);
    if (replace) {
        for (uint32_t p = from; p != end; p += 16)
            mem_w32(p, mem_r32(p) & 0xffffffu);
        stage4_aim(x, y);
        return;
    }
    if (!g_ws_enabled || !g_ws_wide_display) return;
    int dx = (int)lroundf((float)(x - HUD_MIDDLE) * (1.0f - g_ws_k) / g_ws_k);
    shift_packets(from, mem_r32(PACKET_PTR), dx, dx, 0);
}

/* Enemy leaps. A leap starts with a push (obj+0x50, fading by 0.9 per vblank) on
 * top of the velocity (obj+0x44). The move routine adds both to the position,
 * which is right, but then stores the whole movement as the velocity, so each
 * call also adds the push to it. More calls add more, and sooner, so at 60 fps
 * enemies leap far higher and further than at the 20-30 fps the game was made
 * for. Manual boost keeps its historical one-third approximation.
 * Legacy gameplay integrates the leap below. Demos replay recorded steps. */
#define LEAP_MOVE_RA rg(0x000698A8u)
#define OBJ_VELOCITY 0x44
#define OBJ_PUSH     0x50

static int32_t less_push(int32_t velocity, int32_t push) {
    int32_t v = velocity - (int32_t)((int64_t)push * 2 / 3);
    return (v < 0) == (velocity < 0) ? v : 0; /* a blocked move stays blocked */
}

void ALIEN_80050730__orig(CPU *c);
/* The stock two-refresh leap first subtracts 2g, then moves by
 * 2*(v + p - 2g) and retains v + p - 2g. Each refresh the push p
 * decays by 9/10. For two single updates to retain the same velocity,
 * each must add c*p with c*(1+0.9)=1. Matching displacement then needs
 * d*(1+0.9)+c=2, so c=10/19 and d=280/361. Gravity needs an additional
 * half step for position only. The guest has already applied g to v.
 * Pass the adjusted target through the original collision routine. */
static void legacy_leap(CPU *c) {
    uint32_t obj = c->r[4], target = c->r[5];
    uint32_t intended[3], retained[3], input[3];
    for (unsigned i = 0; i < 3; i++) {
        uint32_t off = 4*i;
        int32_t push = (int32_t)mem_r32(obj + OBJ_PUSH + off);
        uint32_t pos = mem_r32(obj + 0x30 + off);
        input[i] = mem_r32(target + off);
        uint32_t velocity = input[i] - pos;
        int half_g = i == 1 && (int32_t)velocity > -0x40000 ? 2457/2 : 0;
        intended[i] = velocity + (uint32_t)((int64_t)push * 280 / 361) - half_g;
        retained[i] = velocity + (uint32_t)((int64_t)push * 10 / 19);
        mem_w32(target + off, pos + intended[i] - (uint32_t)push);
    }
    ALIEN_80050730__orig(c);
    /* Hitting a ceiling can turn part of the upward move into a
     * lateral slide. The original guest divides that displacement over
     * two ticks. Carry only the extra slide at that rate. Never restore
     * an axis that was blocked or reversed by the collision routine. */
    int32_t vy = (int32_t)mem_r32(obj + OBJ_VELOCITY + 4);
    bool ceiling = (int32_t)intended[1] > 0 && vy < (int32_t)intended[1];
    for (unsigned i = 0; i < 3; i++) {
        uint32_t addr = obj + OBJ_VELOCITY + 4*i;
        mem_w32(target + 4*i, input[i]);
        int32_t actual = (int32_t)mem_r32(addr);
        int32_t wanted = (int32_t)intended[i];
        if (actual == wanted) mem_w32(addr, retained[i]);
        else if (ceiling && i != 1 && ((wanted > 0 && actual > wanted) ||
                                      (wanted < 0 && actual < wanted)))
            mem_w32(addr, retained[i] + (actual - wanted) / 2);
    }
}

void ALIEN_80050730(CPU *c) {
    bool leap = g_base_scale < NO_BOOST_SCALE &&
                (c->r[31] & 0x1FFFFFFFu) == LEAP_MOVE_RA && mem_r32(FRAME_STEP) == 1 &&
                mem_r32(DEMO_PLAYBACK) == 0;
    if (!leap) {
        ALIEN_80050730__orig(c);
        return;
    }
    if (g_legacy_active && g_legacy_60 && legacy_gameplay()) {
        /* The scripted launch and the start of the survivor's combat
         * jump use the original single-refresh impulse. */
        uint32_t obj = c->r[4], player = mem_r32(0xa49e8);
        if (legacy_hatched(obj)) {
            /* The live reference steps twice as far apart during the
             * ascent after a point-blank hit. Approximate that window
             * with the player's damage feedback (set at 0x518e8, decays
             * at 0x519bc). Limit it to a rising actor in contact range.
             * Keep horizontal launches and falling contacts unchanged. */
            if (mem_r16(rg(0x800A48A0u)) && (int32_t)mem_r32(obj + OBJ_VELOCITY + 4) > 0 &&
                !mem_r32(obj + OBJ_PUSH) && !mem_r32(obj + OBJ_PUSH + 8)) {
                int64_t dx = (int32_t)(mem_r32(obj + 48) - mem_r32(player + 48));
                int64_t dz = (int32_t)(mem_r32(obj + 56) - mem_r32(player + 56));
                const int64_t reach = 64 << 12;
                if (dx > -reach && dx < reach && dx*dx + dz*dz < reach*reach) {
                    legacy_leap(c);
                    return;
                }
            }
            ALIEN_80050730__orig(c);
            return;
        }
        if (mem_r16(obj + 0x142) == 19 && mem_r8(player + 371) == 15 &&
            !mem_r8(player + 369) && mem_r32(obj + 180) == 0x6e22c) {
            uint32_t a = mem_r32(obj + 96) & 0x1fffffffu;
            if (a >= 0x10000 && a <= 0x1ffbd8) {
                unsigned pose = mem_r16(a + 0x3fa);
                /* On the launch tick the current pose is still zero. */
                if ((!pose && mem_r16(a + 0x3fc) == 60) || (pose >= 60 && pose <= 75)) {
                    ALIEN_80050730__orig(c);
                    return;
                }
            }
        }
        legacy_leap(c);
        return;
    }
    uint32_t obj = c->r[4];
    int32_t push[3];
    for (int i = 0; i < 3; i++)
        push[i] = (int32_t)mem_r32(obj + OBJ_PUSH + (uint32_t)i * 4);
    ALIEN_80050730__orig(c);
    for (int i = 0; i < 3; i++) {
        uint32_t a = obj + OBJ_VELOCITY + (uint32_t)i * 4;
        mem_w32(a, (uint32_t)less_push((int32_t)mem_r32(a), push[i]));
    }
}

/* Flickering lights. The routine for lights attached to level objects (0x80080FE4)
 * has modes that act once per call: random flashes (7), strobes (0, 1, 5) and
 * rotating beacons (6). At 60 fps they ran twice as often as at 30 and a flash
 * lasted half as long. At a step of 1 they run every other vblank with a step of 2,
 * as at 30 fps. Other modes use the step already.
 * For photosensitive players, flashes and strobes also brighten at most once per
 * 20 vblanks, 3 times a second, across all these lights at any frame rate.
 * Demos are left alone: a held-back flash changes the use of random numbers. */
#define LIGHT_MODES_PER_CALL 0xE3u /* bits 0, 1, 5, 6, 7 */
#define LIGHT_MODES_FLASHING 0xA3u /* bits 0, 1, 5, 7 */
#define VBLANK_COUNT         rg(0x800A86A8u) /* gp+0x4134: counter at this frame */
#define FLASH_MIN_GAP        20
#define LIGHT_INTENSITY      34
#define LIGHT_LAST_INTENSITY 36

static uint32_t g_last_flash;

static bool light_mode_in(uint32_t obj, uint32_t modes) {
    uint32_t mode = mem_r16(mem_r32(obj + 124) + 46);
    return mode < 8 && ((modes >> mode) & 1);
}

void ALIEN_80080FE4__orig(CPU *c);

static void light_update_limited(CPU *c) {
    uint32_t obj = c->r[4];
    if (!light_mode_in(obj, LIGHT_MODES_FLASHING)) {
        ALIEN_80080FE4__orig(c);
        return;
    }
    uint32_t light = mem_r32(mem_r32(obj + 100) + 20);
    uint16_t intensity = mem_r16(light + LIGHT_INTENSITY);
    uint16_t last = mem_r16(light + LIGHT_LAST_INTENSITY);
    ALIEN_80080FE4__orig(c);
    if ((int16_t)mem_r16(light + LIGHT_INTENSITY) <= (int16_t)intensity)
        return;
    uint32_t now = mem_r32(VBLANK_COUNT);
    if (now - g_last_flash >= FLASH_MIN_GAP) {
        g_last_flash = now;
        return;
    }
    mem_w16(light + LIGHT_INTENSITY, intensity);
    mem_w16(light + LIGHT_LAST_INTENSITY, last);
}

void ALIEN_80080FE4(CPU *c) {
    if ((!g_limit_flashes && g_base_scale >= NO_BOOST_SCALE) || mem_r32(DEMO_PLAYBACK)) {
        ALIEN_80080FE4__orig(c);
        return;
    }
    bool every_other = g_base_scale < NO_BOOST_SCALE && mem_r32(FRAME_STEP) == 1 &&
                       light_mode_in(c->r[4], LIGHT_MODES_PER_CALL);
    if (every_other && (mem_r32(VBLANK_COUNT) & 1))
        return;
    if (every_other)
        mem_w32(FRAME_STEP, 2);
    if (g_limit_flashes)
        light_update_limited(c);
    else
        ALIEN_80080FE4__orig(c);
    if (every_other)
        mem_w32(FRAME_STEP, 1);
}

/* ------------------------------------------------------------------ */
/* Stage 5: Localization (.TUK fixup, HD UTF-8 draw & width hooks)     */

static const char *guest_read_cstr(uint32_t addr, char *buf, size_t cap) {
    if (!buf || cap == 0) return "";
    size_t n = 0;
    while (n + 1 < cap) {
        uint8_t ch = mem_r8(addr + (uint32_t)n);
        if (ch == 0) break;
        buf[n++] = (char)ch;
    }
    buf[n] = '\0';
    return buf;
}

static void register_tuk_from_ram(uint32_t base) {
    if (!base || (base & 0x1FFFFFFFu) >= 0x1F0000u) return;
    uint16_t count = mem_r16(base);
    if (count == 0 || count > 512) return;
    uint32_t ptrs[512];
    for (uint16_t i = 0; i < count; i++) {
        uint32_t p = mem_r32(base + 4u + (uint32_t)i * 4u);
        if ((p & 0x1FFFFFFFu) < (base & 0x1FFFFFFFu) || (p & 0x1FFFFFFFu) >= 0x200000u)
            return; /* not yet fixed up */
        ptrs[i] = p;
    }
    hd_text_on_tuk_fixup(base, count, ptrs, guest_read_cstr);
}

void hd_text_scan_loaded_banks(void) {
    if (!g_hd_text_enabled) return;
    register_tuk_from_ram(rg(0x800BC1B0u)); /* TEXTUK.TUK */
    uint32_t lvl_tbl = mem_r32(rg(0x800A46D4u));
    if (lvl_tbl > 4u && (lvl_tbl - 4u) != rg(0x800BC1B0u))
        register_tuk_from_ram(lvl_tbl - 4u); /* active LEVnnUK.TUK */
}

void ALIEN_80030134__orig(CPU *c);
void ALIEN_80030134(CPU *c) {
    uint32_t base = mem_r32(rg(0x800A46D4u));
    ALIEN_80030134__orig(c);
    if (!g_hd_text_enabled) return;
    uint16_t count = mem_r16(rg(0x800A46D2u));
    if (count > 0 && count <= 512) {
        uint32_t ptrs[512];
        for (uint16_t i = 0; i < count; i++)
            ptrs[i] = mem_r32(base + 4u + (uint32_t)i * 4u);
        hd_text_on_tuk_fixup(base, count, ptrs, guest_read_cstr);
    }
}

void ALIEN_8002F364__orig(CPU *c);
void ALIEN_8002F364(CPU *c) {
    if (!g_hd_text_enabled || drawing_stock_panel) {
        ALIEN_8002F364__orig(c);
        return;
    }
    uint32_t str_ptr = c->r[4];
    int align        = (int)(int32_t)c->r[5];
    int x            = (int)(int32_t)c->r[6];
    int y            = (int)(int32_t)c->r[7];
    uint32_t sp      = c->r[29];
    int font_id      = (int)(int32_t)mem_r32(sp + 0x10u);
    int blend_mode   = (int)(int32_t)mem_r32(sp + 0x14u);
    uint32_t rgb     = mem_r32(sp + 0x18u);

    char raw_buf[256];
    const char *utf8 = hd_text_resolve_guest(str_ptr, raw_buf, sizeof raw_buf);
    if (g_hd_text_trace) {
        static int trace_n = 0;
        if (trace_n < 40) {
            LOGI("loc_trace", "#%d ptr=0x%08X align=%d pos=(%d,%d) font=%d blend=%d rgb=0x%06X -> \"%s\"",
                 trace_n++, str_ptr, align, x, y, font_id, blend_mode, rgb & 0xFFFFFFu, utf8);
        }
    }
    int final_x = x, final_y = y;
    hd_text_queue(utf8, align, x, y, font_id, blend_mode, rgb, &final_x, &final_y);
    mem_w32(rg(0x800A8710u), (uint32_t)final_y);
    c->r[2] = (uint32_t)final_x;
}

void ALIEN_8002F2E4__orig(CPU *c);
void ALIEN_8002F2E4(CPU *c) {
    if (!g_hd_text_enabled || drawing_stock_panel) {
        ALIEN_8002F2E4__orig(c);
        return;
    }
    uint32_t str_ptr = c->r[4];
    int font_id      = (int)(int32_t)c->r[5];
    char raw_buf[256];
    const char *utf8 = hd_text_resolve_guest(str_ptr, raw_buf, sizeof raw_buf);
    c->r[2] = (uint32_t)hd_text_measure_virtual(utf8, font_id);
}

/* ------------------------------------------------------------------ */
/* Stage 6: Active DynLight Extraction & CPU Vertex Light Suppression  */

void ALIEN_8001DB54__orig(CPU *c);
void ALIEN_8001DB54(CPU *c) {
    ALIEN_8001DB54__orig(c);
    if (!g_modern_lighting && !g_trace_lighting) return;
    stage6_extract_frame_lights();
}

/* Only the private scratch copy used by the colour calculation changes.
 * Leave the source's owner, update timer and save data intact. */
static void shade_light(CPU *c, void (*shade)(CPU *)) {
    uint32_t p = c->r[4];
    uint16_t value[4], saved[4];
    const unsigned offset[4] = {0x22,0x2c,0x2e,0x30};
    if (!stage6_vertex_light(p, value)) { shade(c); return; }
    for (int i = 0; i < 4; ++i) {
        saved[i] = mem_r16(p + offset[i]);
        mem_w16(p + offset[i], value[i]);
    }
    shade(c);
    for (int i = 0; i < 4; ++i) mem_w16(p + offset[i], saved[i]);
}

void ALIEN_8001D0CC__orig(CPU *c);
void ALIEN_8001D0CC(CPU *c) { shade_light(c, ALIEN_8001D0CC__orig); }
void ALIEN_8001CD10__orig(CPU *c);
void ALIEN_8001CD10(CPU *c) { shade_light(c, ALIEN_8001CD10__orig); }

/* Actor lighting chooses up to three nearby points directly from the
 * pool, bypassing the BSP hook. A detached flashlight would otherwise
 * keep lighting the gun for two seconds. Exclude only the player's lamp
 * for this read-only ranking pass, including any previous fading nodes. */
void ALIEN_8002115C__orig(CPU *c);
void ALIEN_8002115C(CPU *c) {
    if (!g_modern_lighting || g_region != REGION_USA) {
        ALIEN_8002115C__orig(c);
        return;
    }
    struct { uint32_t node; uint8_t active; } saved[32];
    unsigned count = 0;
    uint32_t p = mem_r32(0x800A45E8u);
    for (unsigned i = 0; p && i < 32; ++i, p = mem_r32(p)) {
        uint32_t offset = (p & 0x1fffffffu) - 0xB8AC8u;
        if (offset >= 32*56 || offset % 56) break;
        if (!mem_r8(p + 0x34) || !stage6_is_lamp(p)) continue;
        saved[count].node = p;
        saved[count++].active = mem_r8(p + 0x34);
        mem_w8(p + 0x34, 0);
    }
    ALIEN_8002115C__orig(c);
    for (unsigned i = 0; i < count; ++i)
        mem_w8(saved[i].node + 0x34, saved[i].active);
}

void ALIEN_8001D544__orig(CPU *c);
void ALIEN_8001D544(CPU *c) {
    if (!g_modern_lighting) {
        ALIEN_8001D544__orig(c);
        return;
    }
    /* a1 is the node being visited. The guest updates owners before
     * traversal and detaches lights afterwards. Do not mask a stale
     * list from the previous tick, especially when slots are reused. */
    uint32_t p = c->r[5];
    uint8_t active = stage6_is_lamp(p) ? mem_r8(p + 0x34) : 0;
    uint16_t raw = mem_r16(p + 0x22);
    uint16_t radius = active ? raw : stage6_traversal_radius(p,raw);
    if (radius != raw) mem_w16(p + 0x22, radius);
    if (active) mem_w8(p + 0x34, 0);
    ALIEN_8001D544__orig(c);
    if (active) mem_w8(p + 0x34, active);
    if (radius != raw) mem_w16(p + 0x22, raw);
}

/* Use canonical addresses here. cpu.c translates the selected entries for
 * the disc region only after matching the option to its original wrapper. */
bool native_enabled(uint32_t addr) {
    bool boost = g_base_scale < NO_BOOST_SCALE || g_legacy_60;
    switch (addr) {
    case 0x80082C4C: case 0x800163D4: case 0x80082AD4: return true;
    case 0x80030134:
    case 0x8002F364: case 0x8002F2E4: return g_hd_text_enabled;
    case 0x8001DB54: return g_modern_lighting || g_trace_lighting;
    case 0x8001D0CC: case 0x8001CD10:
    case 0x8002115C:
    case 0x8001D544: return g_modern_lighting;
    case 0x80030E68: return boost || g_legacy_balance;
    case 0x8003DA88: return g_legacy_60;
    case 0x80050730: return boost;
    case 0x80080FE4: return boost || g_limit_flashes;
    case 0x800A81BC: return g_pgxp;
    case 0x8005E8E8: return g_sprint_enabled || g_modern_controls;
    case 0x80053554: case 0x8001B3F0: return g_region==REGION_USA && g_modern_lighting && g_contrast_lighting;
    case 0x80062F04: return g_modern_controls;
    case 0x800625CC: return g_infinite_flashlight;
    case 0x800524F0: return g_extra_ammo;
    case 0x8001F4D0: case 0x800308B0: return auriga_show && g_region == REGION_USA;
    case 0x8004DEA8: return auriga_show || damage_enabled();
    case 0x800519D0: return auriga_show || damage_enabled();
    case 0x80032530: return g_stick_direct || g_modern_controls;
    case 0x8005ECBC: return g_stick_direct || g_mouse_look || g_scripted_mouse || g_modern_controls;
    case 0x8001EEC0:
        if (spu_uses_listener()) return true;
        /* fall through */
    case 0x80020848: return g_camera.fov_deg > 0 || g_modern_lighting || g_trace_lighting || (g_modern_controls && g_pgxp_cpu);
    case 0x80033A9C: return g_ws_enabled || g_automap_enabled || g_modern_hud || g_modern_controls;
    case 0x800343FC: return g_ws_enabled || g_modern_hud || g_modern_controls;
    case 0x80034A50: return g_ws_enabled || g_modern_hud;
    default: return false;
    }
}
