/* Linux only. Standalone test, uses a process-local virtual pad. Compile
 * against the same identity.h and SDL3 headers as the Linux game, with
 * -ffunction-sections -fdata-sections -Wl,--gc-sections. No game data. */
#include <assert.h>
#include "settings.c"

static void check_sample(bool pressed) {
    for (int i = 0; i < 200; ++i) {
        input_deck_latch();
        if (input_pad_held(deck.pad, SDL_GAMEPAD_BUTTON_SOUTH) == pressed &&
            input_pad_held(deck.pad, PAD_TRIGGER_R) == pressed &&
            (pad_axis(deck.pad, SDL_GAMEPAD_AXIS_RIGHTX) > 16000) == pressed &&
            deck.frame.touch == pressed) {
            if (pressed) {
                assert(deck.frame.x == 0.25f && deck.frame.y == 0.75f);
                assert(!input_pad_held(deck.pad, PAD_TRIGGER_L));
            }
            return;
        }
        SDL_Delay(1);
    }
    assert(!"Pad sample timeout");
}

int main(void) {
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
    assert(SDL_Init(SDL_INIT_GAMEPAD));
    SDL_VirtualJoystickTouchpadDesc touch[2] = {{.nfingers=1}, {.nfingers=1}};
    SDL_VirtualJoystickDesc d;
    SDL_INIT_INTERFACE(&d);
    d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    d.naxes = SDL_GAMEPAD_AXIS_COUNT;
    d.ntouchpads = 2;
    d.touchpads = touch;
    for (int i = 0; i < 4; ++i) {
        d.vendor_id = i ? 0x28de : 0x1234;
        d.product_id = 0x1205;
        SDL_JoystickID id = SDL_AttachVirtualJoystick(&d);
        assert(id);
        SDL_Gamepad *p = SDL_OpenGamepad(id);
        assert(p);
        if (!i) {
            assert(!input_deck_start(p));
        } else {
            assert(SDL_SetHint(SDL_HINT_AUTO_UPDATE_JOYSTICKS, "1"));
            assert(!input_deck_start(p));
            SDL_ResetHint(SDL_HINT_AUTO_UPDATE_JOYSTICKS);
            SDL_Joystick *j = SDL_GetGamepadJoystick(p);
            assert(SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -32768));
            assert(input_deck_start(p));
            assert(!input_deck_start(p));
            assert(!SDL_GetHintBoolean(SDL_HINT_AUTO_UPDATE_JOYSTICKS, true));
            assert(input_pad_id(p) == id);
            for (int step = 0; step < 6; ++step) {
                bool on = (step % 2 == 0);
                assert(SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_RIGHTX, on ? 27000 : 0));
                assert(SDL_SetJoystickVirtualButton(j, SDL_GAMEPAD_BUTTON_SOUTH, on));
                assert(SDL_SetJoystickVirtualAxis(j, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, on ? 32767 : -32768));
                assert(SDL_SetJoystickVirtualTouchpad(j, 1, 0, on, 0.25f, 0.75f, on ? 1 : 0));
                check_sample(on);
            }
            input_deck_stop();
            input_deck_stop();
            assert(!SDL_GetHint(SDL_HINT_AUTO_UPDATE_JOYSTICKS));
        }
        SDL_CloseGamepad(p);
        assert(SDL_DetachVirtualJoystick(id));
    }
    SDL_Quit();
    puts("PASS virtual Deck snapshots + reconnect + fallback");
}
