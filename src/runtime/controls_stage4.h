/*
 * Stage 4: Modern Controls, Split Interact/Reload, Dedicated Flashlight,
 * Stamina-Governed Sprint, Radial Weapon/Item Wheel & DualShock Rumble.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum Stage4WheelMode {
    S4_WHEEL_NONE = 0,
    S4_WHEEL_WEAPON = 1,
    S4_WHEEL_ITEM = 2
} Stage4WheelMode;

typedef struct Stage4SlotInfo {
    uint16_t item_code;      /* ALIEN.BIN code: 48..55 weapons, 64..78 items */
    uint16_t tuk_idx;        /* TEXTUK.TUK index for localized name */
    int icon_id;             /* UiIconId from ui_icons_atlas.h */
    bool owned;              /* currently present in PS1 inventory */
    bool active;             /* currently equipped / toggled on */
    int magazine;
    bool mag_pct;
    int amount;              /* ammo count or item quantity / battery % */
} Stage4SlotInfo;

typedef struct Stage4TrackerBlip {
    float nx; /* -1.0 .. +1.0 horizontal offset from player center */
    float ny; /* -1.0 .. +1.0 vertical offset from player center */
} Stage4TrackerBlip;

typedef struct Stage4Gauge {
    int left;
    int max;  /* zero while the guest has no gauge registered */
} Stage4Gauge;

#define STAGE4_ECG_SAMPLES 120

typedef struct Stage4HudState {
    bool in_gameplay;
    int sight, aim_x, aim_y;
    bool hud_visible;
    float hud_fade;          /* 0.0..1.0 authentic PS1 HUD fade/brightness from 0x8010C550 */
    float hud_tint_r;        /* 0.0..1.0 authentic PS1 stage/fade RGB tint */
    float hud_tint_g;
    float hud_tint_b;
    float health;            /* 0.0 .. 1.0 (player_obj+0x148 / 4096) */
    int health_pct;          /* 0 .. 100 */
    const float *ecg_samples; /* read-only ring, oldest sample at head */
    unsigned ecg_head;
    float ecg_impact;
    Stage4Gauge infection;
    Stage4Gauge oxygen;
    float stamina;           /* 0.0 .. 1.0 */
    bool exhausted;
    bool sprint_active;
    bool interact_available; /* mem_r16(0x800A88C4) != 0 */
    bool flashlight_owned;
    bool flashlight_on;
    int flashlight_pct;      /* 0..100 */
    uint16_t active_weapon;  /* 48..55, or 0 if unarmed */
    int active_weapon_icon;
    uint16_t active_weapon_tuk;
    int active_weapon_mag;   /* current magazine rounds (or 0..100 if mag_is_pct, -1 if none) */
    bool active_weapon_mag_pct;
    int active_weapon_ammo;  /* reserve ammo (-1 if infinite/none) */
    uint16_t active_item;    /* currently selected non-flashlight quick-item (64..80), or 0 if none */
    int active_item_icon;
    uint16_t active_item_tuk;
    int active_item_amt;     /* count or percentage */
    bool active_item_pct;
    int keycard_count;       /* total collected keycards (67..73) on current level */
    bool tracker_active;
    unsigned tracker_phase;  /* original animation frame, 0..7 */
    float tracker_slide;     /* 1 offscreen to 0 fully deployed */
    int tracker_blip_count;
    Stage4TrackerBlip tracker_blips[16];
    Stage4WheelMode wheel_mode;
    int wheel_selected;      /* 0..7, or -1 if no owned slot is selected */
    float wheel_anim;        /* 0.0 .. 1.0 ease-out open progress */
    Stage4SlotInfo slots[8];
} Stage4HudState;

extern bool g_modern_controls;
enum { DEFAULT_HD_CROSSHAIR = 4 }; /* Fine cross with a white centre dot */
extern int g_crosshair;
void stage4_aim(int x, int y);
extern bool g_modern_hud;    /* true = suppress old PS1 HUD & draw unified FATHER HD HUD */
extern bool g_trace_controls;
extern int g_rumble_pct;     /* 0..100 */

/* Per-vblank host input feed (called from main.c poll_input) */
void stage4_feed_input(bool interact_held, bool reload_held, bool flashlight_held,
                       int wheel_steps, int direct_weapon_slot,
                       bool weapon_wheel_held, bool item_wheel_held,
                       float wheel_dx, float wheel_dy, bool wheel_step_next,
                       bool wheel_confirm_held, bool quick_item_use_held, bool stick_selection);

/* True when live gameplay HUD is active (false in Main Menu, Pause, Cutscenes, Demo) */
bool stage4_is_gameplay_live(void);
void stage4_display_tick(void);
bool stage4_hide_native_hud(void);

/* Guest hooks called from native.c */
void stage4_on_cmd_block(void);                      /* after ALIEN_80032530__orig */
bool stage4_sprint_allow(uint32_t obj, bool want_sprint, bool moving, int frame_step);
void stage4_on_player_update(void *cpu_ptr, uint32_t player_obj); /* inside ALIEN_8005ECBC */
void stage4_weapon_update_enter(uint32_t *saved_cur, uint32_t *saved_prev, uint16_t *saved_int);
void stage4_weapon_update_exit(uint32_t saved_cur, uint32_t saved_prev, uint16_t saved_int);
void stage4_mark_hud_frame(uint32_t wpn_list_ptr, uint32_t itm_list_ptr); /* inside ALIEN_80033A9C */
void stage4_mark_tracker_frame(unsigned phase, const Stage4TrackerBlip *blips, int nblips); /* inside ALIEN_800343FC */

/* Snapshot live HUD / Radial Wheel state from PS1 RAM for hd_text.c */
void stage4_snapshot_hud(Stage4HudState *out);

/* Reset runtime state (e.g. on savestate load or new game) */
void stage4_reset(void);

#ifdef __cplusplus
}
#endif
