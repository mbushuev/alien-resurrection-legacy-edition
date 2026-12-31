#include "settings.h"
#include "identity.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../runtime/controls_stage4.h"
#include "../runtime/psx.h"

const ActionInfo g_actions[ACT_COUNT] = {
    [ACT_MOVE_UP] = {"move_forward", "Move forward", "Left stick up", true},
    [ACT_MOVE_DOWN] = {"move_back", "Move back", "Left stick down", true},
    [ACT_MOVE_LEFT] = {"strafe_left", "Strafe left", "Left stick left", true},
    [ACT_MOVE_RIGHT] = {"strafe_right", "Strafe right", "Left stick right", true},
    [ACT_LOOK_UP] = {"look_up", "Look up", "Right stick up", true},
    [ACT_LOOK_DOWN] = {"look_down", "Look down", "Right stick down", true},
    [ACT_LOOK_LEFT] = {"turn_left", "Turn left", "Right stick left", true},
    [ACT_LOOK_RIGHT] = {"turn_right", "Turn right", "Right stick right", true},
    [ACT_DPAD_UP] = {"dpad_up", "Menu up", "D-pad up", false},
    [ACT_DPAD_DOWN] = {"dpad_down", "Menu down", "D-pad down", false},
    [ACT_DPAD_LEFT] = {"dpad_left", "Menu left", "D-pad left", false},
    [ACT_DPAD_RIGHT] = {"dpad_right", "Menu right", "D-pad right", false},
    [ACT_CROSS] = {"cross", "Accept / crouch", "Cross", false},
    [ACT_CIRCLE] = {"circle", "Use", "Circle", false},
    [ACT_SQUARE] = {"square", "Previous item", "Square", false},
    [ACT_TRIANGLE] = {"triangle", "Back / next item", "Triangle", false},
    [ACT_L1] = {"l1", "Next weapon", "L1", false},
    [ACT_L2] = {"l2", "Previous weapon", "L2", false},
    [ACT_R1] = {"r1", "Fire", "R1", false},
    [ACT_R2] = {"r2", "Action", "R2", false},
    [ACT_L3] = {"l3", "Centre view", "L3", false},
    [ACT_R3] = {"r3", "Quick turn", "R3", false},
    [ACT_START] = {"start", "Pause", "Start", false},
    [ACT_SELECT] = {"select", "Look hold", "Select", false},
    [ACT_SPRINT] = {"sprint", "Sprint", "", false},
    [ACT_FAST_FORWARD] = {"fast_forward", "Fast forward", "", false},
    [ACT_QUICK_SAVE] = {"quick_save", "Quick save", "", false},
    [ACT_QUICK_LOAD] = {"quick_load", "Quick load", "", false},
    [ACT_MAP] = {"map", "Map", "", false},
    /* Bindings only. No synthetic PS1 presses until the control module. */
    [ACT_INTERACT] = {"interact", "Interact", "", false},
    [ACT_RELOAD] = {"reload", "Reload", "", false},
    [ACT_FLASHLIGHT] = {"flashlight", "Flashlight", "", false},
    [ACT_WEAPON_WHEEL] = {"weapon_wheel", "Weapon wheel", "", false},
    [ACT_ITEM_WHEEL] = {"item_wheel", "Item wheel", "", false},
    [ACT_USE_ITEM] = {"use_item", "Use selected item", "", false},
    [ACT_OVERLAY] = {"overlay", "Reborn menu", "", false},
};

static const uint16_t g_act_button[ACT_COUNT] = {
    [ACT_DPAD_UP] = PAD_UP, [ACT_DPAD_DOWN] = PAD_DOWN,
    [ACT_DPAD_LEFT] = PAD_LEFT, [ACT_DPAD_RIGHT] = PAD_RIGHT,
    [ACT_CROSS] = PAD_CROSS, [ACT_CIRCLE] = PAD_CIRCLE,
    [ACT_SQUARE] = PAD_SQUARE, [ACT_TRIANGLE] = PAD_TRIANGLE,
    [ACT_L1] = PAD_L1, [ACT_L2] = PAD_L2, [ACT_R1] = PAD_R1, [ACT_R2] = PAD_R2,
    [ACT_L3] = PAD_L3, [ACT_R3] = PAD_R3,
    [ACT_START] = PAD_START, [ACT_SELECT] = PAD_SELECT,
};

/* ------------------------------------------------------------------ */
/* defaults                                                            */

void settings_default_bindings(Settings *s) {
    static const struct { Action a; int k0, k1, pad; } d[] = {
        {ACT_MOVE_UP, SDL_SCANCODE_W, 0, -1},
        {ACT_MOVE_DOWN, SDL_SCANCODE_S, 0, -1},
        {ACT_MOVE_LEFT, SDL_SCANCODE_A, 0, -1},
        {ACT_MOVE_RIGHT, SDL_SCANCODE_D, 0, -1},
        {ACT_LOOK_UP, 0, 0, -1},
        {ACT_LOOK_DOWN, 0, 0, -1},
        {ACT_LOOK_LEFT, 0, 0, -1},
        {ACT_LOOK_RIGHT, 0, 0, -1},
        {ACT_DPAD_UP, SDL_SCANCODE_UP, 0, SDL_GAMEPAD_BUTTON_DPAD_UP},
        {ACT_DPAD_DOWN, SDL_SCANCODE_DOWN, 0, SDL_GAMEPAD_BUTTON_DPAD_DOWN},
        {ACT_DPAD_LEFT, SDL_SCANCODE_LEFT, 0, SDL_GAMEPAD_BUTTON_DPAD_LEFT},
        {ACT_DPAD_RIGHT, SDL_SCANCODE_RIGHT, 0, SDL_GAMEPAD_BUTTON_DPAD_RIGHT},
        {ACT_CROSS, SDL_SCANCODE_SPACE, SDL_SCANCODE_C, SDL_GAMEPAD_BUTTON_SOUTH},
        {ACT_CIRCLE, SDL_SCANCODE_E, 0, SDL_GAMEPAD_BUTTON_EAST},
        {ACT_SQUARE, SDL_SCANCODE_Z, 0, SDL_GAMEPAD_BUTTON_WEST},
        {ACT_TRIANGLE, SDL_SCANCODE_X, SDL_SCANCODE_BACKSPACE, SDL_GAMEPAD_BUTTON_NORTH},
        {ACT_L1, SDL_SCANCODE_R, 0, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER},
        {ACT_L2, SDL_SCANCODE_Q, 0, PAD_TRIGGER_L},
        {ACT_R1, SDL_SCANCODE_LCTRL, BIND_MOUSE + SDL_BUTTON_LEFT, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER},
        {ACT_R2, SDL_SCANCODE_F, BIND_MOUSE + SDL_BUTTON_RIGHT, PAD_TRIGGER_R},
        {ACT_L3, SDL_SCANCODE_V, 0, SDL_GAMEPAD_BUTTON_LEFT_STICK},
        {ACT_R3, SDL_SCANCODE_B, BIND_MOUSE + SDL_BUTTON_MIDDLE, SDL_GAMEPAD_BUTTON_RIGHT_STICK},
        {ACT_START, SDL_SCANCODE_ESCAPE, 0, SDL_GAMEPAD_BUTTON_START},
        {ACT_SELECT, SDL_SCANCODE_TAB, 0, SDL_GAMEPAD_BUTTON_BACK},
        {ACT_SPRINT, SDL_SCANCODE_LSHIFT, SDL_SCANCODE_RSHIFT, -1},
        {ACT_FAST_FORWARD, SDL_SCANCODE_GRAVE, 0, -1},
        {ACT_QUICK_SAVE, SDL_SCANCODE_F5, 0, -1},
        {ACT_QUICK_LOAD, SDL_SCANCODE_F9, 0, -1},
        {ACT_MAP, SDL_SCANCODE_M, 0, -1},
        {ACT_INTERACT, 0, 0, -1},
        {ACT_RELOAD, 0, 0, -1},
        {ACT_FLASHLIGHT, 0, 0, -1},
        {ACT_WEAPON_WHEEL, 0, 0, -1},
        {ACT_ITEM_WHEEL, 0, 0, -1},
        {ACT_USE_ITEM, 0, 0, -1},
        {ACT_OVERLAY, 0, 0, -1},
    };
    for (size_t i = 0; i < sizeof d / sizeof d[0]; i++) {
        s->key[d[i].a][0] = d[i].k0;
        s->key[d[i].a][1] = d[i].k1;
        s->pad[d[i].a] = d[i].pad;
    }
    for (int a = 0; a < ACT_COUNT; ++a) s->modern_pad[a] = -1;
    s->modern_pad[ACT_INTERACT] = SDL_GAMEPAD_BUTTON_SOUTH;
    s->modern_pad[ACT_CROSS] = SDL_GAMEPAD_BUTTON_EAST;
    s->modern_pad[ACT_RELOAD] = SDL_GAMEPAD_BUTTON_WEST;
    s->modern_pad[ACT_L1] = SDL_GAMEPAD_BUTTON_NORTH;
    s->modern_pad[ACT_R1] = PAD_TRIGGER_R;
    s->modern_pad[ACT_FLASHLIGHT] = PAD_TRIGGER_L;
    s->modern_pad[ACT_WEAPON_WHEEL] = SDL_GAMEPAD_BUTTON_LEFT_SHOULDER;
    s->modern_pad[ACT_ITEM_WHEEL] = SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER;
    s->modern_pad[ACT_SPRINT] = SDL_GAMEPAD_BUTTON_LEFT_STICK;
    s->modern_pad[ACT_R3] = SDL_GAMEPAD_BUTTON_RIGHT_STICK;
    s->modern_pad[ACT_USE_ITEM] = SDL_GAMEPAD_BUTTON_DPAD_UP;
    s->modern_pad[ACT_SQUARE] = SDL_GAMEPAD_BUTTON_DPAD_LEFT;
    s->modern_pad[ACT_TRIANGLE] = SDL_GAMEPAD_BUTTON_DPAD_RIGHT;
    s->modern_pad[ACT_L2] = SDL_GAMEPAD_BUTTON_DPAD_DOWN;
    s->modern_pad[ACT_START] = SDL_GAMEPAD_BUTTON_START;
    s->modern_pad[ACT_OVERLAY] = SDL_GAMEPAD_BUTTON_BACK;
}

static bool on_deck(void) {
#ifdef __linux__
    const char *deck = getenv("SteamDeck");
    if (deck && !strcmp(deck, "1")) return true;
    FILE *f = fopen("/sys/class/dmi/id/product_name", "r");
    if (!f) return false;
    char model[32] = {0};
    bool found = fgets(model, sizeof model, f) &&
                 (!strncmp(model, "Galileo", 7) || !strncmp(model, "Jupiter", 7));
    fclose(f);
    return found;
#else
    return false;
#endif
}

const EnemyGroupInfo g_enemy_groups[DMG_GROUP_COUNT] = {
    [DMG_ALIENS] = {"alien_warriors", "Alien warriors",
                    "Claws and bites of the adult aliens."},
    [DMG_FACEHUGGERS] = {"facehuggers", "Facehuggers", "Facehugger attacks."},
    [DMG_CHESTBURSTERS] = {"chestbursters", "Chestbursters", "Chestburster attacks."},
    [DMG_QUEEN] = {"queen", "Queen", "The alien queen."},
    [DMG_NEWBORN] = {"newborn", "Newborn", "The Newborn."},
    [DMG_MARINES] = {"marines", "Marines and soldiers",
                     "Gunfire and attacks from marines and other human enemies."},
    [DMG_SENTRY_TANK] = {"sentry_tank", "Sentry tank", "The sentry tank."},
    [DMG_ACID] = {"acid_blood", "Acid blood",
                  "Acid that sprays from aliens when they are hit close to you."},
};

const struct StickCurve g_stick_curves[STICK_CURVES] = {
    {"Linear", "linear", 1.0f},
    {"Smooth", "smooth", 1.5f},
    {"Precise", "precise", 2.2f},
};

void settings_defaults(Settings *s) {
    memset(s, 0, sizeof *s);
    s->skip_intro = false;
    s->widescreen = false;
    /* Remember this ratio only for players who enable widescreen. */
    s->aspect_w = 16, s->aspect_h = 9;
    s->internal_scale = 1;
    s->view_distance = 100;
    s->pgxp = false;
    s->pgxp_world = true;
    s->pgxp_tolerance = 2.0f;
    s->hd_textures = false;
    s->vsync = true;
    s->color = display_defaults();
    snprintf(s->gpu_driver, sizeof s->gpu_driver, "auto");
    s->smooth = false;
    s->extra_ammo = false;
    s->automap = false;
    s->limit_flashes = false;
    s->sprint = false;
    s->sprint_pct = 190;
    s->infinite_flashlight = false;
    s->quick_save = false;
    s->cpu_pct = 100;
    s->enemy_damage_pct = 100;
    for (int g = 0; g < DMG_GROUP_COUNT; g++)
        s->enemy_damage_group_pct[g] = 100;
    s->mouse_look = false;
    s->mouse_sens = 6.0f;
    s->stick_direct = false;
    s->stick_speed = 150;
    s->stick_dead_zone = 10;
    s->stick_curve = 1;
    s->hd_text = false;
    snprintf(s->loc_lang, sizeof s->loc_lang, "en");
    s->crosshair = DEFAULT_HD_CROSSHAIR;
    s->prompt_style = on_deck() ? 1 : 0;
    s->use_modern_pad = true;
    s->modern_controls = false;
    s->audio_mode = 0;
    s->modern_hud = false;
    s->modern_lighting = false;
    s->contrast_lighting = true;
    s->reflections = true;
    s->traced_reflections = true;
    s->color_grading = true;
    s->ray_tracing = true;
    s->path_tracing = false;
    s->dynamic_shadows = true;
    s->path_shadows = true;
    s->lens_flares = true;
    s->effects = reborn_effects(true);
    settings_default_bindings(s);
}

/* Modes are derived from effective values, so a custom configuration
 * cannot claim to be the clean control just by changing a name. */
void settings_gate_extras(Settings *s) {
    if (s->legacy_60) s->cpu_pct = 100;
    if (s->extras) return;
    s->extra_ammo = s->limit_flashes = s->sprint = false;
    s->automap = s->infinite_flashlight = false;
    s->enemy_damage_pct = s->cpu_pct = 100;
    for (int i = 0; i < DMG_GROUP_COUNT; i++) s->enemy_damage_group_pct[i] = 100;
}

void settings_preset(Settings *s, int preset) {
    if (preset != PRESET_VANILLA && preset != PRESET_LEGACY) return;
    s->legacy_60 = preset == PRESET_LEGACY;
    s->legacy_balance = false;
    s->extras = false;
    settings_gate_extras(s);
    s->skip_intro = s->hd_textures = s->smooth = false;
    s->stick_direct = preset == PRESET_LEGACY;
    s->widescreen = s->mouse_look = s->quick_save = preset == PRESET_LEGACY;
    if (s->widescreen) {
        s->aspect_w = 16;
        s->aspect_h = 9;
    }
    s->fov = 0;
    s->view_distance = 100;
    s->pgxp_tolerance = 2.0f;
    s->pgxp = s->pgxp_cpu = s->pgxp_cull = preset == PRESET_LEGACY;
    s->pgxp_cache = s->pgxp_depth = false;
    s->pgxp_world = true;
    s->internal_scale = preset == PRESET_LEGACY ? 2 : 1;
    s->hd_text = (preset == PRESET_LEGACY);
    s->modern_controls = (preset == PRESET_LEGACY);
    s->audio_mode = (preset == PRESET_LEGACY);
    s->modern_hud = (preset == PRESET_LEGACY);
    s->modern_lighting = (preset == PRESET_LEGACY);
    s->effects = reborn_effects(preset == PRESET_LEGACY);
    s->contrast_lighting = true;
    s->reflections = true;
    s->traced_reflections = true;
    s->color_grading = true;
    s->ray_tracing = true;
    s->path_tracing = preset == PRESET_LEGACY;
    s->dynamic_shadows = true;
    s->path_shadows = true;
    s->lens_flares = true;
    if (!s->loc_lang[0]) snprintf(s->loc_lang, sizeof s->loc_lang, "en");
    memset(&s->video, 0, sizeof s->video);
    if (preset == PRESET_LEGACY) {
        s->video.true_color = true;
        s->video.texture_cache = s->video.mipmaps = true;
        s->video.scaler = SCALE_LINEAR;
        s->video.fmv_scaler = SCALE_LANCZOS;
        s->video.texture_filter = TEX_LINEAR;
    }
}

int settings_profile(const Settings *s) {
    if (s->extras || s->skip_intro || s->hd_textures || s->smooth ||
        s->fov || s->view_distance != 100 || s->stick_direct != s->modern_controls ||
        s->pgxp_depth || (s->pgxp_cpu && !s->pgxp_world) || s->pgxp_cache || s->pgxp_tolerance != 2.0f) return PRESET_CUSTOM;
    int preset = s->pgxp ? PRESET_LEGACY : PRESET_VANILLA;
    Settings expected = {0};
    settings_preset(&expected, preset);
    if (s->widescreen != expected.widescreen || s->mouse_look != expected.mouse_look ||
        s->quick_save != expected.quick_save ||
        (s->widescreen && (s->aspect_w != 16 || s->aspect_h != 9)) ||
        s->legacy_60 != expected.legacy_60 || s->legacy_balance ||
        s->hd_text != expected.hd_text || s->modern_controls != expected.modern_controls ||
        (s->modern_lighting && !same_effects(s->effects,expected.effects)) ||
        (s->modern_lighting && (!s->dynamic_shadows || !s->contrast_lighting || !s->lens_flares ||
                                !s->reflections || !s->traced_reflections || !s->color_grading || !s->ray_tracing || !s->path_tracing || !s->path_shadows)) ||
        s->modern_hud != expected.modern_hud || s->modern_lighting != expected.modern_lighting ||
        s->internal_scale != expected.internal_scale || s->pgxp_cpu != expected.pgxp_cpu ||
        s->pgxp_cull != expected.pgxp_cull || memcmp(&s->video,&expected.video,sizeof s->video))
        return PRESET_CUSTOM;
    return preset;
}

const char *const scaler_names[] = {"nearest","bilinear","bicubic","lanczos",NULL};
const char *const texture_names[] = {"nearest","bilinear","mmpx2","mmpx4","jinc2",NULL};
const char *const downsample_names[] = {"off","box","lanczos",NULL};

int video_option(const char *value, const char *const *names) {
    for (int i = 0; names[i]; i++)
        if (!SDL_strcasecmp(value,names[i])) return i;
    return -1;
}

int video_samples(int n, bool aniso) {
    return n == 2 || n == 4 || n == 8 || (aniso && n == 16) ? n : 0;
}

double settings_fov_original(const Settings *s, bool software) {
    double k = 1.0;
    if (s->widescreen && !software && s->aspect_w > 0 && s->aspect_h > 0) {
        double aspect = (double)s->aspect_w / s->aspect_h;
        if (aspect > 4.0 / 3.0 + 0.01)
            k = (4.0 / 3.0) / aspect;
    }
    return fov_original_deg(k);
}

const char *settings_path(void) {
    static char path[1100];
    if (!path[0])
        snprintf(path, sizeof path, "%s/config.ini", platform_data_dir());
    return path;
}

/* ------------------------------------------------------------------ */
/* binding names                                                       */

static const char *const g_mouse_names[] = {"", "Mouse Left", "Mouse Middle",
                                            "Mouse Right", "Mouse X1", "Mouse X2"};

const char *bind_key_name(int code, char *buf, size_t n) {
    if (code == BIND_WHEEL_UP || code == BIND_WHEEL_DOWN)
        snprintf(buf, n, "%s", code == BIND_WHEEL_UP ? "Wheel Up" : "Wheel Down");
    else if (code >= BIND_MOUSE && code <= BIND_MOUSE + 5)
        snprintf(buf, n, "%s", g_mouse_names[code - BIND_MOUSE]);
    else if (code > 0 && code < SDL_SCANCODE_COUNT && *SDL_GetScancodeName((SDL_Scancode)code))
        snprintf(buf, n, "%s", SDL_GetScancodeName((SDL_Scancode)code));
    else
        snprintf(buf, n, "%s", "");
    return buf;
}

static int key_from_name(const char *name) {
    if (!SDL_strcasecmp(name,"Wheel Up")) return BIND_WHEEL_UP;
    if (!SDL_strcasecmp(name,"Wheel Down")) return BIND_WHEEL_DOWN;
    for (int i = 1; i <= 5; i++)
        if (!SDL_strcasecmp(name, g_mouse_names[i]))
            return BIND_MOUSE + i;
    if (!*name || !SDL_strcasecmp(name, "none"))
        return 0;
    SDL_Scancode sc = SDL_GetScancodeFromName(name);
    if (sc != SDL_SCANCODE_UNKNOWN)
        return (int)sc;
    /* names written by SDL_GetScancodeName can be platform-specific
     * ("Left Option" on macOS) and not accepted by the reverse lookup */
    for (int i = 1; i < SDL_SCANCODE_COUNT; i++) {
        const char *n = SDL_GetScancodeName((SDL_Scancode)i);
        if (*n && !SDL_strcasecmp(n, name))
            return i;
    }
    static const struct { const char *from, *to; } alias[] = {
        {"Left Option", "Left Alt"}, {"Right Option", "Right Alt"},
        {"Left Command", "Left GUI"}, {"Right Command", "Right GUI"},
    };
    for (size_t i = 0; i < sizeof alias / sizeof alias[0]; i++)
        if (!SDL_strcasecmp(name, alias[i].from))
            return (int)SDL_GetScancodeFromName(alias[i].to);
    return 0;
}

const char *bind_pad_name(int code, SDL_GamepadType type, char *buf, size_t n) {
    bool ps = type == SDL_GAMEPAD_TYPE_PS3 || type == SDL_GAMEPAD_TYPE_PS4 ||
              type == SDL_GAMEPAD_TYPE_PS5;
    const char *s = "";
    switch (code) {
    case PAD_TRIGGER_L: s = ps ? "L2" : "LT"; break;
    case PAD_TRIGGER_R: s = ps ? "R2" : "RT"; break;
    case SDL_GAMEPAD_BUTTON_SOUTH:
    case SDL_GAMEPAD_BUTTON_EAST:
    case SDL_GAMEPAD_BUTTON_WEST:
    case SDL_GAMEPAD_BUTTON_NORTH: {
        if (type == SDL_GAMEPAD_TYPE_UNKNOWN || type == SDL_GAMEPAD_TYPE_STANDARD)
            type = SDL_GAMEPAD_TYPE_XBOXONE;
        static const char *const lbl[] = {"?", "A", "B", "X", "Y",
                                          "Cross", "Circle", "Square", "Triangle"};
        SDL_GamepadButtonLabel l = SDL_GetGamepadButtonLabelForType(type, (SDL_GamepadButton)code);
        s = (int)l >= 0 && (size_t)l < sizeof lbl / sizeof lbl[0] ? lbl[l] : "?";
        break;
    }
    case SDL_GAMEPAD_BUTTON_BACK: s = ps ? "Select / Share" : "View"; break;
    case SDL_GAMEPAD_BUTTON_GUIDE: s = "Home"; break;
    case SDL_GAMEPAD_BUTTON_START: s = ps ? "Start / Options" : "Menu"; break;
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: s = ps ? "L3" : "Left stick click"; break;
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: s = ps ? "R3" : "Right stick click"; break;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: s = ps ? "L1" : "LB"; break;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: s = ps ? "R1" : "RB"; break;
    case SDL_GAMEPAD_BUTTON_DPAD_UP: s = "D-pad up"; break;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: s = "D-pad down"; break;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: s = "D-pad left"; break;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: s = "D-pad right"; break;
    case SDL_GAMEPAD_BUTTON_MISC1: s = "Misc"; break;
    case SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1: s = "Paddle R1"; break;
    case SDL_GAMEPAD_BUTTON_LEFT_PADDLE1: s = "Paddle L1"; break;
    case SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2: s = "Paddle R2"; break;
    case SDL_GAMEPAD_BUTTON_LEFT_PADDLE2: s = "Paddle L2"; break;
    case SDL_GAMEPAD_BUTTON_TOUCHPAD: s = "Touchpad"; break;
    default: break;
    }
    snprintf(buf, n, "%s", s);
    return buf;
}

const char *action_label(const Settings *s, Action action, int column, SDL_GamepadType pad,
                         char *buf, size_t size) {
    if (column >= 0 && column < KEY_SLOTS)
        return bind_key_name(s->key[action][column], buf, size);
    if (modern_pad_active(s) && action >= ACT_DPAD_UP && action <= ACT_DPAD_RIGHT)
        return bind_pad_name(SDL_GAMEPAD_BUTTON_DPAD_UP + (int)(action - ACT_DPAD_UP), pad, buf, size);
    if (g_actions[action].stick) return action < ACT_LOOK_UP ? "Left stick" : "Right stick";
    return bind_pad_name((modern_pad_active(s) ? s->modern_pad : s->pad)[action], pad, buf, size);
}

static const char *pad_id(int code) {
    if (code == PAD_TRIGGER_L) return "lefttrigger";
    if (code == PAD_TRIGGER_R) return "righttrigger";
    if (code >= 0 && code < SDL_GAMEPAD_BUTTON_COUNT) {
        const char *s = SDL_GetGamepadStringForButton((SDL_GamepadButton)code);
        if (s)
            return s;
    }
    return "none";
}

static int pad_from_id(const char *s) {
    if (!SDL_strcasecmp(s, "lefttrigger")) return PAD_TRIGGER_L;
    if (!SDL_strcasecmp(s, "righttrigger")) return PAD_TRIGGER_R;
    SDL_GamepadButton b = SDL_GetGamepadButtonFromString(s);
    return b == SDL_GAMEPAD_BUTTON_INVALID ? -1 : (int)b;
}

/* ------------------------------------------------------------------ */
/* config.ini                                                          */

static bool parse_bool(const char *v) {
    return !SDL_strcasecmp(v, "true") || !SDL_strcasecmp(v, "on") ||
           !SDL_strcasecmp(v, "yes") || !strcmp(v, "1");
}

static bool *effect_toggle(RebornEffects *e, const char *key) {
    if (!strcmp(key,"volumetric_fog")) return &e->volumetric_fog;
    if (!strcmp(key,"contact_shadows")) return &e->contact_shadows;
    if (!strcmp(key,"particle_lighting")) return &e->particle_lighting;
    if (!strcmp(key,"water_effects")) return &e->water_effects;
    if (!strcmp(key,"enhanced_materials")) return &e->enhanced_materials;
    if (!strcmp(key,"recessed_grilles")) return &e->recessed_grilles;
    return NULL;
}

bool settings_effect(Settings *s, const char *override_value) {
    char key[32];
    const char *eq = strchr(override_value, '=');
    if (!eq || eq[1] < '0' || eq[1] > '2' || eq[2]) return false;
    size_t len = (size_t)(eq - override_value);
    if (!len || len >= sizeof key) return false;
    memcpy(key, override_value, len);
    key[len] = 0;
    int value = eq[1] - '0';
    if (!strcmp(key,"volumetric_lighting")) s->effects.volumetric_lighting = value;
    else {
        bool *flag = effect_toggle(&s->effects, key);
        if (!flag || value > 1) return false;
        *flag = value != 0;
    }
    return true;
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void trim(char *s) {
    size_t n = strlen(s);
    while (n && isspace((unsigned char)s[n - 1]))
        s[--n] = 0;
    size_t i = 0;
    while (s[i] && isspace((unsigned char)s[i]))
        i++;
    memmove(s, s + i, strlen(s + i) + 1);
}

static int action_by_id(const char *id) {
    for (int a = 0; a < ACT_COUNT; a++)
        if (!strcmp(g_actions[a].id, id))
            return a;
    return -1;
}

bool settings_load(Settings *s, const char *path) {
    FILE *f = fopen(path, "r");
    if (!f)
        return false;
    bool audio_set = false, traced_set = false, layout_set = false;
    char line[1300], sect[32] = "";
    while (fgets(line, sizeof line, f)) {
        trim(line);
        if (!line[0] || line[0] == '#' || line[0] == ';')
            continue;
        if (line[0] == '[') {
            char *e = strchr(line, ']');
            if (e)
                *e = 0;
            SDL_strlcpy(sect, line + 1, sizeof sect);
            continue;
        }
        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = 0;
        char *k = line, *v = eq + 1;
        trim(k);
        trim(v);
        if (!strcmp(sect, "game")) {
            if (!strcmp(k, "disc")) snprintf(s->disc, sizeof s->disc, "%s", v);
            else if (!strcmp(k, "skip_intro")) s->skip_intro = parse_bool(v);
            else if (!strcmp(k, "language"))
                snprintf(s->language, sizeof s->language, "%s",
                         region_language_code(v) >= 0 ? v : "");
        } else if (!strcmp(sect, "video")) {
            if (!strcmp(k, "widescreen")) s->widescreen = parse_bool(v);
            else if (!strcmp(k, "aspect")) {
                int w, h;
                if (sscanf(v, "%d:%d", &w, &h) == 2 && w > 0 && h > 0)
                    s->aspect_w = w, s->aspect_h = h;
            } else if (!strcmp(k, "internal_scale")) s->internal_scale = clampi(atoi(v), 1, 8);
            else if (!strcmp(k, "pgxp")) s->pgxp = parse_bool(v);
            else if (!strcmp(k, "pgxp_cpu")) s->pgxp_cpu = parse_bool(v);
            else if (!strcmp(k, "pgxp_cull")) s->pgxp_cull = parse_bool(v);
            else if (!strcmp(k, "pgxp_cache")) s->pgxp_cache = parse_bool(v);
            else if (!strcmp(k, "pgxp_world")) s->pgxp_world = parse_bool(v);
            else if (!strcmp(k, "pgxp_depth")) s->pgxp_depth = parse_bool(v);
            else if (!strcmp(k, "pgxp_tolerance")) {
                double d = atof(v);
                if (d >= 0 && d <= 16) s->pgxp_tolerance = (float)d;
            }
            else if (!strcmp(k, "msaa")) s->video.msaa = video_samples(atoi(v),false);
            else if (!strcmp(k, "anisotropy")) s->video.anisotropy = video_samples(atoi(v),true);
            else if (!strcmp(k, "true_color")) s->video.true_color = parse_bool(v);
            else if (!strcmp(k, "dithering")) s->video.dithering = parse_bool(v);
            else if (!strcmp(k, "mipmaps")) s->video.mipmaps = parse_bool(v);
            else if (!strcmp(k, "texture_cache")) s->video.texture_cache = parse_bool(v);
            else if (!strcmp(k, "texture_filter")) s->video.texture_filter = clampi(video_option(v,texture_names),0,TEX_JINC);
            else if (!strcmp(k, "scaler")) s->video.scaler = clampi(video_option(v,scaler_names),0,SCALE_LANCZOS);
            else if (!strcmp(k, "fmv_scaler")) s->video.fmv_scaler = clampi(video_option(v,scaler_names),0,SCALE_LANCZOS);
            else if (!strcmp(k, "downsample")) s->video.downsample = clampi(video_option(v,downsample_names),0,DOWN_LANCZOS);
            else if (!strcmp(k, "hd_textures")) s->hd_textures = parse_bool(v);
            else if (!strcmp(k, "output_mode")) s->color.mode = clampi(atoi(v), 0, 3);
            else if (!strcmp(k, "peak_nits")) s->color.peak = clampi(atoi(v), 300, 4000);
            else if (!strcmp(k, "paper_white")) s->color.paper = clampi(atoi(v), 80, 300);
            else if (!strcmp(k, "hud_nits")) s->color.hud = clampi(atoi(v), 40, 300);
            else if (!strcmp(k, "highlight_knee")) s->color.knee = clampi(atoi(v), 20, 90);
            else if (!strcmp(k, "near_black")) s->color.black = clampi(atoi(v), -20, 20);
            else if (!strcmp(k, "exposure_tenths")) s->color.exposure = clampi(atoi(v), -20, 20);
            else if (!strcmp(k, "vsync")) s->vsync = parse_bool(v);
            else if (!strcmp(k, "smooth")) s->smooth = parse_bool(v);
            else if (!strcmp(k, "fullscreen")) s->fullscreen = parse_bool(v);
            else if (!strcmp(k, "show_fps")) s->show_fps = parse_bool(v);
            else if (!strcmp(k, "fov")) s->fov = !strcmp(v, "original") ? 0 : clampi(atoi(v), 0, SETTINGS_FOV_MAX);
            else if (!strcmp(k, "view_distance"))
                s->view_distance = !strcmp(v, "original") ? 100 : clampi(atoi(v), 100, SETTINGS_VIEW_DISTANCE_MAX);
            else if (!strcmp(k, "rt_backend"))
                s->rt_software = !strcmp(v, "software");
            else if (!strcmp(k, "gpu_driver") &&
                     (!strcmp(v, "auto") || !strcmp(v, "vulkan") || !strcmp(v, "direct3d12")))
                snprintf(s->gpu_driver, sizeof s->gpu_driver, "%s", v);
        } else if (!strcmp(sect, "legacy")) {
            bool *effect = effect_toggle(&s->effects,k);
            if (!strcmp(k, "hd_text")) s->hd_text = parse_bool(v);
            else if (!strcmp(k, "loc_lang")) {
                if (!strcmp(v, "en") || !strcmp(v, "ru") || !strcmp(v, "de") ||
                    !strcmp(v, "fr") || !strcmp(v, "es") || !strcmp(v, "it"))
                    snprintf(s->loc_lang, sizeof s->loc_lang, "%s", v);
            } else if (!strcmp(k, "prompt_style")) {
                if (!SDL_strcasecmp(v, "xbox")) s->prompt_style = 1;
                else if (!SDL_strcasecmp(v, "ps") || !SDL_strcasecmp(v, "playstation") || !SDL_strcasecmp(v, "dualsense")) s->prompt_style = 2;
                else if (!SDL_strcasecmp(v, "switch")) s->prompt_style = 3;
                else s->prompt_style = 0;
            } else if (!strcmp(k, "modern_controls")) s->modern_controls = parse_bool(v);
            else if (!strcmp(k, "audio_mode")) {
                s->audio_mode = clampi(atoi(v),0,2);
                audio_set = true;
            }
            else if (!strcmp(k, "crosshair")) s->crosshair = clampi(atoi(v), 0, 5);
            else if (!strcmp(k, "modern_hud")) s->modern_hud = parse_bool(v);
            else if (!strcmp(k, "reflections")) s->reflections = parse_bool(v);
            else if (!strcmp(k, "traced_reflections")) {
                s->traced_reflections = parse_bool(v);
                traced_set = true;
            }
            else if (!strcmp(k, "color_grading")) s->color_grading = parse_bool(v);
            else if (!strcmp(k, "ray_tracing")) s->ray_tracing = parse_bool(v);
            else if (!strcmp(k, "path_tracing")) s->path_tracing = parse_bool(v);
            else if (!strcmp(k, "dynamic_shadows")) s->dynamic_shadows = parse_bool(v);
            else if (!strcmp(k, "path_shadows")) s->path_shadows = parse_bool(v);
            else if (!strcmp(k, "volumetric_lighting")) s->effects.volumetric_lighting = clampi(atoi(v),0,2);
            else if (effect) *effect = parse_bool(v);
            else if (!strcmp(k, "lens_flares")) s->lens_flares = parse_bool(v);
            else if (!strcmp(k, "contrast_lighting")) s->contrast_lighting = parse_bool(v);
            else if (!strcmp(k, "modern_lighting")) s->modern_lighting = parse_bool(v);
        } else if (!strcmp(sect, "gameplay") || !strcmp(sect, "extras")) {
            if (!strcmp(sect, "extras") && !strcmp(k,"enabled")) s->extras = parse_bool(v);
            else if (!strcmp(k, "legacy_60")) s->legacy_60 = parse_bool(v);
            else if (!strcmp(k, "legacy_balance")) s->legacy_balance = parse_bool(v);
            else if (!strcmp(k, "extra_ammo")) s->extra_ammo = parse_bool(v);
            else if (!strcmp(k, "limit_flashes")) s->limit_flashes = parse_bool(v);
            else if (!strcmp(k, "automap")) s->automap = parse_bool(v);
            else if (!strcmp(k, "sprint")) s->sprint = parse_bool(v);
            else if (!strcmp(k, "sprint_speed")) s->sprint_pct = clampi(atoi(v), 100, 300);
            else if (!strcmp(k, "infinite_flashlight")) s->infinite_flashlight = parse_bool(v);
            else if (!strcmp(k, "quick_save")) s->quick_save = parse_bool(v);
            else if (!strcmp(k, "cpu_speed")) s->cpu_pct = clampi(atoi(v), 50, 800);
        } else if (!strcmp(sect, "enemy_damage")) {
            int pct = clampi(atoi(v), 0, ENEMY_DAMAGE_MAX);
            if (!strcmp(k, "all"))
                s->enemy_damage_pct = pct;
            for (int g = 0; g < DMG_GROUP_COUNT; g++)
                if (!strcmp(k, g_enemy_groups[g].id))
                    s->enemy_damage_group_pct[g] = pct;
        } else if (!strcmp(sect, "mouse")) {
            if (!strcmp(k, "mouse_look")) s->mouse_look = parse_bool(v);
            else if (!strcmp(k, "sensitivity")) s->mouse_sens = (float)atof(v);
        } else if (!strcmp(sect, "camera")) {
            /* "responsive_stick" (camera only) from the first version */
            if (!strcmp(k, "responsive_sticks") || !strcmp(k, "responsive_stick"))
                s->stick_direct = parse_bool(v);
            else if (!strcmp(k, "modern_pad")) {
                s->use_modern_pad = parse_bool(v);
                layout_set = true;
            }
            else if (!strcmp(k, "invert_stick_y")) s->invert_stick_y = parse_bool(v);
            else if (!strcmp(k, "stick_speed")) s->stick_speed = clampi(atoi(v), 50, 300);
            else if (!strcmp(k, "stick_dead_zone")) s->stick_dead_zone = clampi(atoi(v), 0, 40);
            else if (!strcmp(k, "stick_curve")) {
                for (int i = 0; i < STICK_CURVES; i++)
                    if (!strcmp(v, g_stick_curves[i].id))
                        s->stick_curve = i;
            }
        } else if (!strcmp(sect, "keyboard")) {
            /* "action" = first slot, "action.2" = second slot; actions
             * not listed keep their default bindings */
            char *dot = strchr(k, '.');
            int slot = dot && dot[1] == '2' ? 1 : 0;
            if (dot)
                *dot = 0;
            int a = action_by_id(k);
            if (a >= 0)
                s->key[a][slot] = key_from_name(v);
        } else if (!strcmp(sect, "controller") || !strcmp(sect, "reborn_controller")) {
            int a = action_by_id(k);
            int *buttons = !strcmp(sect, "controller") ? s->pad : s->modern_pad;
            if (a >= 0 && !g_actions[a].stick)
                buttons[a] = pad_from_id(v);
        }
    }
    fclose(f);
    if (!layout_set) {
        Settings defaults = {0};
        settings_default_bindings(&defaults);
        // Keep custom legacy gamepad layouts opt-in. Upgrade stock profiles only.
        s->use_modern_pad = !memcmp(defaults.pad, s->pad, sizeof s->pad);
        if (s->modern_controls && s->use_modern_pad) {
            s->stick_direct = true;
            if (on_deck() && !s->prompt_style) s->prompt_style = 1;
        }
    }
    // Old profiles used one switch for both terms.
    if (!traced_set) s->traced_reflections = s->reflections;
    if (!audio_set) s->audio_mode = s->legacy_60 ? 1 : 0;
    if (s->mouse_sens < 0.5f) s->mouse_sens = 0.5f;
    if (s->mouse_sens > 30.0f) s->mouse_sens = 30.0f;
    return true;
}

bool settings_save(const Settings *s, const char *path) {
    FILE *f = fopen(path, "w");
    if (!f)
        return false;
    const char *tf[2] = {"false", "true"};
    fprintf(f, "# " ARLE_TITLE " settings (written by the launcher)\n\n");
    fprintf(f, "[game]\ndisc = %s\nskip_intro = %s\n", s->disc, tf[s->skip_intro]);
    fprintf(f, "# European disc: en, fr, de, it or es (ask = the game's language screen)\n");
    fprintf(f, "language = %s\n\n", s->language[0] ? s->language : "ask");
    char fov[16];
    if (s->fov > 0)
        snprintf(fov, sizeof fov, "%d", s->fov);
    else
        snprintf(fov, sizeof fov, "original");
    fprintf(f, "[video]\nwidescreen = %s\naspect = %d:%d\nfov = %s\nview_distance = %d\ninternal_scale = %d\n"
               "pgxp = %s\nhd_textures = %s\nvsync = %s\nsmooth = %s\nfullscreen = %s\nshow_fps = %s\n"
               "gpu_driver = %s\nrt_backend = %s\n",
            tf[s->widescreen], s->aspect_w, s->aspect_h, fov, s->view_distance, s->internal_scale,
            tf[s->pgxp], tf[s->hd_textures], tf[s->vsync], tf[s->smooth], tf[s->fullscreen], tf[s->show_fps],
            s->gpu_driver, s->rt_software ? "software" : "auto");
    fprintf(f, "output_mode = %d\npeak_nits = %d\npaper_white = %d\nhud_nits = %d\nhighlight_knee = %d\nnear_black = %d\nexposure_tenths = %d\n",
            s->color.mode, s->color.peak, s->color.paper, s->color.hud,
            s->color.knee, s->color.black, s->color.exposure);
    const VideoOptions *v = &s->video;
    fprintf(f, "pgxp_world = %s\n", tf[s->pgxp_world]);
    fprintf(f, "pgxp_cpu = %s\npgxp_cull = %s\npgxp_cache = %s\npgxp_depth = %s\npgxp_tolerance = %.3f\n",
            tf[s->pgxp_cpu], tf[s->pgxp_cull], tf[s->pgxp_cache], tf[s->pgxp_depth], (double)s->pgxp_tolerance);
    fprintf(f, "msaa = %d\ntrue_color = %s\ndithering = %s\ndownsample = %s\nscaler = %s\nfmv_scaler = %s\n",
            v->msaa, tf[v->true_color], tf[v->dithering], downsample_names[v->downsample],
            scaler_names[v->scaler], scaler_names[v->fmv_scaler]);
    fprintf(f, "texture_cache = %s\ntexture_filter = %s\nmipmaps = %s\nanisotropy = %d\n\n",
            tf[v->texture_cache], texture_names[v->texture_filter], tf[v->mipmaps], v->anisotropy);
    static const char *const prompt_names[] = {"pc", "xbox", "ps", "switch"};
    int ps = (s->prompt_style >= 0 && s->prompt_style < 4) ? s->prompt_style : 0;
    fprintf(f, "[legacy]\nhd_text = %s\nloc_lang = %s\nprompt_style = %s\n"
               "audio_mode = %d\nmodern_controls = %s\nmodern_hud = %s\ncrosshair = %d\nmodern_lighting = %s\ncontrast_lighting = %s\nlens_flares = %s\n"
               "reflections = %s\ntraced_reflections = %s\ncolor_grading = %s\nray_tracing = %s\npath_tracing = %s\ndynamic_shadows = %s\npath_shadows = %s\n",
            tf[s->hd_text], s->loc_lang[0] ? s->loc_lang : "en", prompt_names[ps],
            s->audio_mode, tf[s->modern_controls], tf[s->modern_hud], s->crosshair, tf[s->modern_lighting], tf[s->contrast_lighting], tf[s->lens_flares],
            tf[s->reflections], tf[s->traced_reflections], tf[s->color_grading], tf[s->ray_tracing], tf[s->path_tracing], tf[s->dynamic_shadows], tf[s->path_shadows]);
    const RebornEffects *e = &s->effects;
    fprintf(f, "volumetric_lighting = %d\nvolumetric_fog = %s\ncontact_shadows = %s\n"
               "particle_lighting = %s\nwater_effects = %s\nenhanced_materials = %s\nrecessed_grilles = %s\n\n",
            e->volumetric_lighting, tf[e->volumetric_fog], tf[e->contact_shadows],
            tf[e->particle_lighting], tf[e->water_effects], tf[e->enhanced_materials], tf[e->recessed_grilles]);
    fprintf(f, "[gameplay]\nquick_save = %s\nlegacy_60 = %s\nlegacy_balance = %s\n\n",
            tf[s->quick_save], tf[s->legacy_60], tf[s->legacy_balance]);
    fprintf(f, "# Noncanonical upstream modifiers can affect stability and balance.\n"
               "[extras]\nenabled = %s\n", tf[s->extras]);
    fprintf(f, "extra_ammo = %s\nlimit_flashes = %s\nautomap = %s\n",
            tf[s->extra_ammo], tf[s->limit_flashes], tf[s->automap]);
    fprintf(f, "sprint = %s\nsprint_speed = %d\ninfinite_flashlight = %s\n"
               "cpu_speed = %d\n\n",
            tf[s->sprint], s->sprint_pct, tf[s->infinite_flashlight],
            s->cpu_pct);
    fprintf(f, "# damage the player takes, percent of the original (all x group)\n"
               "[enemy_damage]\nall = %d\n", s->enemy_damage_pct);
    for (int g = 0; g < DMG_GROUP_COUNT; g++)
        fprintf(f, "%s = %d\n", g_enemy_groups[g].id, s->enemy_damage_group_pct[g]);
    fprintf(f, "\n");
    fprintf(f, "[mouse]\nmouse_look = %s\nsensitivity = %.2f\n\n", tf[s->mouse_look],
            (double)s->mouse_sens);
    fprintf(f, "[camera]\nresponsive_sticks = %s\nstick_speed = %d\nstick_dead_zone = %d\n"
               "stick_curve = %s\nmodern_pad = %s\ninvert_stick_y = %s\n\n",
            tf[s->stick_direct], s->stick_speed, s->stick_dead_zone,
            g_stick_curves[s->stick_curve].id, tf[s->use_modern_pad], tf[s->invert_stick_y]);
    fprintf(f, "[keyboard]\n");
    char name[64];
    for (int a = 0; a < ACT_COUNT; a++)
        for (int k = 0; k < KEY_SLOTS; k++) {
            const char *n = bind_key_name(s->key[a][k], name, sizeof name);
            fprintf(f, "%s%s = %s\n", g_actions[a].id, k ? ".2" : "", *n ? n : "none");
        }
    fprintf(f, "\n[controller]\n");
    for (int a = 0; a < ACT_COUNT; a++)
        if (!g_actions[a].stick)
            fprintf(f, "%s = %s\n", g_actions[a].id, pad_id(s->pad[a]));
    fprintf(f, "\n[reborn_controller]\n");
    for (int a = 0; a < ACT_COUNT; a++)
        if (!g_actions[a].stick)
            fprintf(f, "%s = %s\n", g_actions[a].id, pad_id(s->modern_pad[a]));
    fclose(f);
    return true;
}

/* ------------------------------------------------------------------ */
/* input                                                               */

static uint8_t axis8(int16_t v) {
    int a = (v + 32768) >> 8;
    return (uint8_t)(a < 0 ? 0 : (a > 255 ? 255 : a));
}

/* The native Steam Deck HID driver services its desktop-mode watchdog
 * synchronously during SDL_UpdateJoysticks. Keep the 7-8 ms USB exchange
 * off the frame thread. Never hold the publication lock during SDL calls. */
#ifdef __linux__
typedef struct {
    Sint16 axis[SDL_GAMEPAD_AXIS_COUNT];
    bool button[SDL_GAMEPAD_BUTTON_COUNT];
    bool touch;
    float x, y;
} DeckSample;

static struct {
    SDL_Thread *thread;
    SDL_Semaphore *stop;
    SDL_Gamepad *pad;
    SDL_JoystickID id;
    SDL_SpinLock lock;
    DeckSample latest, frame;
} deck;

static DeckSample deck_sample(SDL_Gamepad *pad) {
    DeckSample s = {0};
    for (int i = 0; i < SDL_GAMEPAD_AXIS_COUNT; ++i)
        s.axis[i] = SDL_GetGamepadAxis(pad, (SDL_GamepadAxis)i);
    for (int i = 0; i < SDL_GAMEPAD_BUTTON_COUNT; ++i)
        s.button[i] = SDL_GetGamepadButton(pad, (SDL_GamepadButton)i);
    if (SDL_GetNumGamepadTouchpads(pad) >= 2)
        SDL_GetGamepadTouchpadFinger(pad, 1, 0, &s.touch, &s.x, &s.y, NULL);
    return s;
}

static int SDLCALL deck_poll(void *data) {
    SDL_Gamepad *pad = data;
    do {
        SDL_UpdateJoysticks();
        DeckSample s = deck_sample(pad);
        SDL_LockSpinlock(&deck.lock);
        deck.latest = s;
        SDL_UnlockSpinlock(&deck.lock);
    } while (!SDL_WaitSemaphoreTimeout(deck.stop, 4));
    return 0;
}

void input_deck_stop(void) {
    if (!deck.stop) return;
    if (deck.thread) {
        SDL_SignalSemaphore(deck.stop);
        SDL_WaitThread(deck.thread, NULL);
    }
    SDL_DestroySemaphore(deck.stop);
    SDL_ResetHint(SDL_HINT_AUTO_UPDATE_JOYSTICKS);
    memset(&deck, 0, sizeof deck);
}

bool input_deck_start(SDL_Gamepad *pad) {
    static bool registered;
    if (!pad || deck.stop || SDL_GetGamepadVendor(pad) != 0x28de ||
        SDL_GetGamepadProduct(pad) != 0x1205 || SDL_GetHint(SDL_HINT_AUTO_UPDATE_JOYSTICKS))
        return false;
    if (!registered && atexit(input_deck_stop) != 0) return false;
    registered = true;
    deck.stop = SDL_CreateSemaphore(0);
    if (!deck.stop) return false;
    if (!SDL_SetHint(SDL_HINT_AUTO_UPDATE_JOYSTICKS, "0")) {
        SDL_DestroySemaphore(deck.stop);
        deck.stop = NULL;
        return false;
    }
    deck.pad = pad;
    deck.id = SDL_GetGamepadID(pad);
    deck.latest = deck.frame = deck_sample(pad);
    deck.thread = SDL_CreateThread(deck_poll, "Deck input", pad);
    if (!deck.thread) input_deck_stop();
    return deck.thread != NULL;
}

void input_deck_latch(void) {
    if (!deck.thread) return;
    SDL_LockSpinlock(&deck.lock);
    deck.frame = deck.latest;
    SDL_UnlockSpinlock(&deck.lock);
}
#endif

SDL_JoystickID input_pad_id(SDL_Gamepad *pad) {
#ifdef __linux__
    if (pad && pad == deck.pad) return deck.id;
#endif
    return pad ? SDL_GetGamepadID(pad) : 0;
}

static bool native_deck(SDL_Gamepad *pad) {
#ifdef __linux__
    if (pad == deck.pad) return true;
#endif
    return SDL_GetGamepadVendor(pad) == 0x28de && SDL_GetGamepadProduct(pad) == 0x1205;
}

static Sint16 pad_axis(SDL_Gamepad *pad, SDL_GamepadAxis axis) {
#ifdef __linux__
    if (pad && pad == deck.pad) return deck.frame.axis[axis];
#endif
    return SDL_GetGamepadAxis(pad, axis);
}

static bool pad_held(SDL_Gamepad *pad, int code) {
    if (!pad || code < 0)
        return false;
    if (code == PAD_TRIGGER_L)
        return pad_axis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 16000;
    if (code == PAD_TRIGGER_R)
        return pad_axis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 16000;
#ifdef __linux__
    if (pad == deck.pad) return code < SDL_GAMEPAD_BUTTON_COUNT && deck.frame.button[code];
#endif
    return code < SDL_GAMEPAD_BUTTON_COUNT && SDL_GetGamepadButton(pad, (SDL_GamepadButton)code);
}

bool input_pad_held(SDL_Gamepad *pad, int code) { return pad_held(pad, code); }

static unsigned wheel;
void input_wheel(float delta) {
    if (delta > 0) wheel |= 1;
    if (delta < 0) wheel |= 2;
}

/* Consume the complete chord even if Alt is released first. */
static bool fullscreen_enter;
bool input_fullscreen_key(const SDL_KeyboardEvent *key) {
    if (key->repeat) return false;
    if (key->scancode == SDL_SCANCODE_RETURN || key->scancode == SDL_SCANCODE_KP_ENTER) {
        fullscreen_enter = (key->mod & SDL_KMOD_ALT) != 0;
        return fullscreen_enter;
    }
    return key->scancode == SDL_SCANCODE_F11 ||
           (key->scancode == SDL_SCANCODE_F && (key->mod & SDL_KMOD_GUI) && (key->mod & SDL_KMOD_CTRL));
}

bool input_enter_held(const bool *keys) {
    return !fullscreen_enter && (keys[SDL_SCANCODE_RETURN] || keys[SDL_SCANCODE_KP_ENTER]);
}

static bool key_held(const bool *kb, uint32_t mouse_buttons, int code) {
    if (fullscreen_enter && (code == SDL_SCANCODE_RETURN || code == SDL_SCANCODE_KP_ENTER)) return false;
    if (code == BIND_WHEEL_UP) return (wheel & 1) != 0;
    if (code == BIND_WHEEL_DOWN) return (wheel & 2) != 0;
    if (code > BIND_MOUSE && code <= BIND_MOUSE + 5)
        return (mouse_buttons & SDL_BUTTON_MASK(code - BIND_MOUSE)) != 0;
    return code > 0 && code < SDL_SCANCODE_COUNT && kb[code];
}

/* Latch ownership of held buttons across pause/resume. Include unbound
 * face buttons, since A and B have fixed meanings in menus. */
static uint64_t pad_bit(int code) {
    if (code == PAD_TRIGGER_L || code == PAD_TRIGGER_R)
        code = SDL_GAMEPAD_BUTTON_COUNT + code - PAD_TRIGGER_L;
    return code >= 0 && code < 64 ? UINT64_C(1) << code : 0;
}

static uint64_t read_buttons(SDL_Gamepad *pad, bool modern, bool live, bool *any) {
    static SDL_JoystickID device;
    static uint64_t last, blocked;
    static bool was_live;
    SDL_JoystickID id = input_pad_id(pad);
    if (device != id || !modern) last = blocked = 0;
    device = id;
    uint64_t down = 0;
    if (pad) {
        for (int i = 0; i < SDL_GAMEPAD_BUTTON_COUNT; ++i)
            if (pad_held(pad, i)) down |= pad_bit(i);
        for (int i = 0; i < 2; ++i) {
            uint64_t bit = pad_bit(PAD_TRIGGER_L + i);
            int raw = pad_axis(pad, i ? SDL_GAMEPAD_AXIS_RIGHT_TRIGGER : SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
            if (raw > (modern ? ((last & bit) ? 4500 : 10500) : 16000)) down |= bit;
        }
    }
    if (live != was_live) blocked |= last;
    was_live = live;
    last = down;
    blocked &= down;
    *any = down != 0;
    return down & ~blocked;
}

/* The left stick always moves. Stick ownership persists after releasing
 * a shoulder until the stick passes through centre. A held confirm must
 * never leak into a shot or a door interaction when the wheel closes. */
void input_wheel_focus(WheelFocus *focus, InputState *in, bool open) {
    focus->confirm = open && (in->held[ACT_INTERACT] || in->held[ACT_R1]);
    focus->stick = false;
    int x = in->rx - 128, y = in->ry - 128, r2 = x*x + y*y;
    if (open) {
        focus->stick = r2 > 32*32;
        focus->x = (float)x;
        focus->y = (float)y;
        focus->centre = true;
        focus->fire = focus->use = focus->light = focus->reload = focus->quick = true;
        in->buttons &= PAD_START;
    }
    if (focus->centre) {
        if (!open && r2 <= 18*18) focus->centre = false;
        in->rx = in->ry = 128;
    }
    focus->fire &= in->held[ACT_R1];
    focus->use &= in->held[ACT_INTERACT];
    if (focus->fire) in->buttons &= (uint16_t)~PAD_R1;
    if (focus->use) in->held[ACT_INTERACT] = false;
    focus->light &= in->held[ACT_FLASHLIGHT];
    focus->reload &= in->held[ACT_RELOAD];
    focus->quick &= in->held[ACT_USE_ITEM];
    if (focus->light) in->held[ACT_FLASHLIGHT] = false;
    if (focus->reload) in->held[ACT_RELOAD] = false;
    if (focus->quick) in->held[ACT_USE_ITEM] = false;
}

/* SDL's Deck HID driver reports a normalized, top-left origin on the
 * right surface (pad 1). A new contact seeds the position. Don't turn
 * a reposition, window switch or wheel handoff into a camera jump. */
void input_deck_motion(DeckTouch *state, const InputState *in, bool enabled,
                       bool wheel, float *dx, float *dy) {
    *dx = *dy = 0;
    if (!enabled || !in->right_touch) {
        state->tracking = false;
        return;
    }
    if (state->tracking && state->wheel == wheel) {
        /* About 108 degrees across the pad at default mouse sensitivity. */
        *dx = (in->touch_x - state->x) * 1024.0f;
        *dy = (in->touch_y - state->y) * 1024.0f;
    }
    *state = (DeckTouch){true, wheel, in->touch_x, in->touch_y};
}

void input_read(const Settings *s, SDL_Gamepad *pad, uint32_t mouse_buttons, bool live, InputState *out) {
    const bool *kb = SDL_GetKeyboardState(NULL);
    if (!kb[SDL_SCANCODE_RETURN] && !kb[SDL_SCANCODE_KP_ENTER]) fullscreen_enter = false;
    memset(out, 0, sizeof *out);
    bool *held = out->held;
    bool modern = modern_pad_active(s);
    uint64_t down = read_buttons(pad, modern, live, &out->any_pad);
    /* In Desktop Mode Steam can mirror physical Deck buttons as desktop
     * shortcuts and clicks. Give the native controller the same sample.
     * Leave unrelated controllers, mouse-only and keyboard-only input alone. */
    if (modern && pad && native_deck(pad)) {
        if (live && s->mouse_look) {
#ifdef __linux__
            if (pad == deck.pad) {
                out->right_touch = deck.frame.touch;
                out->touch_x = deck.frame.x;
                out->touch_y = deck.frame.y;
            } else
#endif
            if (SDL_GetNumGamepadTouchpads(pad) >= 2) {
                bool down_now = false;
                out->right_touch = SDL_GetGamepadTouchpadFinger(pad, 1, 0, &down_now,
                                       &out->touch_x, &out->touch_y, NULL) && down_now;
            }
        }
        out->deck_input = out->any_pad || out->right_touch;
        for (int i = SDL_GAMEPAD_AXIS_LEFTX; i <= SDL_GAMEPAD_AXIS_RIGHTY; ++i)
            if (abs(pad_axis(pad, (SDL_GamepadAxis)i)) > 6000) out->deck_input = true;
    }
    const int *bindings = modern ? s->modern_pad : s->pad;
    for (int a = 0; a < ACT_COUNT; a++) {
        bool pressed = (down & pad_bit(bindings[a])) != 0;
        held[a] = pressed && (!modern || live || a == ACT_OVERLAY);
        if (out->deck_input) continue;
        for (int k = 0; k < KEY_SLOTS; k++)
            held[a] |= key_held(kb, mouse_buttons, s->key[a][k]);
    }
    wheel = 0;
    out->lx = out->ly = out->rx = out->ry = 0x80;
    for (int a = 0; a < ACT_COUNT; a++)
        if (held[a])
            out->buttons |= g_act_button[a];
    if (held[ACT_MOVE_UP]) out->ly = 0x00;
    if (held[ACT_MOVE_DOWN]) out->ly = 0xFF;
    if (held[ACT_MOVE_LEFT]) out->lx = 0x00;
    if (held[ACT_MOVE_RIGHT]) out->lx = 0xFF;
    if (held[ACT_LOOK_UP]) out->ry = 0x00;
    if (held[ACT_LOOK_DOWN]) out->ry = 0xFF;
    if (held[ACT_LOOK_LEFT]) out->rx = 0x00;
    if (held[ACT_LOOK_RIGHT]) out->rx = 0xFF;
    out->sprint = held[ACT_SPRINT];
    out->fast_forward = held[ACT_FAST_FORWARD];
    out->quick_save = held[ACT_QUICK_SAVE];
    out->quick_load = held[ACT_QUICK_LOAD];
    out->map = held[ACT_MAP];

    static bool stick_sprint;
    if (!pad) {
        stick_sprint = false;
        return;
    }
    /* Menu navigation has its own layer. Never forward a remapped gameplay
     * button to a PS1 dialog, or use the camera stick to navigate it. */
    if (modern && !live) {
        stick_sprint = false;
        out->accept = (down & pad_bit(SDL_GAMEPAD_BUTTON_SOUTH));
        out->back = (down & pad_bit(SDL_GAMEPAD_BUTTON_EAST));
        int x = pad_axis(pad, SDL_GAMEPAD_AXIS_LEFTX);
        int y = pad_axis(pad, SDL_GAMEPAD_AXIS_LEFTY);
        if ((down & pad_bit(SDL_GAMEPAD_BUTTON_DPAD_UP)) || y < -18000) out->buttons |= PAD_UP;
        if ((down & pad_bit(SDL_GAMEPAD_BUTTON_DPAD_DOWN)) || y > 18000) out->buttons |= PAD_DOWN;
        if ((down & pad_bit(SDL_GAMEPAD_BUTTON_DPAD_LEFT)) || x < -18000) out->buttons |= PAD_LEFT;
        if ((down & pad_bit(SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) || x > 18000) out->buttons |= PAD_RIGHT;
        if ((down & pad_bit(SDL_GAMEPAD_BUTTON_START))) out->buttons |= PAD_START;
        return;
    }
    const int dz = 6000;
    int16_t ax[4] = {pad_axis(pad, SDL_GAMEPAD_AXIS_LEFTX),
                     pad_axis(pad, SDL_GAMEPAD_AXIS_LEFTY),
                     pad_axis(pad, SDL_GAMEPAD_AXIS_RIGHTX),
                     pad_axis(pad, SDL_GAMEPAD_AXIS_RIGHTY)};
    /* Only the radial dead zone in stick_shape should scale direct input.
     * Gate each pair together so shallow diagonals don't snap to an axis. */
    if (s->stick_direct) {
        int radius = s->stick_dead_zone * 32767 / 100;
        for (int i = 0; i <= 2; i += 2) {
            int x = ax[i], y = ax[i+1];
            if ((int64_t)x*x + (int64_t)y*y <= radius*radius) continue;
            if (i) out->rx = axis8(x), out->ry = axis8(y);
            else out->lx = axis8(x), out->ly = axis8(y);
        }
    } else {
        if (abs(ax[0]) > dz) out->lx = axis8(ax[0]);
        if (abs(ax[1]) > dz) out->ly = axis8(ax[1]);
        if (abs(ax[2]) > dz) out->rx = axis8(ax[2]);
        if (abs(ax[3]) > dz) out->ry = axis8(ax[3]);
    }
    /* Sprint on a stick click latches until the left stick returns to
     * centre, so the stick doesn't have to stay pressed in while steering;
     * on any other button it is held. */
    int sp = bindings[ACT_SPRINT];
    if ((s->modern_controls || (s->extras && s->sprint)) &&
        (sp == SDL_GAMEPAD_BUTTON_LEFT_STICK || sp == SDL_GAMEPAD_BUTTON_RIGHT_STICK)) {
        if ((down & pad_bit(sp)))
            stick_sprint = true;
        else if (abs(ax[0]) <= dz && abs(ax[1]) <= dz)
            stick_sprint = false;
        out->sprint |= stick_sprint;
        held[ACT_SPRINT] = out->sprint;
    } else stick_sprint = false;
}
