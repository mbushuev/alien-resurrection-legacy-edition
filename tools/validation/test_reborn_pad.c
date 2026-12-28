/* Link settings.c + SDL3. Optional argument: read-only old profile. */
#ifdef NDEBUG
#undef NDEBUG  /* The Zig release driver defines this even at -O1. */
#endif
#include "settings.h"
#include "psx.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

const char *platform_data_dir(void) { return "."; }
int region_language_code(const char *id) { (void)id; return -1; }
double fov_original_deg(double k) { (void)k; return 53.0; }

static SDL_Gamepad *pad;
static SDL_Joystick *js;
static Settings cfg;
static InputState in;
static WheelFocus focus;

static void set(int code, bool down) {
    if (code == PAD_TRIGGER_L || code == PAD_TRIGGER_R)
        assert(SDL_SetJoystickVirtualAxis(js, code == PAD_TRIGGER_L ?
            SDL_GAMEPAD_AXIS_LEFT_TRIGGER : SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, down ? 32767 : -32768));
    else assert(SDL_SetJoystickVirtualButton(js, code, down));
}
static void poll_pad(bool live) {
    SDL_UpdateGamepads();
    input_read(&cfg, pad, 0, live, &in);
    input_wheel_focus(&focus, &in, live && (in.held[ACT_WEAPON_WHEEL] || in.held[ACT_ITEM_WHEEL]));
}
int main(int argc, char **argv) {
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    assert(SDL_Init(SDL_INIT_GAMEPAD));
    SDL_PumpEvents();
    int n = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&n);
    for (int i = 0; i < n; ++i) {
        SDL_Gamepad *physical = SDL_OpenGamepad(ids[i]);
        if (physical) {
            printf("Detected %s %04x:%04x surfaces=%d right fingers=%d\n",
                   SDL_GetGamepadName(physical), SDL_GetGamepadVendor(physical),
                   SDL_GetGamepadProduct(physical), SDL_GetNumGamepadTouchpads(physical),
                   SDL_GetNumGamepadTouchpads(physical) >= 2 ?
                   SDL_GetNumGamepadTouchpadFingers(physical, 1) : 0);
            SDL_CloseGamepad(physical);
        }
    }
    SDL_free(ids);
    SDL_VirtualJoystickDesc d;
    SDL_INIT_INTERFACE(&d);
    d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    d.vendor_id = 0x28de;
    d.product_id = 0x1205;
    SDL_VirtualJoystickTouchpadDesc surfaces[2] = {{.nfingers = 1}, {.nfingers = 1}};
    d.ntouchpads = 2;
    d.touchpads = surfaces;
    d.naxes = SDL_GAMEPAD_AXIS_COUNT;
    d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    SDL_JoystickID id = SDL_AttachVirtualJoystick(&d);
    assert(id && (pad = SDL_OpenGamepad(id)));
    js = SDL_GetGamepadJoystick(pad);
    set(PAD_TRIGGER_L, false);
    set(PAD_TRIGGER_R, false);
    settings_defaults(&cfg);
    settings_preset(&cfg, PRESET_LEGACY);
    if (argc > 1) {
        assert(settings_load(&cfg, argv[1]));
        printf("Profile layout=%d direct=%d inverted=%d prompt=%d\n",
               modern_pad_active(&cfg), cfg.stick_direct, cfg.invert_stick_y, cfg.prompt_style);
    }
    assert(modern_pad_active(&cfg) && cfg.stick_direct && !cfg.invert_stick_y);
    const int codes[] = { SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_WEST,
        SDL_GAMEPAD_BUTTON_NORTH, PAD_TRIGGER_L, PAD_TRIGGER_R, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER,
        SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK,
        SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_GAMEPAD_BUTTON_DPAD_LEFT,
        SDL_GAMEPAD_BUTTON_DPAD_RIGHT, SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_BACK };
    const int actions[] = { ACT_INTERACT, ACT_CROSS, ACT_RELOAD, ACT_L1, ACT_FLASHLIGHT, ACT_R1,
        ACT_WEAPON_WHEEL, ACT_ITEM_WHEEL, ACT_SPRINT, ACT_R3, ACT_USE_ITEM, ACT_L2, ACT_SQUARE,
        ACT_TRIANGLE, ACT_START, ACT_OVERLAY };
    for (int i = 0; i < 16; ++i) {
        set(codes[i], true);
        poll_pad(true);
        for (int a = 0; a < ACT_COUNT; ++a)
            assert(in.held[a] == (a == actions[i]));
        if (actions[i] == ACT_FLASHLIGHT || actions[i] == ACT_RELOAD || actions[i] == ACT_INTERACT ||
            actions[i] == ACT_ITEM_WHEEL || actions[i] == ACT_WEAPON_WHEEL) assert(!in.buttons);
        set(codes[i], false);
        poll_pad(true);
        assert(!in.buttons && !in.any_pad);
    }
    set(PAD_TRIGGER_L, true);
    SDL_UpdateGamepads();
    input_read(&cfg, pad, SDL_BUTTON_LMASK | SDL_BUTTON_RMASK, true, &in);
    assert(in.deck_input && in.held[ACT_FLASHLIGHT] && !in.buttons);
    set(PAD_TRIGGER_L, false);
    poll_pad(true);
    for (int i = 0; i < 2; ++i) {
        set(codes[i], true);
        poll_pad(false);
        assert(!in.buttons && in.accept == (i == 0) && in.back == (i == 1));
        poll_pad(true);
        assert(!in.buttons && !in.held[ACT_INTERACT]);
        set(codes[i], false);
        poll_pad(true);
    }
    for (int i = 6; i <= 7; ++i) {
        assert(SDL_SetJoystickVirtualAxis(js, SDL_GAMEPAD_AXIS_LEFTY, -29000));
        assert(SDL_SetJoystickVirtualAxis(js, SDL_GAMEPAD_AXIS_RIGHTY, -23000));
        assert(SDL_SetJoystickVirtualAxis(js, SDL_GAMEPAD_AXIS_RIGHTX, 4500));
        poll_pad(true);
        assert(in.ry < 128 && in.rx > 128 && in.ly < 128);
        set(codes[i], true);
        poll_pad(true);
        assert(focus.stick && focus.y < 0 && focus.x > 0 && in.ly < 128 && in.ry == 128 && in.rx == 128);
        int confirm = i == 6 ? PAD_TRIGGER_R : SDL_GAMEPAD_BUTTON_SOUTH;
        set(confirm, true);
        poll_pad(true);
        assert(focus.confirm && !in.buttons && !in.held[ACT_INTERACT]);
        set(codes[i], false);
        poll_pad(true);
        assert(!in.buttons && !in.held[ACT_INTERACT] && in.ry == 128 && in.rx == 128 && in.ly < 128);
        set(confirm, false);
        assert(SDL_SetJoystickVirtualAxis(js, SDL_GAMEPAD_AXIS_RIGHTY, 0));
        assert(SDL_SetJoystickVirtualAxis(js, SDL_GAMEPAD_AXIS_RIGHTX, 0));
        poll_pad(true);
        assert(!focus.centre);
    }
    DeckTouch track = {0};
    float x, y;
    assert(SDL_GetNumGamepadTouchpads(pad) == 2);
    assert(SDL_SetJoystickVirtualTouchpad(js, 0, 0, true, .5f, .5f, 1));
    poll_pad(true);
    assert(!in.right_touch);
    assert(SDL_SetJoystickVirtualTouchpad(js, 1, 0, true, .25f, .75f, 1));
    poll_pad(true);
    assert(in.right_touch && in.deck_input);
    input_deck_motion(&track, &in, true, false, &x, &y);
    assert(x == 0 && y == 0);
    set(PAD_TRIGGER_R, true);
    assert(SDL_SetJoystickVirtualAxis(js, SDL_GAMEPAD_AXIS_LEFTY, -24000));
    assert(SDL_SetJoystickVirtualTouchpad(js, 1, 0, true, .50f, .5f, 1));
    SDL_UpdateGamepads();
    input_read(&cfg, pad, SDL_BUTTON_RMASK, true, &in);
    input_deck_motion(&track, &in, true, false, &x, &y);
    assert(in.ly < 128 && in.buttons == PAD_R1 && x == 256 && y == -256);
    set(PAD_TRIGGER_R, false);
    input_deck_motion(&track, &in, false, false, &x, &y);
    assert(x == 0 && y == 0 && !track.tracking);
    input_deck_motion(&track, &in, true, false, &x, &y);
    assert(x == 0 && y == 0);
    for (int i = 0; i < 2; ++i) {
        set(i ? SDL_GAMEPAD_BUTTON_LEFT_SHOULDER : SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, true);
        poll_pad(true);
        assert(in.held[ACT_WEAPON_WHEEL] || in.held[ACT_ITEM_WHEEL]);
        input_deck_motion(&track, &in, true, true, &x, &y);
        assert(x == 0 && y == 0);
        assert(SDL_SetJoystickVirtualTouchpad(js, 1, 0, true, i ? .50f : .75f, .5f, 1));
        poll_pad(true);
        input_deck_motion(&track, &in, true, true, &x, &y);
        assert(x == (i ? -256 : 256) && y == 0 && track.wheel && in.ly < 128);
        set(i ? SDL_GAMEPAD_BUTTON_LEFT_SHOULDER : SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, false);
        poll_pad(true);
        input_deck_motion(&track, &in, true, false, &x, &y);
        assert(x == 0 && y == 0);
    }
    assert(SDL_SetJoystickVirtualTouchpad(js, 1, 0, false, .50f, .5f, 0));
    poll_pad(true);
    input_deck_motion(&track, &in, true, false, &x, &y);
    assert(!in.right_touch && !track.tracking);
    assert(SDL_SetJoystickVirtualTouchpad(js, 1, 0, true, .90f, .1f, 1));
    poll_pad(true);
    input_deck_motion(&track, &in, true, false, &x, &y);
    assert(x == 0 && y == 0);
    poll_pad(false);
    assert(!in.right_touch);
    cfg.mouse_look = false;
    poll_pad(true);
    assert(!in.right_touch);
    puts("PASS Deck touch + walk + fire, handoffs, lift, disabled input");
    settings_preset(&cfg, PRESET_VANILLA);
    set(SDL_GAMEPAD_BUTTON_SOUTH, true);
    poll_pad(false);
    assert(in.buttons == PAD_CROSS && !in.accept);
    set(SDL_GAMEPAD_BUTTON_SOUTH, false);
    poll_pad(false);
    SDL_CloseGamepad(pad);
    assert(SDL_DetachVirtualJoystick(id));
    SDL_Quit();
    puts("PASS 16 bindings, menu handoff, both wheels, confirmation, independent sticks, Vanilla");
    return 0;
}
