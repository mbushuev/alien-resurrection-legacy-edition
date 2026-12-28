/*
 * Stage 4: Modern Controls, Split Interact/Reload, Dedicated Flashlight,
 * Stamina-Governed Sprint & Radial Weapon/Item Wheel State Machine.
 */
#include "controls_stage4.h"
#include "../platform/flashlight_sfx.h"
#include "psx.h"
#include "../render/ui_icons_atlas.h"

#include <math.h>
#include <string.h>

#define PLAYER_OBJ_PTR      rg(0x800A49E8u)
#define PLAYER_STATE_PTR    rg(0x800A49ECu)
#define INVENTORY_PTR       rg(0x800A49F0u)
#define DEMO_PLAYBACK       rg(0x800A48C4u)
#define HUD_HIDDEN_FLAG     rg(0x800A48CCu)
#define FLASHLIGHT_CAPACITY rg(0x800A7B10u)
#define INTERACT_AVAILABLE  rg(0x800A88C4u)
#define CMD_BTNS_CUR        rg(0x800BDC18u)
#define CMD_BTNS_PREV       rg(0x800BDC1Cu)

#define FN_USE_ITEM         rg(0x80052FA0u)
#define FN_EQUIP_WEAPON     rg(0x8006294Cu)
#define FN_PLAY_UI_SFX      rg(0x8002BF40u)

#define CMD_BIT_USE_RELOAD  0x0002u
#define CMD_BIT_NEXT_ITEM   0x1000u
#define CMD_BIT_PREV_ITEM   0x2000u
#define CMD_BIT_NEXT_WPN    0x4000u
#define CMD_BIT_PREV_WPN    0x8000u

#define ITEM_FLASHLIGHT     76u

bool g_modern_controls = false;
bool g_modern_hud = false;
int g_crosshair = DEFAULT_HD_CROSSHAIR;
/* Native line packets enter the ordering table two display flips before
 * scan-out. Index by flip so duplicate presents reuse the same point. */
static struct { uint64_t flip; int x, y; } aim[3];
void stage4_aim(int x, int y) {
    uint64_t display = g_gpu_flip_counter + 2;
    unsigned i = (unsigned)(display % 3);
    aim[i].x = x;
    aim[i].y = y;
    aim[i].flip = display;
}
bool g_trace_controls = false;
int g_rumble_pct = 100;

static struct {
    /* Split Interact / Reload state */
    bool interact_cur, interact_prev;
    bool reload_cur, reload_prev;
    bool reload_game_cur, reload_game_prev;

    /* Dedicated flashlight rising-edge queue */
    bool flash_held_prev;
    bool flash_pending;

    /* Mouse wheel / direct weapon / item wheel pending actions */
    int wheel_weapon_steps;
    int direct_wpn_prev;
    uint16_t pending_equip_weapon; /* 48..55 */
    uint16_t pending_use_item;     /* 64..78 */

    /* Stamina-governed sprint */
    float stamina;
    bool exhausted;
    bool sprint_active;
    int regen_delay_vb;
    uint32_t last_stamina_vb;

    /* Radial wheel UI state */
    Stage4WheelMode wheel_mode;
    bool wpn_wheel_prev;
    bool itm_wheel_prev;
    bool step_next_prev;
    bool wheel_confirm_prev;
    bool quick_use_prev;
    int wheel_selected;
    uint32_t wheel_open_vb;
    bool ui_sfx_pending;
    float wheel_aim_x, wheel_aim_y;

    /* Live HUD telemetry latched directly from native ALIEN_80033A9C(r4=wpns, r5=items) */
    uint32_t last_hud_vb;
    bool have_hud_vb;
    int hud_streak;
    uint16_t hud_wpn_code;
    int hud_wpn_mag;
    bool hud_wpn_mag_pct;
    int hud_wpn_reserve;
    uint16_t hud_item_code;
    int hud_item_amt;
    bool hud_item_pct;
    uint16_t quick_item_code; /* user-chosen active quick-item from Item Wheel (never auto-consumed on release) */

    /* Live Motion Tracker state captured from ALIEN_800343FC */
    uint64_t tracker_flip;
    bool have_tracker;
    unsigned tracker_phase;
    int tracker_blip_count;
    Stage4TrackerBlip tracker_blips[16];
} C4 = {
    .stamina = 1.0f,
    .wheel_selected = -1,
    .hud_wpn_mag = -1,
    .hud_wpn_reserve = -1
};

static bool in_ram(uint32_t a) {
    return a != 0u && (a & 0x1FFFFFFFu) < 0x1FFF00u;
}

static int scale_hud_amount(uint16_t code, int raw_val, bool *out_is_pct) {
    *out_is_pct = false;
    if (raw_val < 0) return -1;
    uint32_t cap_addr = rg(0x800A7A44u) + (uint32_t)((int32_t)(int16_t)(code + 0x39u)) * 4u;
    int32_t cap = in_ram(cap_addr) ? (int32_t)mem_r32(cap_addr) : -1;
    if (cap > 0) {
        *out_is_pct = true;
        int pct = (raw_val * 100) / cap;
        if (pct > 100) pct = 100;
        if (pct < 0) pct = 0;
        return pct;
    }
    return raw_val;
}

/* The title screen owns a real player object. New Game writes the level
 * number before retiring it, so neither the level nor the native panel
 * call alone identifies a playable view. Keep this visual test separate
 * from the input gate (interacting with a movie must still be possible). */
static uint32_t menu_actor;
static uint64_t panel_flip;
static unsigned pending_panels;

/* USA main loop 80020220 can run an inset movie without switching the
 * display to RGB24. State 2 is the active level, 0/1 exit and loading. */
static bool scene_transition(void) {
    return g_region == REGION_USA &&
           (mem_r16(0x800A4610u) != 2 || mem_r8(0x800A47A8u) == 1);
}

static bool hud_scene(void) {
    DisplayInfo d;
    gpu_display_info(&d);
    uint32_t p = mem_r32(PLAYER_OBJ_PTR);
    unsigned level = mem_r8(rg(0x800A4612u));
    if (scene_transition() || pending_panels || !d.enabled || d.rgb24 || !level || level > 12 || !in_ram(p) || p == menu_actor)
        return false;
    /* The opening scripted camera still invokes both panel routines
     * before the first cut. The USA actor loses this bit at handoff. */
    if (g_region == REGION_USA && (mem_r32(p + 40) & 0x8000u)) return false;
    return (mem_r32(rg(0x8010C550u)) & 0xffffffu) != 0;
}

/* Legacy may use the original panels if fonts are unavailable or the
 * player turns off the HD overlay. Apply the same scene gate there. */
bool stage4_hide_native_hud(void) {
    return g_modern_hud || (g_modern_controls && !hud_scene());
}

void stage4_mark_hud_frame(uint32_t wpn_list_ptr, uint32_t itm_list_ptr) {
    uint32_t vb = mem_r32(rg(0x800A86A8u));
    int16_t hud_slide = (int16_t)mem_r16(rg(0x8010C550u) + 0x22u);
    if (hud_slide >= 3072) {
        /* Cutscene / transition has slid the HUD off-screen -> do not count as live HUD */
        C4.hud_streak = 0;
        C4.have_hud_vb = false;
        return;
    }
    if (C4.have_hud_vb && (uint32_t)(vb - C4.last_hud_vb) <= 6u) {
        if (C4.hud_streak < 30) C4.hud_streak++;
    } else {
        C4.hud_streak = 1;
    }
    if (pending_panels && !scene_transition() &&
        (pending_panels == 2 || panel_flip != g_gpu_flip_counter))
        --pending_panels;
    panel_flip = g_gpu_flip_counter;
    C4.last_hud_vb = vb;
    C4.have_hud_vb = true;

    C4.hud_wpn_code = 0;
    C4.hud_wpn_mag = -1;
    C4.hud_wpn_mag_pct = false;
    C4.hud_wpn_reserve = -1;
    if (in_ram(wpn_list_ptr)) {
        int32_t wcnt = (int32_t)mem_r32(wpn_list_ptr + 4u);
        uint32_t widx = mem_r32(wpn_list_ptr);
        if (wcnt > 0 && widx < 32u) {
            uint32_t ent = wpn_list_ptr + 8u + widx * 8u;
            if (in_ram(ent)) {
                uint16_t code = mem_r16(ent);
                int16_t mag_raw = (int16_t)mem_r16(ent + 4u);
                int16_t res_raw = (int16_t)mem_r16(ent + 6u);
                C4.hud_wpn_code = code;
                C4.hud_wpn_mag = scale_hud_amount(code, (int)mag_raw, &C4.hud_wpn_mag_pct);
                C4.hud_wpn_reserve = (int)res_raw;
            }
        }
    }

    C4.hud_item_code = 0;
    C4.hud_item_amt = 0;
    C4.hud_item_pct = false;
    if (in_ram(itm_list_ptr)) {
        int32_t icnt = (int32_t)mem_r32(itm_list_ptr + 4u);
        uint32_t iidx = mem_r32(itm_list_ptr);
        if (icnt > 0 && iidx < 32u) {
            uint32_t ent = itm_list_ptr + 8u + iidx * 8u;
            if (in_ram(ent)) {
                uint16_t code = mem_r16(ent);
                int16_t amt_raw = (int16_t)mem_r16(ent + 4u);
                C4.hud_item_code = code;
                C4.hud_item_amt = scale_hud_amount(code, (int)amt_raw, &C4.hud_item_pct);
            }
        }
    }
}

void stage4_mark_tracker_frame(unsigned phase, const Stage4TrackerBlip *blips, int nblips) {
    C4.tracker_flip = g_gpu_flip_counter;
    C4.have_tracker = true;
    C4.tracker_phase = phase & 7u;
    if (nblips < 0) nblips = 0;
    if (nblips > 16) nblips = 16;
    C4.tracker_blip_count = nblips;
    if (nblips > 0 && blips)
        memcpy(C4.tracker_blips, blips, (size_t)nblips * sizeof(Stage4TrackerBlip));
}

static bool gameplay_live(void) {
    uint32_t p = mem_r32(PLAYER_OBJ_PTR);
    if (!in_ram(p) || mem_r32(DEMO_PLAYBACK) != 0u || mem_r32(HUD_HIDDEN_FLAG) != 0u)
        return false;
    uint8_t lvl = mem_r8(rg(0x800A4612u));
    if (lvl >= 0x11u) /* outside live gameplay levels (Main Menu / Cutscene / Pause / Game Over) */
        return false;
    int hp_raw = (int)(int16_t)mem_r16(p + 0x148u);
    if (hp_raw <= 0) /* player dead -> hide gameplay HUD immediately */
        return false;
    int16_t hud_slide = (int16_t)mem_r16(rg(0x8010C550u) + 0x22u);
    if (hud_slide >= 3072) /* HUD slid off-screen during cutscenes / transitions */
        return false;
    if (!C4.have_hud_vb || C4.hud_streak < 6)
        return false;
    uint32_t vb = mem_r32(rg(0x800A86A8u));
    return (uint32_t)(vb - C4.last_hud_vb) <= 6u;
}

static bool hud_gameplay_visible(void) {
    return gameplay_live() && hud_scene() && g_gpu_flip_counter - panel_flip <= 1;
}

/* One sample per guest vblank. Snapshots can be queried by the renderer,
 * tracing and the UI on the same tick, so never advance this in a getter.
 * This is display-only history. Nothing is written to guest RAM or saves. */
static struct {
    uint32_t actor;
    unsigned level, head;
    int hp;
    float phase, impact, bpm, samples[STAGE4_ECG_SAMPLES];
} pulse;

static float pulse_lobe(float x, float center, float width) {
    float q = (x - center) / width;
    float t = fmaxf(0.0f, 1.0f - q*q);
    return t*t;
}

static void pulse_sample(float rate, float amplitude) {
    pulse.phase += pulse.bpm / (60.0f * rate);
    if (pulse.phase >= 1.0f) pulse.phase -= 1.0f;
    float p = pulse.phase;
    /* Widen the QRS peak at high rates to keep it visible at 50/60 Hz. */
    float width = fmaxf(0.046f, 1.65f * pulse.bpm / (60.0f * rate));
    float wave = 0.13f*pulse_lobe(p, 0.17f, 0.075f)
               - 0.24f*pulse_lobe(p, 0.29f, 0.042f)
               +       pulse_lobe(p, 0.37f, width)
               - 0.48f*pulse_lobe(p, 0.45f, 0.054f)
               + 0.29f*pulse_lobe(p, 0.71f, 0.135f);
    pulse.samples[pulse.head] = amplitude * wave;
    pulse.head = (pulse.head + 1) % STAGE4_ECG_SAMPLES;
}

static void pulse_tick(uint32_t actor, unsigned level) {
    const float rate = g_region == REGION_EUROPE ? 50.0f : 60.0f;
    int hp = (int16_t)mem_r16(actor + 0x148u);
    if (hp > 4096) hp = 4096;
    float wound = 1.0f - hp / 4096.0f;
    float effort = fminf(1.0f, 1.0f - C4.stamina + (C4.sprint_active ? 0.35f : 0));
    float baseline = 68.0f + 48.0f*wound + 32.0f*effort;
    bool start = actor != pulse.actor || level != pulse.level;
    if (start) {
        pulse.actor = actor;
        pulse.level = level;
        pulse.hp = hp;
        pulse.impact = pulse.phase = 0;
        pulse.bpm = baseline;
    }
    int lost = pulse.hp - hp;
    pulse.hp = hp;
    pulse.impact *= 1.0f - 0.85f/rate;
    if (lost > 0) {
        float hit = fminf(1.0f, 0.14f + lost / 1280.0f);
        pulse.impact = fminf(1.0f, pulse.impact + hit);
        pulse.bpm += 28.0f*hit;
    }
    float target = baseline + 43.0f*pulse.impact;
    pulse.bpm += (target - pulse.bpm) * (target > pulse.bpm ? 5.0f : 1.7f) / rate;
    pulse.bpm = fminf(164.0f, pulse.bpm);
    float amplitude = fminf(1.0f, 0.68f + 0.18f*wound + 0.09f*effort + 0.32f*pulse.impact);
    int count = start ? STAGE4_ECG_SAMPLES : 1;
    for (int i = 0; i < count; ++i) pulse_sample(rate, amplitude);
    if (g_trace_controls)
        LOGI("ecg", "%d %d %d %d %d %u", hp, lost, (int)(pulse.bpm*10),
             (int)(pulse.impact*1000), (int)(amplitude*1000), pulse.head);
}

void stage4_display_tick(void) {
    if (!g_modern_controls && !g_modern_hud) return;
    uint32_t p = mem_r32(PLAYER_OBJ_PTR);
    unsigned level = mem_r8(rg(0x800A4612u));
    if (!p || (level >= 30 && level < 34)) menu_actor = p;
    /* The old panel can still be recent in guest time at movie return.
     * The first call can still belong to the inset playback buffer.
     * Require panel calls on two distinct flips after the handoff. */
    if (scene_transition()) pending_panels = 2;
    if (g_modern_hud && hud_gameplay_visible())
        pulse_tick(p, level);
    else
        pulse.actor = 0;
}

bool stage4_is_gameplay_live(void) {
    return gameplay_live();
}

void stage4_reset(void) {
    memset(aim, 0, sizeof aim);
    pulse.actor = 0;
    C4.interact_cur = C4.interact_prev = false;
    C4.reload_cur = C4.reload_prev = false;
    C4.reload_game_cur = C4.reload_game_prev = false;
    C4.flash_held_prev = false;
    C4.flash_pending = false;
    C4.wheel_weapon_steps = 0;
    C4.direct_wpn_prev = 0;
    C4.pending_equip_weapon = 0;
    C4.pending_use_item = 0;
    C4.stamina = 1.0f;
    C4.exhausted = false;
    C4.sprint_active = false;
    C4.regen_delay_vb = 0;
    C4.last_stamina_vb = 0;
    C4.wheel_mode = S4_WHEEL_NONE;
    C4.wpn_wheel_prev = C4.itm_wheel_prev = C4.step_next_prev = false;
    C4.wheel_confirm_prev = C4.quick_use_prev = false;
    C4.wheel_selected = -1;
    C4.wheel_open_vb = 0;
    C4.ui_sfx_pending = false;
    C4.wheel_aim_x = C4.wheel_aim_y = 0.0f;
    menu_actor = 0;
    panel_flip = 0;
    pending_panels = 0;
    C4.last_hud_vb = 0;
    C4.have_hud_vb = false;
    C4.hud_streak = 0;
    C4.hud_wpn_code = 0;
    C4.hud_wpn_mag = -1;
    C4.hud_wpn_mag_pct = false;
    C4.hud_wpn_reserve = -1;
    C4.hud_item_code = 0;
    C4.hud_item_amt = 0;
    C4.hud_item_pct = false;
    C4.quick_item_code = 0;
    C4.tracker_flip = 0;
    C4.have_tracker = false;
    C4.tracker_phase = 0;
    C4.tracker_blip_count = 0;
}

/* Weapon table matching TEXTUK.TUK indices and ui_icons_atlas.h */
static const struct { uint16_t code; uint16_t ammo_code; uint16_t tuk; int icon; } k_weapons[8] = {
    { 48, 56, 27, UI_ICON_WPN_PISTOL },
    { 49, 57, 28, UI_ICON_WPN_SHOTGUN },
    { 50, 58, 29, UI_ICON_WPN_PULSE_RIFLE },
    { 51, 59, 30, UI_ICON_WPN_FLAMETHROWER },
    { 52, 60, 31, UI_ICON_WPN_ELECTRIC_GUN },
    { 53, 61, 32, UI_ICON_WPN_GRENADE_LAUNCHER },
    { 54, 62, 33, UI_ICON_WPN_LASER_RIFLE },
    { 55, 63, 34, UI_ICON_WPN_ROCKET_LAUNCHER },
};

/* All non-flashlight inventory items in tactical wheel priority order (consumables + all 7 keycards + tools).
 * Flashlight (76/77) is intentionally excluded because it has its own dedicated [F] key and HUD widget. */
static const uint16_t k_item_candidates[] = {
    64, /* Small Medikit */
    65, /* Medium Medikit */
    66, /* Large Medikit */
    79, /* Portable Autodoc */
    78, /* Battery */
    67, 68, 69, 70, 71, 72, 73, /* Per-level Keycards 0..6 */
    75, /* Detonator */
    74, /* Fire Extinguisher */
    80  /* Save Point */
};

static bool item_is_keycard(uint16_t code) {
    return code >= 67u && code <= 73u;
}

/* Exact replica of ALIEN_80033EC8..0x80033F10: resolves per-level keycard names from 0x80094138 */
static uint16_t item_tuk_index(uint16_t code) {
    if (item_is_keycard(code)) {
        uint8_t lvl = mem_r8(rg(0x800A4612u));
        uint16_t base = mem_r16(rg(0x80094138u) + (uint32_t)lvl * 2u);
        if (base >= 1u) {
            uint16_t idx = (uint16_t)(base + (code - 67u) - 1u);
            if (idx < 350u) return idx;
        }
    }
    return (code >= 21u) ? (uint16_t)(code - 21u) : 0u;
}

static bool inv_is_owned(uint32_t inv, uint16_t code) {
    if (!in_ram(inv) || code < 48u || code > 111u) return false;
    uint32_t idx = (uint32_t)(code - 48u);
    uint32_t mask = mem_r32(inv + 4u + (idx >> 5) * 4u);
    return (mask & (1u << (idx & 31u))) != 0u;
}

static int16_t inv_read_item(uint32_t inv, uint16_t code) {
    if (!inv_is_owned(inv, code)) return 0;
    return (int16_t)mem_r16(inv + 12u + (uint32_t)(code - 48u) * 2u);
}

static bool item_code_owned(uint32_t inv, uint16_t code) {
    if (code == ITEM_FLASHLIGHT || code == 77u) return false;
    if (!inv_is_owned(inv, code)) return false;
    int16_t qty = inv_read_item(inv, code);
    if ((code >= 64u && code <= 73u) || code == 75u || code == 78u)
        return qty != 0;
    return true;
}

static int build_item_wheel_codes(uint32_t inv, uint16_t out_codes[8]) {
    memset(out_codes, 0, 8 * sizeof(uint16_t));
    int n = 0;
    for (size_t i = 0; i < sizeof(k_item_candidates) / sizeof(k_item_candidates[0]) && n < 8; i++) {
        uint16_t code = k_item_candidates[i];
        if (item_code_owned(inv, code))
            out_codes[n++] = code;
    }
    return n;
}

static bool wheel_slot_is_owned(Stage4WheelMode mode, int slot) {
    if (slot < 0 || slot >= 8 || !gameplay_live()) return false;
    uint32_t inv = mem_r32(INVENTORY_PTR);
    if (mode == S4_WHEEL_WEAPON)
        return inv_is_owned(inv, k_weapons[slot].code);
    if (mode == S4_WHEEL_ITEM) {
        uint16_t codes[8];
        build_item_wheel_codes(inv, codes);
        return codes[slot] != 0u;
    }
    return false;
}

static uint16_t wheel_item_slot_code(int slot) {
    if (slot < 0 || slot >= 8 || !gameplay_live()) return 0u;
    uint16_t codes[8];
    build_item_wheel_codes(mem_r32(INVENTORY_PTR), codes);
    return codes[slot];
}

static int find_item_slot(uint16_t code) {
    if (code == 0u || !gameplay_live()) return -1;
    uint16_t codes[8];
    build_item_wheel_codes(mem_r32(INVENTORY_PTR), codes);
    for (int i = 0; i < 8; i++)
        if (codes[i] == code) return i;
    return -1;
}

static uint32_t current_equipped_weapon(void) {
    uint32_t pstate = mem_r32(PLAYER_STATE_PTR);
    uint32_t pobj = mem_r32(PLAYER_OBJ_PTR);
    uint32_t wcode = in_ram(pstate) ? mem_r32(pstate + 0x64u) : 0u;
    if (wcode < 48u || wcode > 55u)
        wcode = in_ram(pobj) ? (uint32_t)mem_r8(pobj + 0x170u) : 0u;
    return (wcode >= 48u && wcode <= 55u) ? wcode : 0u;
}

static int wheel_default_slot(Stage4WheelMode mode) {
    if (!gameplay_live()) return -1;
    if (mode == S4_WHEEL_WEAPON) {
        uint32_t wcode = current_equipped_weapon();
        if (wcode >= 48u && wcode <= 55u && wheel_slot_is_owned(S4_WHEEL_WEAPON, (int)(wcode - 48u)))
            return (int)(wcode - 48u);
    } else if (mode == S4_WHEEL_ITEM) {
        uint16_t pref = C4.quick_item_code ? C4.quick_item_code : C4.hud_item_code;
        int ps = find_item_slot(pref);
        if (ps >= 0 && wheel_slot_is_owned(S4_WHEEL_ITEM, ps))
            return ps;
    }
    for (int i = 0; i < 8; i++)
        if (wheel_slot_is_owned(mode, i))
            return i;
    return -1;
}

static int wheel_step_owned(Stage4WheelMode mode, int cur, int dir) {
    int start = (cur >= 0 && cur < 8) ? cur : (dir > 0 ? 7 : 0);
    for (int k = 1; k <= 8; k++) {
        int cand = (start + dir * k + 8) & 7;
        if (wheel_slot_is_owned(mode, cand))
            return cand;
    }
    return -1;
}

void stage4_feed_input(bool interact_held, bool reload_held, bool flashlight_held,
                       int wheel_steps, int direct_weapon_slot,
                       bool weapon_wheel_held, bool item_wheel_held,
                       float wheel_dx, float wheel_dy, bool wheel_step_next,
                       bool wheel_confirm_held, bool quick_item_use_held, bool stick_selection) {
    if (!g_modern_controls) return;
    if (!gameplay_live()) {
        C4.wheel_mode = S4_WHEEL_NONE;
        C4.wpn_wheel_prev = weapon_wheel_held;
        C4.itm_wheel_prev = item_wheel_held;
        C4.flash_held_prev = flashlight_held;
        C4.wheel_confirm_prev = wheel_confirm_held;
        C4.quick_use_prev = quick_item_use_held;
        return;
    }

    C4.interact_prev = C4.interact_cur;
    C4.interact_cur = interact_held;
    C4.reload_prev = C4.reload_cur;
    C4.reload_cur = reload_held;

    if (flashlight_held && !C4.flash_held_prev) {
        C4.flash_pending = true;
        if (g_trace_controls) LOGI("stage4", "queued dedicated ACT_FLASHLIGHT toggle");
    }
    C4.flash_held_prev = flashlight_held;

    if (wheel_steps != 0) {
        if (C4.wheel_mode != S4_WHEEL_NONE) {
            int next_s = wheel_step_owned(C4.wheel_mode, C4.wheel_selected, wheel_steps > 0 ? 1 : -1);
            if (next_s != C4.wheel_selected) {
                C4.wheel_selected = next_s;
                C4.ui_sfx_pending = true;
            }
        } else {
            C4.wheel_weapon_steps += wheel_steps;
        }
    }

    if (direct_weapon_slot >= 1 && direct_weapon_slot <= 8 && direct_weapon_slot != C4.direct_wpn_prev) {
        uint16_t want = (uint16_t)(47 + direct_weapon_slot);
        if (want != (uint16_t)current_equipped_weapon())
            C4.pending_equip_weapon = want;
    }
    C4.direct_wpn_prev = direct_weapon_slot;

    /* Weapon Wheel: hold Q -> aim/scroll -> release or click LMB to equip */
    if (weapon_wheel_held && !C4.wpn_wheel_prev) {
        C4.wheel_mode = S4_WHEEL_WEAPON;
        C4.wheel_selected = wheel_default_slot(S4_WHEEL_WEAPON);
        C4.wheel_open_vb = mem_r32(rg(0x800A86A8u));
        C4.ui_sfx_pending = true;
        C4.wheel_aim_x = C4.wheel_aim_y = 0.0f;
        if (g_trace_controls) LOGI("stage4", "opened Weapon Wheel (slot=%d)", C4.wheel_selected);
    } else if (!weapon_wheel_held && C4.wpn_wheel_prev && C4.wheel_mode == S4_WHEEL_WEAPON) {
        if (C4.wheel_selected >= 0 && C4.wheel_selected < 8 &&
            wheel_slot_is_owned(S4_WHEEL_WEAPON, C4.wheel_selected)) {
            uint16_t want = k_weapons[C4.wheel_selected].code;
            if (want != (uint16_t)current_equipped_weapon()) {
                C4.pending_equip_weapon = want;
                if (g_trace_controls) LOGI("stage4", "Weapon Wheel selected code=%u", C4.pending_equip_weapon);
            }
        }
        C4.wheel_mode = S4_WHEEL_NONE;
    }
    C4.wpn_wheel_prev = weapon_wheel_held;

    /* Item Wheel: hold Tab -> highlight -> release ONLY selects active Quick-Item (never wastes medikits!).
     * Explicit confirmation (LMB or E while wheel open, or G in gameplay) uses the item. */
    if (item_wheel_held && !C4.itm_wheel_prev) {
        C4.wheel_mode = S4_WHEEL_ITEM;
        C4.wheel_selected = wheel_default_slot(S4_WHEEL_ITEM);
        C4.wheel_open_vb = mem_r32(rg(0x800A86A8u));
        C4.ui_sfx_pending = true;
        C4.wheel_aim_x = C4.wheel_aim_y = 0.0f;
        if (g_trace_controls) LOGI("stage4", "opened Item Wheel (slot=%d)", C4.wheel_selected);
    } else if (!item_wheel_held && C4.itm_wheel_prev && C4.wheel_mode == S4_WHEEL_ITEM) {
        uint16_t sel_code = wheel_item_slot_code(C4.wheel_selected);
        if (sel_code != 0u) {
            C4.quick_item_code = sel_code;
            if (g_trace_controls) LOGI("stage4", "Item Wheel armed quick-item code=%u (not auto-used)", C4.quick_item_code);
        }
        C4.wheel_mode = S4_WHEEL_NONE;
    }
    C4.itm_wheel_prev = item_wheel_held;

    if (C4.wheel_mode != S4_WHEEL_NONE) {
        if (wheel_step_next && !C4.step_next_prev) {
            int next_s = wheel_step_owned(C4.wheel_mode, C4.wheel_selected, 1);
            if (next_s != C4.wheel_selected) {
                C4.wheel_selected = next_s;
                C4.ui_sfx_pending = true;
            }
        }
        if (fabsf(wheel_dx) > 0.01f || fabsf(wheel_dy) > 0.01f) {
            C4.wheel_aim_x = stick_selection ? wheel_dx : C4.wheel_aim_x * 0.75f + wheel_dx;
            C4.wheel_aim_y = stick_selection ? wheel_dy : C4.wheel_aim_y * 0.75f + wheel_dy;
            float mag = sqrtf(C4.wheel_aim_x * C4.wheel_aim_x + C4.wheel_aim_y * C4.wheel_aim_y);
            if (mag > 8.0f) {
                /* 0 = top (12 o'clock), clockwise in 45-degree sectors */
                float ang = atan2f(C4.wheel_aim_x, -C4.wheel_aim_y);
                if (ang < 0.0f) ang += 6.2831853f;
                int sector = (int)floorf((ang + 0.3926991f) / 0.7853982f) & 7;
                if (wheel_slot_is_owned(C4.wheel_mode, sector) && sector != C4.wheel_selected) {
                    C4.wheel_selected = sector;
                    C4.ui_sfx_pending = true;
                }
            }
        }
    }

    /* Explicit confirmation inside open wheel (LMB / E) */
    if (C4.wheel_mode != S4_WHEEL_NONE && wheel_confirm_held && !C4.wheel_confirm_prev) {
        if (C4.wheel_selected >= 0 && C4.wheel_selected < 8 &&
            wheel_slot_is_owned(C4.wheel_mode, C4.wheel_selected)) {
            if (C4.wheel_mode == S4_WHEEL_WEAPON) {
                uint16_t want = k_weapons[C4.wheel_selected].code;
                if (want != (uint16_t)current_equipped_weapon())
                    C4.pending_equip_weapon = want;
            } else if (C4.wheel_mode == S4_WHEEL_ITEM) {
                uint16_t sel_code = wheel_item_slot_code(C4.wheel_selected);
                if (sel_code != 0u) {
                    C4.quick_item_code = sel_code;
                    if (!item_is_keycard(sel_code))
                        C4.pending_use_item = sel_code;
                    C4.ui_sfx_pending = true;
                    if (g_trace_controls) LOGI("stage4", "Item Wheel confirmed code=%u", sel_code);
                }
            }
            C4.wheel_mode = S4_WHEEL_NONE;
        }
    }
    C4.wheel_confirm_prev = wheel_confirm_held;

    /* Dedicated quick-use selected item key (G) in gameplay */
    if (C4.wheel_mode == S4_WHEEL_NONE && quick_item_use_held && !C4.quick_use_prev) {
        uint32_t inv = mem_r32(INVENTORY_PTR);
        uint16_t code = C4.quick_item_code;
        if (!item_code_owned(inv, code))
            code = item_code_owned(inv, C4.hud_item_code) ? C4.hud_item_code : 0u;
        if (code == 0u) {
            uint16_t codes[8];
            int n = build_item_wheel_codes(inv, codes);
            for (int i = 0; i < n; i++) {
                if (!item_is_keycard(codes[i])) { code = codes[i]; break; }
            }
        }
        if (code != 0u && !item_is_keycard(code)) {
            C4.quick_item_code = code;
            C4.pending_use_item = code;
            C4.ui_sfx_pending = true;
            if (g_trace_controls) LOGI("stage4", "Quick-use G triggered item code=%u", code);
        }
    }
    C4.quick_use_prev = quick_item_use_held;
    C4.step_next_prev = wheel_step_next;
}

void stage4_on_cmd_block(void) {
    if (!g_modern_controls || !gameplay_live()) return;

    uint32_t cur = mem_r32(CMD_BTNS_CUR);
    uint32_t prev = mem_r32(CMD_BTNS_PREV);

    /* Dedicated ACT_INTERACT injects bit 0x0002 for doors/switches/terminals */
    if (C4.interact_cur) cur |= CMD_BIT_USE_RELOAD;
    if (C4.interact_prev) prev |= CMD_BIT_USE_RELOAD;

    /* Mouse wheel pulses next/prev weapon bits */
    if (C4.wheel_weapon_steps > 0) {
        cur |= CMD_BIT_NEXT_WPN;
        prev &= ~CMD_BIT_NEXT_WPN;
        C4.wheel_weapon_steps--;
    } else if (C4.wheel_weapon_steps < 0) {
        cur |= CMD_BIT_PREV_WPN;
        prev &= ~CMD_BIT_PREV_WPN;
        C4.wheel_weapon_steps++;
    }

    mem_w32(CMD_BTNS_CUR, cur);
    mem_w32(CMD_BTNS_PREV, prev);
}

bool stage4_sprint_allow(uint32_t obj, bool want_sprint, bool moving, int fs) {
    if (!g_modern_controls) return want_sprint;
    uint32_t vb = mem_r32(rg(0x800A86A8u)); /* VBLANK_COUNT */
    if (vb == C4.last_stamina_vb)
        return C4.sprint_active;
    C4.last_stamina_vb = vb;
    if (fs < 1) fs = 1;
    if (fs > 6) fs = 6;
    bool standing = (mem_r8(obj + 0x171u) == 0u);

    if (want_sprint && moving && standing && !C4.exhausted && C4.stamina > 0.0f) {
        /* ~5.5 seconds of continuous sprinting at 60 Hz */
        C4.stamina -= (1.0f / (5.5f * 60.0f)) * (float)fs;
        if (C4.stamina <= 0.0f) {
            C4.stamina = 0.0f;
            C4.exhausted = true;
            if (g_trace_controls) LOGI("stage4", "stamina exhausted -> cooldown");
        }
        C4.regen_delay_vb = 45; /* 0.75s pause before regen */
        C4.sprint_active = true;
        return true;
    }

    C4.sprint_active = false;
    if (C4.regen_delay_vb > 0) {
        C4.regen_delay_vb -= fs;
        if (C4.regen_delay_vb < 0) C4.regen_delay_vb = 0;
    } else if (C4.stamina < 1.0f) {
        /* Faster regen when standing still (~3.8s), slightly slower when walking (~5.5s) */
        float rate = moving ? (1.0f / (5.5f * 60.0f)) : (1.0f / (3.8f * 60.0f));
        C4.stamina += rate * (float)fs;
        if (C4.stamina >= 1.0f) C4.stamina = 1.0f;
        if (C4.exhausted && C4.stamina >= 0.22f) C4.exhausted = false;
    }
    return false;
}

static void safe_guest_call2(CPU *c, uint32_t fn_addr, uint32_t a0, uint32_t a1) {
    uint32_t saved_r[32];
    memcpy(saved_r, c->r, sizeof saved_r);
    uint32_t saved_hi = c->hi, saved_lo = c->lo;
    c->r[4] = a0;
    c->r[5] = a1;
    guest_call(c, fn_addr);
    memcpy(c->r, saved_r, sizeof saved_r);
    c->hi = saved_hi;
    c->lo = saved_lo;
}

static void safe_guest_call_ui_sfx(CPU *c) {
    uint32_t saved_r[32];
    memcpy(saved_r, c->r, sizeof saved_r);
    uint32_t saved_hi = c->hi, saved_lo = c->lo;
    c->r[29] -= 0x20u;
    mem_w32(c->r[29] + 0x10u, 0u); /* 5th arg = 0 (no loop) */
    c->r[4] = 0u;
    c->r[5] = 0xE1u; /* authentic FATHER terminal beep SFX */
    c->r[6] = 0x0Cu;
    c->r[7] = 0x20u;
    guest_call(c, FN_PLAY_UI_SFX);
    memcpy(c->r, saved_r, sizeof saved_r);
    c->hi = saved_hi;
    c->lo = saved_lo;
}

void stage4_on_player_update(void *cpu_ptr, uint32_t player_obj) {
    if (!g_modern_controls || !gameplay_live() || !cpu_ptr) return;
    CPU *c = (CPU *)cpu_ptr;

    if (C4.ui_sfx_pending) {
        C4.ui_sfx_pending = false;
        safe_guest_call_ui_sfx(c);
    }

    /* Latch reload edge once per player update so 0x80062F04 sees exact game-frame edge */
    C4.reload_game_prev = C4.reload_game_cur;
    C4.reload_game_cur = C4.reload_cur;

    if (C4.flash_pending) {
        C4.flash_pending = false;
        uint32_t pstate = mem_r32(PLAYER_STATE_PTR);
        uint32_t before = in_ram(pstate) ? mem_r32(pstate + 0x3Cu) : 0u;
        safe_guest_call2(c, FN_USE_ITEM, player_obj, ITEM_FLASHLIGHT);
        uint32_t after = in_ram(pstate) ? mem_r32(pstate + 0x3Cu) : 0u;
        if ((before ^ after) & 0x1000u)
            flashlight_sfx_start((after & 0x1000u) != 0u);
        if (g_trace_controls)
            LOGI("stage4", "ACT_FLASHLIGHT -> 0x80052FA0(player, 76): flags 0x%X -> 0x%X (on=%d)",
                 before, after, (int)((after & 0x1000u) != 0u));
    }

    if (C4.pending_equip_weapon >= 48u && C4.pending_equip_weapon <= 55u) {
        uint32_t wcode = C4.pending_equip_weapon;
        C4.pending_equip_weapon = 0;
        uint32_t inv = mem_r32(INVENTORY_PTR);
        if (wcode == current_equipped_weapon()) {
            if (g_trace_controls) LOGI("stage4", "weapon code=%u already equipped (skipped)", wcode);
        } else if (inv_is_owned(inv, (uint16_t)wcode)) {
            safe_guest_call2(c, FN_EQUIP_WEAPON, player_obj, wcode);
            if (g_trace_controls) LOGI("stage4", "equipped weapon code=%u", wcode);
        } else if (g_trace_controls) {
            LOGI("stage4", "weapon code=%u not owned in inventory", wcode);
        }
    }

    if (C4.pending_use_item >= 64u && C4.pending_use_item <= 80u) {
        uint32_t icode = C4.pending_use_item;
        C4.pending_use_item = 0;
        safe_guest_call2(c, FN_USE_ITEM, player_obj, icode);
        if (g_trace_controls) LOGI("stage4", "used item code=%u via 0x80052FA0", icode);
    }
}

void stage4_weapon_update_enter(uint32_t *saved_cur, uint32_t *saved_prev, uint16_t *saved_int) {
    *saved_cur = mem_r32(CMD_BTNS_CUR);
    *saved_prev = mem_r32(CMD_BTNS_PREV);
    *saved_int = mem_r16(INTERACT_AVAILABLE);

    /* Replace bit 0x0002 strictly with dedicated ACT_RELOAD so Interact never reloads! */
    uint32_t new_cur = (*saved_cur & ~CMD_BIT_USE_RELOAD) |
                       (C4.reload_game_cur ? CMD_BIT_USE_RELOAD : 0u);
    uint32_t new_prev = (*saved_prev & ~CMD_BIT_USE_RELOAD) |
                        (C4.reload_game_prev ? CMD_BIT_USE_RELOAD : 0u);
    mem_w32(CMD_BTNS_CUR, new_cur);
    mem_w32(CMD_BTNS_PREV, new_prev);

    /* Allow reloading even while facing a door, switch, or terminal */
    if (C4.reload_game_cur && !C4.reload_game_prev) {
        mem_w16(INTERACT_AVAILABLE, 0);
        if (g_trace_controls)
            LOGI("stage4", "ACT_RELOAD rising edge in 0x80062F04 (interact_flag was %u)", *saved_int);
    }
}

void stage4_weapon_update_exit(uint32_t saved_cur, uint32_t saved_prev, uint16_t saved_int) {
    mem_w32(CMD_BTNS_CUR, saved_cur);
    mem_w32(CMD_BTNS_PREV, saved_prev);
    mem_w16(INTERACT_AVAILABLE, saved_int);
}

/* USA 3397C stores each gauge pointer and capacity in separate tables.
 * Match the current player before reading. An old timer alone must never
 * re-enable a cured player's gauge or survive a change of character. */
static Stage4Gauge player_gauge(unsigned slot, uint32_t field) {
    uint32_t source = mem_r32(0x8010C578u + 4u * slot);
    if ((source & 0x1fffffffu) != (field & 0x1fffffffu))
        return (Stage4Gauge){0};
    uint32_t max = mem_r32(0x800941F4u + 8u * slot);
    if (!max || max > 32767u)
        return (Stage4Gauge){0};
    int left = (int16_t)mem_r16(field);
    return (Stage4Gauge){left < 0 ? 0 : left > (int)max ? (int)max : left, (int)max};
}

void stage4_snapshot_hud(Stage4HudState *out) {
    memset(out, 0, sizeof *out);
    if (!g_modern_controls && !g_modern_hud) return;
    out->in_gameplay = hud_gameplay_visible();
    unsigned idx = (unsigned)(g_gpu_flip_counter % 3);
    if (g_modern_hud && (out->in_gameplay || mem_r32(DEMO_PLAYBACK)) &&
        g_gpu_flip_counter && aim[idx].flip == g_gpu_flip_counter) {
        out->sight = g_crosshair;
        out->aim_x = aim[idx].x;
        out->aim_y = aim[idx].y;
    }

    if (!out->in_gameplay) return;
    out->hud_visible = (mem_r32(HUD_HIDDEN_FLAG) == 0u);
    /* Authentic PS1 HUD tint & fade from 0x8010C550 (handles desaturated/faded/dimmed HUD states!) */
    uint32_t hud_col = mem_r32(rg(0x8010C550u));
    float tr = (float)(hud_col & 0xFFu);
    float tg = (float)((hud_col >> 8) & 0xFFu);
    float tb = (float)((hud_col >> 16) & 0xFFu);
    /* Preserve ratios above 128. The dimmest fully deployed panel is
     * neutral 96,96,96. Keep its backing opaque against bright weapons.
     * hud_scene has ruled out black. */
    float peak = fmaxf(tr, fmaxf(tg, tb));
    out->hud_fade = fminf(peak / 96.0f, 1.0f);
    out->hud_tint_r = tr / peak;
    out->hud_tint_g = tg / peak;
    out->hud_tint_b = tb / peak;
    int16_t hud_slide = (int16_t)mem_r16(rg(0x8010C550u) + 0x22u);
    if (hud_slide > 0) {
        float sf = 1.0f - (float)hud_slide / 3072.0f;
        if (sf < 0.0f) sf = 0.0f;
        out->hud_fade *= sf;
    }

    uint32_t inv = mem_r32(INVENTORY_PTR);
    /* 34C24 dispatches the tracker before the other panels, only for item
     * 81. Use its signed quantity (normally -1), not the wheel's item mask.
     * Match the same guest panel, even across repeated host presentations. */
    out->tracker_active = C4.have_tracker && C4.tracker_flip == panel_flip &&
                          in_ram(inv) && mem_r16(inv + 78u) != 0;
    if (out->tracker_active) {
        out->tracker_phase = C4.tracker_phase;
        out->tracker_slide = fminf(1.0f, mem_r8(rg(0x8010C550u) + 37u) / 80.0f);
        out->tracker_blip_count = C4.tracker_blip_count;
        if (C4.tracker_blip_count > 0)
            memcpy(out->tracker_blips, C4.tracker_blips,
                   (size_t)C4.tracker_blip_count * sizeof(Stage4TrackerBlip));
    }

    uint32_t pobj = mem_r32(PLAYER_OBJ_PTR);
    uint32_t pstate = mem_r32(PLAYER_STATE_PTR);

    if (g_region == REGION_USA && (pobj & 0x1fffffffu) <= 0x1ffe00u) {
        /* 5FFBC registers infection and 52F70 removes it on treatment.
         * Underwater 62680 independently registers the oxygen supply. */
        out->infection = player_gauge(1, pobj + 338u);
        out->oxygen = player_gauge(2, pobj + 340u);
    }

    int hp_raw = in_ram(pobj) ? (int)(int16_t)mem_r16(pobj + 0x148u) : 0;
    if (hp_raw < 0) hp_raw = 0;
    if (hp_raw > 4096) hp_raw = 4096;
    if (pulse.actor && pulse.actor == pobj) {
        out->ecg_samples = pulse.samples;
        out->ecg_head = pulse.head;
        out->ecg_impact = pulse.impact;
    }
    out->health = (float)hp_raw / 4096.0f;
    out->health_pct = (hp_raw * 100 + 2048) / 4096;
    if (hp_raw > 0 && !out->health_pct) out->health_pct = 1;

    out->stamina = C4.stamina;
    out->exhausted = C4.exhausted;
    out->sprint_active = C4.sprint_active;
    out->interact_available = (mem_r16(INTERACT_AVAILABLE) != 0);

    out->flashlight_owned = inv_is_owned(inv, ITEM_FLASHLIGHT);
    out->flashlight_on = in_ram(pstate) && ((mem_r32(pstate + 0x3Cu) & 0x1000u) != 0u);
    uint32_t cap = mem_r32(FLASHLIGHT_CAPACITY);
    if (cap == 0u) cap = 1200u;
    int bat = in_ram(inv) ? (int)(int16_t)mem_r16(inv + 0x44u) : 0;
    if (bat < 0) bat = 0;
    out->flashlight_pct = (int)((bat * 100u) / cap);
    if (out->flashlight_pct > 100) out->flashlight_pct = 100;

    uint32_t wcode = in_ram(pstate) ? mem_r32(pstate + 0x64u) : 0u;
    if (wcode < 48u || wcode > 55u)
        wcode = in_ram(pobj) ? (uint32_t)mem_r8(pobj + 0x170u) : 0u;
    if (wcode >= 48u && wcode <= 55u && inv_is_owned(inv, (uint16_t)wcode)) {
        int wi = (int)(wcode - 48u);
        out->active_weapon = (uint16_t)wcode;
        out->active_weapon_icon = k_weapons[wi].icon;
        out->active_weapon_tuk = k_weapons[wi].tuk;
        if (C4.hud_wpn_code == (uint16_t)wcode) {
            out->active_weapon_mag = C4.hud_wpn_mag;
            out->active_weapon_mag_pct = C4.hud_wpn_mag_pct;
            out->active_weapon_ammo = (C4.hud_wpn_reserve >= 0)
                ? C4.hud_wpn_reserve
                : inv_read_item(inv, k_weapons[wi].ammo_code);
        } else {
            out->active_weapon_mag = -1;
            out->active_weapon_mag_pct = false;
            out->active_weapon_ammo = inv_read_item(inv, k_weapons[wi].ammo_code);
        }
    }

    /* Count collected per-level keycards (codes 67..73) */
    int kc_cnt = 0;
    for (uint16_t kc = 67u; kc <= 73u; kc++) {
        if (item_code_owned(inv, kc)) kc_cnt++;
    }
    out->keycard_count = kc_cnt;

    /* Currently selected non-flashlight Quick-Item for top-right HUD pill (NEVER duplicates Flashlight!) */
    uint16_t item_codes[8];
    int item_count = build_item_wheel_codes(inv, item_codes);
    uint16_t qcode = 0u;
    if (item_code_owned(inv, C4.quick_item_code)) {
        qcode = C4.quick_item_code;
    } else if (item_code_owned(inv, C4.hud_item_code)) {
        qcode = C4.hud_item_code;
    } else if (item_count > 0) {
        qcode = item_codes[0];
    }
    if (qcode != 0u) {
        out->active_item = qcode;
        out->active_item_icon = ui_icon_for_item_code((int)qcode);
        out->active_item_tuk = item_tuk_index(qcode);
        if (C4.hud_item_code == qcode) {
            out->active_item_amt = C4.hud_item_amt;
            out->active_item_pct = C4.hud_item_pct;
        } else {
            bool is_pct = false;
            out->active_item_amt = scale_hud_amount(qcode, (int)inv_read_item(inv, qcode), &is_pct);
            out->active_item_pct = is_pct;
        }
    }

    out->wheel_mode = C4.wheel_mode;
    out->wheel_selected = C4.wheel_selected;
    if (out->wheel_mode != S4_WHEEL_NONE) {
        uint32_t vb = mem_r32(rg(0x800A86A8u));
        uint32_t age = (vb >= C4.wheel_open_vb) ? (vb - C4.wheel_open_vb) : 8u;
        float t = (age >= 8u) ? 1.0f : ((float)age / 8.0f);
        out->wheel_anim = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t); /* cubic ease-out */
    }

    if (out->wheel_mode == S4_WHEEL_WEAPON) {
        for (int i = 0; i < 8; i++) {
            out->slots[i].item_code = k_weapons[i].code;
            out->slots[i].tuk_idx = k_weapons[i].tuk;
            out->slots[i].icon_id = k_weapons[i].icon;
            bool owned = inv_is_owned(inv, k_weapons[i].code);
            int16_t ammo = inv_read_item(inv, k_weapons[i].ammo_code);
            out->slots[i].owned = owned;
            out->slots[i].active = (owned && out->active_weapon == k_weapons[i].code);
            out->slots[i].amount = ammo;
            if (owned) {
                int mag = inv_read_item(inv, k_weapons[i].code);
                out->slots[i].magazine = scale_hud_amount(k_weapons[i].code, mag, &out->slots[i].mag_pct);
            }
        }
    } else if (out->wheel_mode == S4_WHEEL_ITEM) {
        for (int i = 0; i < 8; i++) {
            uint16_t code = item_codes[i];
            if (code == 0u) continue;
            out->slots[i].item_code = code;
            out->slots[i].tuk_idx = item_tuk_index(code);
            out->slots[i].icon_id = ui_icon_for_item_code((int)code);
            out->slots[i].owned = true;
            out->slots[i].active = (out->active_item == code);
            bool is_pct = false;
            out->slots[i].amount = scale_hud_amount(code, (int)inv_read_item(inv, code), &is_pct);
        }
    }

    if (out->wheel_mode != S4_WHEEL_NONE) {
        if (out->wheel_selected < 0 || out->wheel_selected >= 8 ||
            !out->slots[out->wheel_selected].owned) {
            out->wheel_selected = -1;
        }
    }
}
