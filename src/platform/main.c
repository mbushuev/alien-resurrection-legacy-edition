/*
 * Native frontend (SDL3): window/presentation, input, audio, frame pacing,
 * and the vblank driver that ties the emulated hardware timing to the host.
 *
 * Usage: AlienResurrectionReborn [options]
 *   --cue PATH       disc image cue sheet
 *   --exe NAME       start executable (default SLUS_006.33; ALIEN.BIN skips
 *                    the intro movies)
 *   --headless       no window/audio
 *   --frames N       stop after N frames
 *   --shot N:PATH    write a PNG of the display at frame N (repeatable)
 *   --vram-shot N:PATH  write the whole VRAM at frame N
 *   --log LEVEL      0..3
 *   --press F:BUTTON[:LEN]  scripted input (BUTTON = start/cross/.../sprint)
 */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h> /* Windows: SDL provides WinMain and calls main */
#include <dirent.h>
#include <math.h>
#include <stdlib.h>
#include <sys/stat.h>
#ifdef __linux__
#include <time.h>
#endif

#include "../hw/gpu.h"
#include "../render/render.h"
#include "../render/hd_text.h"
#include "../render/stage6_gpu.h"
#include "flashlight_sfx.h"
#include "movie.h"
#include "../runtime/controls_stage4.h"
#include "../runtime/camera.h"
#include "../runtime/legacy.h"
#include "../runtime/psx.h"
#include "../runtime/memcard.h"
#include "../runtime/pgxp.h"
#include "../runtime/savestate.h"
#include "../hw/texrep.h"
#include "../runtime/widescreen.h"
#include "discinfo.h"
#include "launcher.h"
#include "../runtime/auriga.h"
#ifdef REBORN_GAME_FACILITY
#include "../render/facility_host.h"
#endif
#include "save_slots.h"
#include "auriga_report.h"
#include "../game/ar_section_scene.h"
#include "graphics_probe.h"
#include "settings.h"

int png_write_rgb(const char *path, const uint8_t *rgb, int w, int h);

/* Pace the host and report flips on the scheduler's NTSC timebase. */
#define FRAME_HZ ((double)PSX_CPU_HZ / PSX_NTSC_FRAME_CYCLES)
#define FRAME_NS (1000000000.0 / FRAME_HZ)

static struct {
    bool headless;
    long max_frames;
    const char *cue;
    const char *exe;
    struct { long frame; char path[512]; bool vram; } shots[64];
    int nshots;
    struct { long start, count, step; char prefix[512]; } record;
    struct { long frame; char path[512]; } dumps[16];
    int ndumps;
    struct { long frame; char path[512]; bool load; } states[8];
    int nstates;
    struct { long frame; uint32_t addr, value; int size; } pokes[32];
    int npokes;
    struct {
        long frame; long len; uint16_t button;
        bool sprint, map, menu_accept, menu_back, menu_click;
        bool s4_interact, s4_reload, s4_flashlight;
        bool s4_wpn_wheel, s4_itm_wheel, s4_wheel_next, s4_quick_item;
    } presses[256];
    int npresses;
    struct { long frame; long len; int lx, ly, rx, ry; } sticks[64];
    int nsticks;
    struct { long frame; long len; int dx, dy; } mice[32];
    int nmice;
    float scale;       /* window scale */
    int render_scale;  /* internal resolution multiplier */
    bool software;
    bool renderer_set;
    bool smooth;
    float mouse_sens;
    long fuzz_from;     /* random input from this frame on (-1 = off) */
    uint32_t fuzz_seed;
    bool fuzz_start;
    float aspect;
    bool no_vsync;
    bool show_fps;
    bool trace_av, trace_game, trace_actors, trace_perf, pace_test, window_test, fullscreen_test, hdr_proof, calibration;
    bool no_pgxp;
    const char *save_dir;
    const char *import_card;
    bool no_launcher;
    const char *launcher_shot, *launcher_page, *launcher_keys;
    const char *overlay_shot;
    const char *textures;   /* texture pack folder, instead of the usual ones */
} opt = {.max_frames = -1, .scale = 3.0f, .render_scale = 1, .smooth = false,
       .mouse_sens = 6.0f, .fuzz_from = -1, .aspect = 4.0f / 3.0f};

static SDL_Window *g_win;
static bool g_gpu_ok;
static bool trace_spatial;
static SDL_AudioStream *g_audio;
static bool g_refill_audio;
/* The SPU emits blocks of 32 stereo frames. Amortise the stream
 * lock over up to eight blocks in Reborn gameplay. Never carry a
 * partial group beyond VBlank or into a restored state. */
static int16_t g_pending_audio[256 * 2];
static int g_pending_frames;
static SDL_Gamepad *g_pad;
static uint64_t g_next_frame_ns;
static uint64_t g_frame_end_ns; /* when the last frame was presented and paced */
static uint64_t g_three_two_ns; /* two enhanced gameplay frames per three 90 Hz refreshes */
static uint64_t g_divided_frame_ns; /* 60 Hz gameplay on 120/180/240 Hz displays */
static bool g_vsync_paced;  /* display refresh ~= PS1 refresh: let vsync pace */
static uint64_t g_frame_ns = (uint64_t)FRAME_NS; /* host time per emulated frame */
static bool g_quit,auriga_single,auriga_ambush;
static long auriga_load;
static bool g_turbo;
static long g_frame;
static uint8_t *g_rgb;      /* display conversion buffer (RGB24) */
static Settings g_cfg;      /* user settings for this run (config.ini + CLI) */
static Settings g_saved;    /* contents of config.ini (no command-line overrides) */
static Settings g_applied;  /* the settings currently in effect */

/* in-game overlay (F2, or Select+Start held on a controller) */
#define OVERLAY_COMBO_FRAMES 20
static OverlayInfo g_overlay_info;
static bool g_overlay_want;    /* open it once this vblank's input is read */
static bool g_map_open;
static int g_combo_frames;
static bool g_combo_latched;   /* Select+Start kept from the game until released */
static bool g_input_hold;      /* after closing: buttons still held stay with the overlay */

/* ------------------------------------------------------------------ */
/* quick save / quick load (save states, runtime/savestate.c)          */

static void quick_request(bool load) {
    slot_request(0, load, false);
}

/* the frame counter goes with the machine, so frame-numbered test options
 * (--dump-ram, --shot) line up after a load */
void platform_state(StateIO *s) {
    state_section(s, "HOST");
    int64_t f = g_frame;
    STATE(s, f);
    g_frame = (long)f;
}

void platform_state_done(bool save, bool ok, const char *message) {
    char text[320];
    int slot = slot_finished(save, ok);
    if (slot > 0) {
        if (ok) snprintf(text, sizeof text, "Slot %02d %s", slot, save ? "saved" : "loaded");
        else snprintf(text, sizeof text, "Slot %02d: %s", slot, message ? message : "error");
    } else if (ok)
        snprintf(text, sizeof text, "%s", save ? "Quick saved" : "Quick loaded");
    else
        snprintf(text, sizeof text, "%s: %s", save ? "Quick save failed" : "Can't quick load",
                 message ? message : "error");
    LOGI("state", "frame %ld: %s", g_frame, text);
    if (g_win && g_gpu_ok) {
        toast_state(text, sizeof text, g_cfg.loc_lang, slot, save, ok, message);
        toast_show(g_win, render_gpu_device(), render_ui_format(), text, !ok);
    }
}

static float g_mouse_dx, g_mouse_dy;
static uint64_t g_fps_flips, g_fps_fields, g_fps_ns;
static long g_fps_frame;

static bool g_wheels_enabled;
static uint16_t menu_latched;
static bool cross_owned_by_scene;
enum { KEY_NONE, KEY_BACK, KEY_ACCEPT, KEY_CLICK };
static unsigned menu_held;

void platform_state_loaded(void) {
    section_water_reset();
    menu_latched = menu_held = 0;
    cross_owned_by_scene = false;
    flashlight_sfx_stop();
    g_pending_frames = 0;
    /* sound queued from before the load, the pacing clock and mouse motion
     * belong to the old moment */
    if (g_audio) {
        /* After a quick load the normal 1% rate correction would need
         * seconds to rebuild the queue. Let the first three refreshes
         * fill it before playback while textures warm up. */
        if (g_legacy_60 && legacy_gameplay() && !g_refill_audio)
            g_refill_audio = SDL_PauseAudioStreamDevice(g_audio);
        SDL_ClearAudioStream(g_audio);
    }
    g_next_frame_ns = g_frame_end_ns = g_fps_ns = 0;
    g_mouse_dx = g_mouse_dy = 0;
    g_cam_mouse_x = g_cam_mouse_y = 0;
    /* Restoring a state can move either counter in either direction. */
    g_fps_flips = g_gpu_flip_counter;
    movie_stop();
    g_fps_fields = g_demo_fields;
    g_fps_frame = g_frame;
    {
        hd_text_scan_loaded_banks();
        stage4_reset();
        stage6_reset_history();
        if (g_modern_lighting) stage6_extract_frame_lights();
    }
}

/* --overlay-keys: scripted input for testing the overlay. Tokens are SDL
 * key names, "pad:BUTTON[+BUTTON][:TICKS]" (a virtual controller),
 * "WAITn" and "SHOT" (window image with overlay, see --overlay-shot).
 * AUDIO, VIDEO, SCALE and MSAA apply only in isolated window tests. One
 * token is processed every few ticks: a tick is a vblank while the game
 * runs and a frame while the overlay is open. */
enum { TOK_KEY, TOK_PAD, TOK_WAIT, TOK_SHOT, TOK_VIDEO, TOK_AUDIO, TOK_SCALE, TOK_MSAA };
static struct {
    long start;
    struct { int kind, code, arg; } tok[128];
    int n, pos, tick, shots;
    bool uses_pad;
    SDL_Joystick *vpad;
} g_script;

/* ------------------------------------------------------------------ */
/* display conversion                                                  */

static void display_to_rgb(const DisplayInfo *d, uint8_t *out, int *ow, int *oh) {
    int w = d->w, h = d->h;
    if (w > 1024) w = 1024;
    if (h > 512) h = 512;
    for (int y = 0; y < h; y++) {
        int vy = (d->y + y) & 511;
        const uint16_t *row = &g_vram[vy * VRAM_W];
        uint8_t *dst = out + (size_t)y * (size_t)w * 3;
        if (d->rgb24) {
            const uint8_t *bytes = (const uint8_t *)row;
            for (int x = 0; x < w; x++) {
                int bo = d->x * 2 + x * 3;
                dst[x * 3 + 0] = bytes[(bo + 0) & 2047];
                dst[x * 3 + 1] = bytes[(bo + 1) & 2047];
                dst[x * 3 + 2] = bytes[(bo + 2) & 2047];
            }
        } else {
            for (int x = 0; x < w; x++) {
                uint16_t p = row[(d->x + x) & 1023];
                int r = p & 31, g = (p >> 5) & 31, b = (p >> 10) & 31;
                dst[x * 3 + 0] = (uint8_t)((r << 3) | (r >> 2));
                dst[x * 3 + 1] = (uint8_t)((g << 3) | (g >> 2));
                dst[x * 3 + 2] = (uint8_t)((b << 3) | (b >> 2));
            }
        }
    }
    *ow = w;
    *oh = h;
}

static void write_shot(const char *path, bool vram) {
    if (vram) {
        if (g_gpu_backend->vram_sync)
            g_gpu_backend->vram_sync(0, 0, VRAM_W, VRAM_H);
        uint8_t *rgb = malloc(VRAM_W * VRAM_H * 3);
        for (int i = 0; i < VRAM_W * VRAM_H; i++) {
            uint16_t p = g_vram[i];
            rgb[i * 3 + 0] = (uint8_t)((p & 31) << 3);
            rgb[i * 3 + 1] = (uint8_t)(((p >> 5) & 31) << 3);
            rgb[i * 3 + 2] = (uint8_t)(((p >> 10) & 31) << 3);
        }
        png_write_rgb(path, rgb, VRAM_W, VRAM_H);
        free(rgb);
    } else if (g_gpu_ok && !opt.software) {
        uint8_t *rgb;
        int w, h;
        if (render_capture(&rgb, &w, &h)) {
            png_write_rgb(path, rgb, w, h);
            free(rgb);
            if (opt.hdr_proof && !render_write_hdr(path)) fatal("HDR capture failed for %s", path);
        }
    } else {
        DisplayInfo d;
        gpu_display_info(&d);
        int w, h;
        display_to_rgb(&d, g_rgb, &w, &h);
        png_write_rgb(path, g_rgb, w, h);
    }
    LOGI("main", "frame %ld: wrote %s", g_frame, path);
}

/* ------------------------------------------------------------------ */
/* input                                                               */

static int g_s4_wheel_accum;

static uint16_t scripted_buttons(bool *sprint, bool *map,
                                 bool *s4_int, bool *s4_rel, bool *s4_fl,
                                 bool *s4_ww, bool *s4_iw, bool *s4_wn, bool *s4_quick) {
    uint16_t b = 0;
    for (int i = 0; i < opt.npresses; i++)
        if (g_frame >= opt.presses[i].frame &&
            g_frame < opt.presses[i].frame + opt.presses[i].len) {
            b |= opt.presses[i].button;
            *sprint |= opt.presses[i].sprint;
            *map |= opt.presses[i].map;
            *s4_int |= opt.presses[i].s4_interact;
            *s4_rel |= opt.presses[i].s4_reload;
            *s4_fl  |= opt.presses[i].s4_flashlight;
            *s4_ww  |= opt.presses[i].s4_wpn_wheel;
            *s4_iw  |= opt.presses[i].s4_itm_wheel;
            *s4_wn  |= opt.presses[i].s4_wheel_next;
            *s4_quick |= opt.presses[i].s4_quick_item;
        }
    return b;
}

/* mouse look: relative motion accumulated between vblanks turns the camera
 * directly (camera.h), MOUSE_LOOK_UNITS game angle units (4096 = a full
 * turn) per count at sensitivity 1 */
#define MOUSE_LOOK_UNITS 0.2f
static bool g_mouse_captured, g_mouse_resume;
static DeckTouch g_deck_touch;
static uint32_t g_mouse_buttons;

static void release_mouse(bool resume) {
    g_deck_touch.tracking = false;
    g_mouse_resume = resume && (g_mouse_captured || g_mouse_resume);
    if (g_mouse_captured) SDL_SetWindowRelativeMouseMode(g_win, false);
    g_mouse_captured = false;
    g_mouse_buttons = 0;
    g_mouse_dx = g_mouse_dy = 0;
    g_cam_mouse_x = g_cam_mouse_y = 0;
}

static void capture_mouse(void) {
    if (SDL_GetKeyboardFocus() != g_win || !g_mouse_look) return;
    g_mouse_captured = SDL_SetWindowRelativeMouseMode(g_win, true);
    g_mouse_resume = false;
    g_mouse_buttons = 0;
}

static void mouse_look(float dx, float dy) {
    /* dropped when the game has not turned for a few vblanks (menus,
     * pause), so it is not applied later in one go */
    if (++g_cam_mouse_age > 4)
        g_cam_mouse_x = g_cam_mouse_y = 0;
    float k = opt.mouse_sens * MOUSE_LOOK_UNITS;
    g_cam_mouse_x += dx * k;
    g_cam_mouse_y += dy * k;
    if (fabsf(g_cam_mouse_x) > 4096) g_cam_mouse_x = copysignf(4096, g_cam_mouse_x);
    if (fabsf(g_cam_mouse_y) > 4096) g_cam_mouse_y = copysignf(4096, g_cam_mouse_y);
}

/* Select+Start held together on the controller (the buttons bound to the
 * PlayStation's Select and Start) opens the overlay. While both are down
 * neither reaches the game, and each stays masked until released, so the
 * game's own pause menu does not open as well. */
static bool overlay_combo(void) {
    if (!g_pad) {
        g_combo_frames = 0;
        g_combo_latched = false;
        return false;
    }
    int sel = g_cfg.pad[ACT_SELECT] >= 0 ? g_cfg.pad[ACT_SELECT] : SDL_GAMEPAD_BUTTON_BACK;
    int st = g_cfg.pad[ACT_START] >= 0 ? g_cfg.pad[ACT_START] : SDL_GAMEPAD_BUTTON_START;
    bool a = input_pad_held(g_pad, sel), b = input_pad_held(g_pad, st);
    if (a && b) {
        g_combo_latched = true;
        if (++g_combo_frames == OVERLAY_COMBO_FRAMES)
            g_overlay_want = true;
    } else {
        g_combo_frames = 0;
        if (!a && !b)
            g_combo_latched = false;
    }
    return g_combo_latched;
}

/* Select + D-pad down on the controller toggles the map: every standard button
 * already has a job. As with the overlay's combo, each stays masked from the
 * game until released. */
static bool map_combo(bool *pressed) {
    static bool latched;
    if (!g_pad) {
        latched = false;
        return false;
    }
    int sel = g_cfg.pad[ACT_SELECT] >= 0 ? g_cfg.pad[ACT_SELECT] : SDL_GAMEPAD_BUTTON_BACK;
    int down = g_cfg.pad[ACT_DPAD_DOWN] >= 0 ? g_cfg.pad[ACT_DPAD_DOWN] : SDL_GAMEPAD_BUTTON_DPAD_DOWN;
    bool a = input_pad_held(g_pad, sel), b = input_pad_held(g_pad, down);
    *pressed |= a && b;
    if (a && b)
        latched = true;
    else if (!a && !b)
        latched = false;
    return latched;
}

/* Use the displayed page for navigation. The controller diagram contains
 * a "Pause" label and the calibration image has no text commands. */
static void menu_input(uint16_t *buttons, bool accept, bool back, bool click) {
    uint16_t b = *buttons;
    DisplayInfo di;
    gpu_display_info(&di);
    bool calibration = hd_text_calibration();
    bool nested = calibration || hd_text_menu_has_back();
    /* A missing panel also means a facehugger, death, or a scripted camera.
     * Only a real movie, demo, or front end may turn fire into Start.
     * The facehugger inset itself starts AFTER the vulnerable gameplay edge. */
    unsigned level = mem_r8(rg(0x800A4612u));
    bool in_level = level >= 1 && level <= 12 && mem_r16(rg(0x800A4610u)) == 2;
    bool movie = di.rgb24 || movie_inset();
    bool skip = !nested && (movie || mem_r32(rg(0x800A48C4u)) ||
                            (!in_level && (hd_screen_is_active() || (g_hd_text_enabled && hd_text_is_skip_screen()))));
    /* The HD prompts show the east button for Back. The disc expects
     * Triangle. Retain the original binding as a second way out. */
    if (nested && (b & PAD_CIRCLE))
        b = (uint16_t)((b & ~PAD_CIRCLE) | PAD_TRIANGLE);
    /* Keep a press bound to its first action until release. An empty
     * field after Resume looks like an intro. Cross would toggle crouch
     * as the player returns, so Escape must never synthesize Cross. */
    unsigned key = back ? KEY_BACK : accept ? KEY_ACCEPT : click ? KEY_CLICK : KEY_NONE;
    if (key != menu_held) {
        menu_held = key;
        if (key == KEY_BACK) menu_latched = nested ? PAD_TRIANGLE : PAD_START;
        else if (key && skip) menu_latched = PAD_START | PAD_CROSS;
        else if (key == KEY_ACCEPT) menu_latched = calibration ? PAD_TRIANGLE : PAD_CROSS;
        else menu_latched = 0;
    }
    if (menu_latched) {
        b &= (uint16_t)~(PAD_START | PAD_CROSS | PAD_TRIANGLE);
        b |= menu_latched;
    }
    *buttons = b;
}

static void open_pad(SDL_JoystickID id) {
    g_pad = SDL_OpenGamepad(id);
#ifdef __linux__
    if (input_deck_start(g_pad)) LOGI("input", "native Deck polling active");
#endif
}

static void close_pad(void) {
#ifdef __linux__
    input_deck_stop();
#endif
    SDL_CloseGamepad(g_pad);
    g_pad = NULL;
}

static void auriga_handoff(void) {
    auriga_show = auriga_shot = false;
    g_stage6_force_flashlight = false;
    g_input_hold = true;
    g_mouse_dx = g_mouse_dy = 0;
    g_mouse_resume = g_mouse_look;
    if (g_win) SDL_SetWindowTitle(g_win, ARLE_TITLE);
    LOGI("Auriga","control returned at frame %ld, %u directed ticks",g_frame,auriga_ticks);
}

static void poll_input(void) {
    if (auriga_show) {
        long tick=g_frame-auriga_load;
        bool enter=auriga_load ? tick>=1000 && tick<1006 :
            (tick>=865 && tick<873) || (tick>=1920 && tick<1926);
        pad_set_buttons(0,enter ? PAD_CROSS : 0);
        pad_set_analog(0,128,128,128,128);
        return;
    }
#ifdef __linux__
    input_deck_latch();
#endif
    bool sprint = false, map = false;
    bool s4_int = false, s4_rel = false, s4_fl = false;
    bool s4_ww = false, s4_iw = false, s4_wn = false, s4_quick = false;
    int s4_direct_wpn = 0;
    uint16_t b = scripted_buttons(&sprint, &map, &s4_int, &s4_rel, &s4_fl, &s4_ww, &s4_iw, &s4_wn, &s4_quick);
    uint8_t lx = 0x80, ly = 0x80, rx = 0x80, ry = 0x80;
    float mdx = 0, mdy = 0;
    float wheel_dx = 0, wheel_dy = 0;
    for (int i = 0; i < opt.nmice; i++)
        if (g_frame >= opt.mice[i].frame && g_frame < opt.mice[i].frame + opt.mice[i].len)
            mdx += (float)opt.mice[i].dx, mdy += (float)opt.mice[i].dy;
    for (int i = 0; i < opt.nsticks; i++) {
        if (g_frame >= opt.sticks[i].frame &&
            g_frame < opt.sticks[i].frame + opt.sticks[i].len) {
            lx = (uint8_t)opt.sticks[i].lx;
            ly = (uint8_t)opt.sticks[i].ly;
            rx = (uint8_t)opt.sticks[i].rx;
            ry = (uint8_t)opt.sticks[i].ry;
        }
    }
    if (opt.fuzz_from >= 0 && g_frame >= opt.fuzz_from) {
        /* random play: new input every 20 frames, START rarely */
        static uint32_t st;
        static uint16_t fb;
        static uint8_t f[4];
        if (!st)
            st = opt.fuzz_seed | 1;
        if (g_frame % 20 == 0) {
            st = st * 1664525u + 1013904223u;
            fb = (uint16_t)(st >> 16) & (uint16_t)~PAD_START & (uint16_t)~PAD_SELECT;
            st = st * 1664525u + 1013904223u;
            if (opt.fuzz_start && (st >> 24) == 7)
                fb |= PAD_START;
            for (int i = 0; i < 4; i++) {
                st = st * 1664525u + 1013904223u;
                f[i] = (uint8_t)(st >> 24);
            }
            f[1] = (uint8_t)(f[1] / 2); /* bias towards walking forward */
        }
        b |= fb;
        lx = f[0], ly = f[1], rx = f[2], ry = (uint8_t)(0x60 + f[3] / 4);
    }
    bool pad_confirm = false, stick_selection = false, deck_input = false;
    bool menu_accept = false, menu_back = false, menu_click = false;
    bool live = g_modern_controls && !movie_inset() && stage4_is_gameplay_live();
    if (g_modern_controls && opt.npresses) {
        for (int i = 0; i < opt.npresses; ++i) {
            if (g_frame < opt.presses[i].frame || g_frame >= opt.presses[i].frame + opt.presses[i].len) continue;
            menu_accept |= opt.presses[i].menu_accept;
            menu_click |= opt.presses[i].menu_click;
            menu_back |= opt.presses[i].menu_back;
            /* Script the default Escape binding as well as the PC
             * shortcut, including the live side of a pause edge. */
            if (opt.presses[i].menu_back) b |= PAD_START;
        }
    }
    if (!opt.headless && !opt.window_test) {
        /* keyboard, mouse buttons and controller through the bindings
         * from the launcher's Controls page (defaults in settings.c) */
        InputState in;
        input_read(&g_cfg, g_pad, g_mouse_captured ? g_mouse_buttons : 0, live, &in);
        static const bool no_keys[SDL_SCANCODE_COUNT] = {0};
        deck_input = in.deck_input;
        const bool *kb = deck_input ? no_keys : SDL_GetKeyboardState(NULL);
        if (deck_input) {
            g_mouse_buttons = 0;
            g_mouse_dx = g_mouse_dy = 0;
            g_s4_wheel_accum = 0;
        }
        bool modern_pad = modern_pad_active(&g_cfg);
        if (!modern_pad && overlay_combo())
            in.buttons &= (uint16_t)~(PAD_SELECT | PAD_START);
        if (!modern_pad && g_automap_enabled && map_combo(&map))
            in.buttons &= (uint16_t)~(PAD_SELECT | PAD_DOWN);
        if (g_input_hold) {
            g_input_hold = in.buttons || in.any_pad || in.accept || in.back ||
                           input_enter_held(kb) || g_mouse_buttons;
            if (g_input_hold) {
                memset(&in, 0, sizeof in);
                in.lx = in.ly = in.rx = in.ry = 128;
            }
        }
        static bool overlay_held;
        if (in.held[ACT_OVERLAY] && !overlay_held) g_overlay_want = true;
        overlay_held = in.held[ACT_OVERLAY];
        static WheelFocus focus;
        bool wheel_open = false;
        if (live && g_wheels_enabled && !g_input_hold) {
            s4_ww |= in.held[ACT_WEAPON_WHEEL] || kb[SDL_SCANCODE_Q];
            s4_iw |= in.held[ACT_ITEM_WHEEL] || kb[SDL_SCANCODE_TAB];
            if (s4_ww && s4_iw) s4_iw = false;
            wheel_open = s4_ww || s4_iw;
            input_wheel_focus(&focus, &in, wheel_open);
            pad_confirm = focus.confirm;
        } else focus = (WheelFocus){0};
        b |= in.buttons;
        if (in.lx != 0x80) lx = in.lx;
        if (in.ly != 0x80) ly = in.ly;
        if (in.rx != 0x80) rx = in.rx;
        if (in.ry != 0x80) ry = in.ry;
        sprint |= (g_sprint_enabled || g_modern_controls) && in.sprint;
        g_turbo = in.fast_forward;
        static bool qs_held, ql_held;
        if (g_cfg.quick_save && in.quick_save && !qs_held)
            quick_request(false);
        if (g_cfg.quick_save && in.quick_load && !ql_held)
            quick_request(true);
        qs_held = in.quick_save;
        ql_held = in.quick_load;
        static bool map_held;
        map |= in.map;
        if (g_automap_enabled && map && !map_held)
            g_map_open = !g_map_open;
        map_held = map;
        if (g_mouse_captured && g_cfg.mouse_look)
            mdx += g_mouse_dx, mdy += g_mouse_dy;
        /* Native pad motion is independent of desktop mouse capture.
         * deck_input has already discarded Steam's duplicate mouse events. */
        float touch_dx, touch_dy;
        input_deck_motion(&g_deck_touch, &in, live && g_mouse_look && !g_input_hold &&
                          !g_overlay_want && SDL_GetKeyboardFocus() == g_win &&
                          !(SDL_GetModState() & SDL_KMOD_ALT), wheel_open, &touch_dx, &touch_dy);
        if (!wheel_open) mdx += touch_dx, mdy += touch_dy;
        wheel_dx = g_mouse_dx + touch_dx;
        wheel_dy = g_mouse_dy + touch_dy;
        g_mouse_dx = g_mouse_dy = 0;
        if (g_modern_controls && !g_input_hold) {
            sprint |= kb[SDL_SCANCODE_LSHIFT] || kb[SDL_SCANCODE_RSHIFT];
            if (!wheel_open) {
                s4_int |= in.held[ACT_INTERACT] || kb[SDL_SCANCODE_E];
                s4_rel |= in.held[ACT_RELOAD] || kb[SDL_SCANCODE_R];
                s4_fl  |= in.held[ACT_FLASHLIGHT] || kb[SDL_SCANCODE_F];
                s4_quick |= in.held[ACT_USE_ITEM];
                for (int k = 0; k < 8; k++)
                    if (kb[SDL_SCANCODE_1 + k]) s4_direct_wpn = k + 1;
            }
            /* In live gameplay, prevent modern PC keys from simultaneously firing legacy PS1 bindings */
            if (live) {
                if (kb[SDL_SCANCODE_E])   b &= (uint16_t)~PAD_CIRCLE;
                if (kb[SDL_SCANCODE_R])   b &= (uint16_t)~PAD_L1;
                if (kb[SDL_SCANCODE_Q])   b &= (uint16_t)~PAD_L2;
                if (kb[SDL_SCANCODE_F])   b &= (uint16_t)~PAD_R2;
                if (kb[SDL_SCANCODE_TAB]) b &= (uint16_t)~PAD_SELECT;
                if (wheel_open) {
                    mdx = mdy = 0;
                    if (focus.stick) {
                        wheel_dx = focus.x;
                        wheel_dy = focus.y;
                        stick_selection = true;
                    }
                }
            } else {
                menu_accept |= in.accept || input_enter_held(kb) || kb[SDL_SCANCODE_SPACE];
                menu_back |= in.back || kb[SDL_SCANCODE_ESCAPE] || kb[SDL_SCANCODE_BACKSPACE];
                menu_click |= !deck_input && (g_mouse_buttons & SDL_BUTTON_LMASK) != 0u;
                if (kb[SDL_SCANCODE_W]) b |= PAD_UP;
                if (kb[SDL_SCANCODE_S]) b |= PAD_DOWN;
                if (kb[SDL_SCANCODE_A]) b |= PAD_LEFT;
                if (kb[SDL_SCANCODE_D]) b |= PAD_RIGHT;
            }
        }
    }
    if (g_modern_controls) {
        if (live) {
            /* Keep a held Space, Enter or fire button owned by gameplay
             * through the handoff. Escape still works on either side. */
            const bool *keys = (opt.headless || opt.window_test || deck_input) ? NULL : SDL_GetKeyboardState(NULL);
            menu_accept |= keys && (input_enter_held(keys) || keys[SDL_SCANCODE_SPACE]);
            menu_click |= keys && (g_mouse_buttons & SDL_BUTTON_LMASK);
            menu_held = menu_accept ? KEY_ACCEPT : menu_click ? KEY_CLICK : KEY_NONE;
            menu_latched = 0;
        } else menu_input(&b, menu_accept, menu_back, menu_click);
        /* Space can be both menu confirm and the physical Cross binding.
         * During an attachment the live flag rises before the guest gives
         * the body back. Let dialogs receive confirmation but never turn a
         * hold that began there into a fresh crouch on the first live tick. */
        uint32_t actor = mem_r32(rg(0x800A49E8u)) & 0x1fffffu;
        bool scripted = false;
        if (g_region == REGION_USA && actor >= 0x10000 && actor <= 0x1ffe00) {
            unsigned stance = mem_r8(actor + 0x171);
            scripted = (stance == 9 || stance == 6) &&
                       (mem_r32(actor + 40) & 0x04008000u) == 0x04008000u;
        }
        if (!(b & PAD_CROSS) && !menu_accept && !menu_back)
            cross_owned_by_scene = false;
        else if (!live || scripted)
            cross_owned_by_scene = true;
        /* A release during the animation is also queued as a crouch
         * by the guest. Never deliver the initial press to a locked body. */
        if (scripted || (live && cross_owned_by_scene)) b &= (uint16_t)~PAD_CROSS;
        int steps = g_s4_wheel_accum;
        g_s4_wheel_accum = 0;
        const bool *kb2 = (opt.headless || deck_input) ? NULL : SDL_GetKeyboardState(NULL);
        bool s4_confirm = !opt.headless && !deck_input && (((g_mouse_buttons & SDL_BUTTON_LMASK) != 0u) ||
                                            (kb2 && kb2[SDL_SCANCODE_E]));
        bool s4_use_quick = !opt.headless && (kb2 && kb2[SDL_SCANCODE_G]);
        stage4_feed_input(s4_int, s4_rel, s4_fl, steps, s4_direct_wpn,
                          s4_ww && g_wheels_enabled, s4_iw && g_wheels_enabled, wheel_dx, wheel_dy, s4_wn,
                          s4_confirm || pad_confirm, s4_use_quick || s4_quick, stick_selection);
        /* DualShock motor feedback -> SDL3 gamepad rumble */
        if (g_pad && g_rumble_pct > 0) {
            static uint16_t last_lo = 0, last_hi = 0;
            uint8_t sm = 0, lg = 0;
            pad_get_motors(0, &sm, &lg);
            uint16_t lo = (uint16_t)((uint32_t)lg * 257u * (uint32_t)g_rumble_pct / 100u);
            uint16_t hi = sm ? (uint16_t)(0xFFFFu * (uint32_t)g_rumble_pct / 100u) : 0u;
            if (lo != last_lo || hi != last_hi) {
                SDL_RumbleGamepad(g_pad, lo, hi, 250);
                last_lo = lo;
                last_hi = hi;
            }
        }
    }
    if (g_mouse_look || g_scripted_mouse)
        mouse_look(mdx, mdy);
    static bool start_held;
    bool start = (b & PAD_START) != 0;
    if (g_modern_controls && start && !start_held) movie_skip_intro();
    start_held = start;
    if (g_trace_hud_layout && g_region == REGION_USA) {
        uint32_t p = mem_r32(0x800A49E8u) & 0x1fffffu;
        int stance = p >= 0x10000 && p <= 0x1ffe00 ? (int)mem_r8(p + 0x171) : -1;
        LOGI("input", "%ld %04x %d %d", g_frame, b, live, stance);
    }
    pad_set_buttons(0, b);
    pad_set_analog(0, rx, ry, lx, ly);
    g_sprint = (g_sprint_enabled || g_modern_controls) && sprint;
}

/* ------------------------------------------------------------------ */
/* platform hooks                                                      */

static FILE *g_wav;
static uint32_t g_wav_frames;
/* Monotonic stream counters for a continuous run, independent of quick loads. */
static uint64_t g_mixed_frames, g_dropped_frames;

static void wav_header(FILE *f, uint32_t frames) {
    uint32_t data = frames * 4;
    uint8_t h[44] = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E',
                     'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 2, 0,
                     0x44, 0xAC, 0, 0, 0x10, 0xB1, 2, 0, 4, 0, 16, 0,
                     'd', 'a', 't', 'a', 0, 0, 0, 0};
    uint32_t riff = 36 + data;
    memcpy(h + 4, &riff, 4);
    memcpy(h + 40, &data, 4);
    fseek(f, 0, SEEK_SET);
    fwrite(h, 1, 44, f);
}

static void wav_close(void) {
    if (g_wav) {
        wav_header(g_wav, g_wav_frames);
        fclose(g_wav);
        g_wav = NULL;
    }
}

static void queue_audio(const int16_t *stereo, int frames) {
    /* keep latency bounded: drop if more than ~150 ms queued */
    if (SDL_GetAudioStreamQueued(g_audio) > 44100 * 4 * 15 / 100 ||
        !SDL_PutAudioStreamData(g_audio, stereo, frames * 4)) {
        if (opt.trace_av)
            g_dropped_frames += (unsigned)frames;
    }
}

static void flush_audio(void) {
    if (g_pending_frames) {
        queue_audio(g_pending_audio, g_pending_frames);
        g_pending_frames = 0;
    }
}

void platform_audio_push(int16_t *src, int frames) {
    if (opt.trace_av)
        g_mixed_frames += (unsigned)frames;
    /* The SPU hands off a private, disposable block of stereo frames. */
    flashlight_sfx_mix(src, frames);
    if (g_wav) {
        fwrite(src, 4, (size_t)frames, g_wav);
        g_wav_frames += (uint32_t)frames;
    }
    if (!g_audio || g_turbo || movie_external())
        return;
    if (!g_legacy_60 || !g_legacy_active || frames >= 256) {
        flush_audio();
        queue_audio(src, frames);
        return;
    }
    if (g_pending_frames + frames > 256)
        flush_audio();
    memcpy(g_pending_audio + 2 * g_pending_frames, src, (size_t)frames * 4);
    g_pending_frames += frames;
    if (g_pending_frames == 256)
        flush_audio();
}

/* Keep the audio queue near a target latency by nudging the playback rate.
 * This absorbs the small difference between the PS1 refresh (59.83 Hz) and
 * the display refresh when vsync paces emulation, without drops or clicks. */
static void audio_rate_control(void) {
    if (!g_audio)
        return;
    const float target = (movie_external() ? 48000.0f : 44100.0f) * 4.0f * 0.06f; /* ~60 ms */
    float queued = (float)SDL_GetAudioStreamQueued(g_audio);
    if (g_refill_audio) {
        if (queued >= 0 && queued < 44100 * 4 * 45 / 1000)
            return;
        g_refill_audio = false;
        if (!SDL_ResumeAudioStreamDevice(g_audio))
            LOGW("audio", "could not resume after restore: %s", SDL_GetError());
    }
    float ratio = 1.0f + (queued - target) / target * 0.01f;
    if (ratio < 0.98f) ratio = 0.98f;
    if (ratio > 1.02f) ratio = 1.02f;
    SDL_SetAudioStreamFrequencyRatio(g_audio, ratio);
}

/* SDL's own log (e.g. why a GPU backend was rejected) goes where ours goes:
 * the console, or AlienResurrectionReborn.log on Windows */
static void SDLCALL sdl_log_output(void *ud, int category, SDL_LogPriority prio, const char *msg) {
    (void)ud, (void)category, (void)prio;
    fprintf(stderr, "[SDL] %s\n", msg);
}

/* No usable GPU API: tell the player instead of quitting silently. */
void platform_show_gpu_error(SDL_Window *win) {
    char text[1400];
    snprintf(text, sizeof text,
#ifdef __APPLE__
             ARLE_TITLE " needs a Mac with Metal graphics, and no Metal device "
             "could be opened.\n\n"
             "Start it from Terminal to see the details."
#elif defined(_WIN32)
             ARLE_TITLE " needs a graphics card with Vulkan or Direct3D 12 "
             "support, and neither could be used.\n\n"
             "Update the graphics driver. In a virtual machine, make sure 3D "
             "acceleration is enabled.\n\n"
             "Details are in AlienResurrectionReborn.log in:\n%s", platform_data_dir()
#else
             ARLE_TITLE " needs a Vulkan graphics driver, and none could be "
             "used.\n\n"
             "Install your distribution's Vulkan driver (Mesa: mesa-vulkan-drivers or "
             "vulkan-radeon / vulkan-intel; NVIDIA: the proprietary driver). In a "
             "virtual machine, make sure 3D acceleration is enabled.\n\n"
             "Start it from a terminal to see the details."
#endif
    );
    LOGE("main", "no usable GPU device");
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, ARLE_TITLE, text, win);
}

const char *platform_data_dir(void) {
    static char dir[1024];
    if (!dir[0]) {
        if (!opt.save_dir) {
            extern bool migrate_profile(const char *parent);
            char *base = SDL_GetPrefPath(NULL, "");
            bool ok = base && *base && migrate_profile(base);
            SDL_free(base);
            if (!ok) {
                SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, ARLE_TITLE,
                    "Unable to import the previous profile. Check free space and permissions. "
                    "Your original saves are still in " ARLE_PREVIOUS_ID ".", NULL);
                exit(1);
            }
        }
        char *pref = opt.save_dir ? NULL : SDL_GetPrefPath(NULL, ARLE_ID);
        const char *path = opt.save_dir ? opt.save_dir : pref;
        if (!path || !*path || SDL_strlcpy(dir, path, sizeof dir) >= sizeof dir) {
            fprintf(stderr, ARLE_TITLE ": invalid data directory\n");
            exit(1);
        }
        SDL_free(pref);
        size_t n = strlen(dir);
        if (n > 1 && (dir[n - 1] == '/' || dir[n - 1] == '\\'))
            dir[n - 1] = 0;
    }
    return dir;
}

bool platform_should_quit(void) { return g_quit; }

/* Keep the script log on the guest timebase for reproducible comparisons.
 * In a window an overloaded machine must not report full speed. */
static void fps_tick(void) {
    long frames = g_frame - g_fps_frame;
    uint64_t now = opt.headless ? 0 : SDL_GetTicksNS();
    if (!opt.headless && !g_fps_ns) {
        g_fps_ns = now;
        g_fps_flips = g_gpu_flip_counter;
        g_fps_fields = g_demo_fields;
        g_fps_frame = g_frame;
        return;
    }
    if (opt.headless ? frames < 60 : now - g_fps_ns < 1000000000ull)
        return;
    double seconds = opt.headless ? frames / FRAME_HZ : (now - g_fps_ns) * 1e-9;
    double fps = (double)(g_gpu_flip_counter - g_fps_flips) / seconds;
    double extra = (double)(g_demo_fields - g_fps_fields) / seconds;
    g_fps_ns = now;
    g_fps_flips = g_gpu_flip_counter;
    g_fps_fields = g_demo_fields;
    g_fps_frame = g_frame;
    if (opt.headless) {
        LOGI("fps", "frame %ld: game %.1f fps, rendered %.1f fps", g_frame, fps, fps + extra);
    } else {
        char t[128];
        double speed = 100.0 * frames / (seconds * FRAME_HZ);
        if (extra > 0)
            snprintf(t, sizeof t, ARLE_TITLE " - %.0f fps (%.0f game, %.0f%% speed)",
                     fps + extra, fps, speed);
        else
            snprintf(t, sizeof t, ARLE_TITLE " - %.0f fps (%.0f%% speed)", fps, speed);
        SDL_SetWindowTitle(g_win, t);
    }
}

/* Microseconds on the host. Include fence waits in presentation.
 * Never feed the readings back to the guest or pace a headless run. */
static void trace_perf(uint64_t before) {
    uint64_t after = SDL_GetTicksNS();
    RenderPerf stats = render_perf();
    if (g_frame_end_ns) {
        LOGI("perf", "%ld %llu %llu %llu %u %u %u %u %u %u %u %u",
             g_frame, (unsigned long long)((before - g_frame_end_ns) / 1000),
             (unsigned long long)((after - before) / 1000),
             (unsigned long long)g_gpu_flip_counter, stats.passes, stats.draws,
             stats.uploads, stats.evictions, stats.cache_kb,
             g_region == REGION_USA ? mem_r8(0xa488a) : 0, g_cycle_scale, stats.deferred);
    }
    if (opt.window_test && g_win && (g_frame == 10 || g_frame % 300 == 0)) {
        int w=0, h=0;
        SDL_GetWindowSizeInPixels(g_win,&w,&h);
        LOGI("target", "%ld %d %d %d", g_frame, w, h,
             !!(SDL_GetWindowFlags(g_win) & SDL_WINDOW_FULLSCREEN));
    }
    if (!opt.headless)
        LOGI("present", "%ld %u %u %u %u %u %u %u", g_frame, stats.prepare_us, stats.light_us,
             stats.scene_us, stats.acquire_us, stats.display_us, stats.submit_us, stats.fence_us);
    if (opt.headless) g_frame_end_ns = after;
}

/* ------------------------------------------------------------------ */
/* settings that apply while the game runs                             */

static uint32_t cycle_scale_for(int cpu_pct) {
    uint32_t s = (uint32_t)(32 * 100 / (cpu_pct < 50 ? 50 : cpu_pct));
    return s < 1 ? 1 : s;
}

static float settings_aspect(const Settings *c) {
    return c->widescreen ? (float)c->aspect_w / (float)c->aspect_h : 4.0f / 3.0f;
}

static void apply_extras(const Settings *c) {
    g_sprint_enabled = c->sprint;
    if (!g_sprint_enabled)
        g_sprint = false;
    g_mouse_look = c->mouse_look;
    g_scripted_mouse = opt.nmice > 0;
    if (!g_mouse_look) {
        g_mouse_buttons = 0;
        g_mouse_dx = g_mouse_dy = 0;
        g_cam_mouse_x = g_cam_mouse_y = 0;
        g_cam_mouse_age = 0;
    }
    g_extra_ammo = c->extra_ammo;
    g_limit_flashes = c->limit_flashes;
    g_automap_enabled = c->automap;
    if (!c->automap)
        g_map_open = false;
}

static void apply_camera(const Settings *c) {
    g_stick_direct = c->stick_direct;
    g_modern_pad_look = modern_pad_active(c);
    g_invert_stick_y = c->invert_stick_y;
    g_cam_stick_speed = c->stick_speed;
    g_stick_dead_zone = c->stick_dead_zone;
    g_cam_stick_curve = g_stick_curves[c->stick_curve].exponent;
}

static void load_texture_packs(void);

static void set_display_rate(float hz) {
    // At 120 Hz, the NTSC timer would periodically hold a 60 fps game
    // image for three refreshes instead of two. Use an integral divisor
    // only on matching displays and only for enhanced gameplay.
    unsigned divisor = hz > 0.0f ? (unsigned)(hz / 60.0f + 0.5f) : 0;
    g_divided_frame_ns = divisor >= 2 && fabsf(hz / divisor - 60.0f) < 0.10f
        ? (uint64_t)(1e9*divisor/hz) : 0;
    // On the OLED Deck the NTSC timer drifts through the 3:2 cadence.
    // Keep the two-frame queue and normal Linux sleep. Do not request
    // the extra frame or precise waits used for integer divisors.
    g_three_two_ns = fabsf(hz - 90.0f) < 0.15f ? (uint64_t)(1.5e9 / hz) : 0;
    g_vsync_paced = hz > 58.5f && hz < 61.5f;
    g_frame_ns = g_vsync_paced ? (uint64_t)(1e9 / hz) : (uint64_t)FRAME_NS;
    g_next_frame_ns = 0;
}

static void update_pacing(bool vsync) {
    const SDL_DisplayMode *dm = g_win && vsync ? SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(g_win)) : NULL;
    set_display_rate(dm ? dm->refresh_rate : 0.0f);
    render_sync_frame_queue(g_divided_frame_ns != 0);
}

static void commit_video(void) {
    if (opt.software) return;
    if (!render_reconfigure(g_cfg.internal_scale, &g_cfg.video)) {
        LOGW("overlay", "Cannot allocate the requested video settings, restoring working values");
        g_applied.internal_scale = g_saved.internal_scale = g_cfg.internal_scale = g_overlay_info.running_scale;
        g_applied.video = g_saved.video = g_cfg.video = g_overlay_info.running_video;
        render_live_video(&g_cfg.video, g_cfg.vsync);
        settings_save(&g_saved, settings_path());
    }
    opt.render_scale = g_overlay_info.running_scale = g_cfg.internal_scale;
    g_overlay_info.running_video = g_cfg.video;
    g_overlay_info.running_world = g_cfg.pgxp_world;
    g_overlay_info.running_depth = g_cfg.pgxp_depth;
    g_overlay_info.running_vsync = g_cfg.vsync;
}

static void apply_precision(const Settings *s) {
    if (g_pgxp_cpu != s->pgxp_cpu || g_pgxp_cache != s->pgxp_cache)
        pgxp_reset();
    g_pgxp_cpu = s->pgxp_cpu;
    g_pgxp_depth = s->pgxp_depth;
    g_pgxp_world = g_pgxp_cpu && s->pgxp_world;
    g_pgxp_cache = s->pgxp_cache;
    g_pgxp_cull = s->pgxp_cull;
    g_pgxp_tolerance = s->pgxp_tolerance;
}

static void apply_legacy_features(const Settings *c, bool live) {
    bool want_hd_text = c->hd_text && !opt.software;
    static bool locale_ready;
    bool want_controls = c->modern_controls;
    bool want_hud = c->modern_hud && !opt.software;
    bool want_lighting = c->modern_lighting && c->pgxp && !opt.software;
    LocPlatform want_plat = (c->prompt_style == 1) ? LOC_PLAT_XBOX :
                            (c->prompt_style == 2) ? LOC_PLAT_PS :
                            (c->prompt_style == 3) ? LOC_PLAT_SWITCH : LOC_PLAT_PC;
    const char *want_lang = c->loc_lang[0] ? c->loc_lang : "en";

    bool need_locale = (want_hd_text || want_controls || want_hud);
    bool locale_changed = !locale_ready || (!live) ||
                          (strcmp(g_hd_text_lang, want_lang) != 0) ||
                          (g_hd_text_plat != want_plat) ||
                          (want_hd_text && !g_hd_text_enabled);

    g_hd_text_enabled = want_hd_text;
    snprintf(g_hd_text_lang, sizeof g_hd_text_lang, "%s", want_lang);
    g_hd_text_plat = want_plat;
    if (live && want_controls != g_modern_controls) {
        flashlight_sfx_stop();
        stage4_reset();
    }
    g_modern_controls = want_controls;
    g_modern_hud = want_hud;
    g_crosshair = c->crosshair;
    g_modern_lighting = want_lighting;
    g_disable_reflections = !c->reflections;
    g_disable_traced_reflections = !c->traced_reflections;
    g_color_grading = want_lighting && c->color_grading;
    bool advanced = want_lighting && c->contrast_lighting;
    g_path_tracing = advanced && c->path_tracing;
    g_dynamic_shadows = want_lighting && c->dynamic_shadows;
    g_path_shadows = g_dynamic_shadows && g_path_tracing && c->path_shadows;
    g_ray_tracing = advanced && (c->ray_tracing || c->path_tracing);
    g_lens_flares = want_lighting && c->lens_flares;
    g_contrast_lighting = want_lighting && c->contrast_lighting;
    RebornEffects effects = advanced ? c->effects : reborn_effects(false);
    effects.recessed_grilles &= g_dynamic_shadows;
    render_set_effects(effects);
    if (!want_hd_text && !want_hud)
        hd_text_clear_all();

    if (locale_changed)
        locale_ready = need_locale && hd_text_init_locale(g_hd_text_lang, g_hd_text_plat);
    if (!locale_ready) {
        g_hd_text_enabled = g_modern_hud = false;
        hd_text_clear_all();
    }
    // If HD text was off while the level loaded, the TUK hook was
    // inactive. Recover the already-fixed tables when opting in via F2.
    if (live && g_hd_text_enabled && locale_changed)
        hd_text_scan_loaded_banks();
    if (locale_ready) hd_text_gamepad_icons(c);
    g_wheels_enabled = locale_ready && !opt.software;
    if (want_controls)
        g_sprint_pct = (c->sprint_pct >= 140) ? c->sprint_pct : 185;
    else
        g_sprint_pct = c->sprint ? c->sprint_pct : 100;
}

static void apply_live(void) {
    Settings active = g_cfg;
    settings_gate_extras(&active);
    Settings *c = &active, *a = &g_applied;
    if (c->audio_mode != a->audio_mode ||
        (settings_profile(c)==PRESET_VANILLA) != (settings_profile(a)==PRESET_VANILLA))
        spu_set_mix(settings_profile(c)==PRESET_VANILLA ? 0 : c->audio_mode,trace_spatial);
    apply_precision(c);
    render_update_color(&c->color);
    if (!render_live_video(&c->video, c->vsync)) {
        LOGW("overlay", "VSync change failed: %s", SDL_GetError());
        c->vsync = g_cfg.vsync = g_saved.vsync = a->vsync;
        settings_save(&g_saved, settings_path());
    }
    if (c->vsync != a->vsync) {
        opt.no_vsync = !c->vsync;
        update_pacing(c->vsync);
    }
    apply_extras(c);
    if (c->use_modern_pad != a->use_modern_pad || memcmp(c->modern_pad, a->modern_pad, sizeof c->modern_pad) ||
        c->hd_text != a->hd_text || strcmp(c->loc_lang, a->loc_lang) != 0 ||
        c->prompt_style != a->prompt_style || c->modern_controls != a->modern_controls ||
        c->modern_hud != a->modern_hud || c->crosshair != a->crosshair || c->pgxp != a->pgxp || c->modern_lighting != a->modern_lighting ||
        c->reflections != a->reflections || c->traced_reflections != a->traced_reflections || c->color_grading != a->color_grading || c->ray_tracing != a->ray_tracing ||
        c->path_tracing != a->path_tracing || c->dynamic_shadows != a->dynamic_shadows || c->path_shadows != a->path_shadows ||
        !same_effects(c->effects, a->effects) ||
        c->contrast_lighting != a->contrast_lighting || c->lens_flares != a->lens_flares) {
        apply_legacy_features(c, true);
        LOGI("overlay", "Reborn features: hd_text=%d lang=%s prompts=%d controls=%d hud=%d lighting=%d contrast=%d flares=%d",
             (int)g_hd_text_enabled, g_hd_text_lang, (int)g_hd_text_plat,
             (int)g_modern_controls, (int)g_modern_hud, (int)g_modern_lighting, (int)g_contrast_lighting, (int)g_lens_flares);
    }
    if (c->pgxp != a->pgxp) {
        bool on = c->pgxp && !opt.software;
        if (on && !g_pgxp)
            pgxp_reset();
        g_pgxp = on;
        opt.no_pgxp = !c->pgxp;
        LOGI("overlay", "precision geometry %s", on ? "on" : "off");
    }
    if (c->widescreen != a->widescreen || c->aspect_w != a->aspect_w ||
        c->aspect_h != a->aspect_h) {
        opt.aspect = settings_aspect(c);
        if (!opt.software)
            ws_configure(opt.aspect);
        if (c->widescreen)
            LOGI("overlay", "widescreen %d:%d", c->aspect_w, c->aspect_h);
        else
            LOGI("overlay", "widescreen off (4:3)");
    }
    if (c->smooth != a->smooth) {
        opt.smooth = c->smooth;
        render_set_smooth(c->smooth);
        LOGI("overlay", "smooth scaling %s", c->smooth ? "on" : "off");
    }
    if (c->fullscreen != a->fullscreen) {
        SDL_SetWindowFullscreen(g_win, c->fullscreen);
        LOGI("overlay", "fullscreen %s", c->fullscreen ? "on" : "off");
    }
    if (c->show_fps != a->show_fps) {
        opt.show_fps = c->show_fps;
        if (!c->show_fps)
            SDL_SetWindowTitle(g_win, ARLE_TITLE);
        LOGI("overlay", "frame rate display %s", c->show_fps ? "on" : "off");
    }
    if (c->sprint != a->sprint || c->sprint_pct != a->sprint_pct) {
        g_sprint_pct = c->modern_controls ? ((c->sprint_pct >= 140) ? c->sprint_pct : 185)
                                          : (c->sprint ? c->sprint_pct : 100);
        LOGI("overlay", "sprint speed %d%%", g_sprint_pct);
    }
    if (c->hd_textures != a->hd_textures) {
        load_texture_packs();
        LOGI("overlay", "HD textures %s", c->hd_textures ? "on" : "off");
    }
    if (c->infinite_flashlight != a->infinite_flashlight) {
        g_infinite_flashlight = c->infinite_flashlight;
        LOGI("overlay", "infinite flashlight %s", c->infinite_flashlight ? "on" : "off");
    }
    if (c->fov != a->fov) {
        camera_set_fov(c->fov);
        LOGI("overlay", "field of view %d", c->fov);
    }
    if (c->view_distance != a->view_distance) {
        g_view_distance_pct = c->view_distance;
        LOGI("overlay", "view distance %d%%", c->view_distance);
    }
    if (c->enemy_damage_pct != a->enemy_damage_pct ||
        memcmp(c->enemy_damage_group_pct, a->enemy_damage_group_pct,
               sizeof c->enemy_damage_group_pct)) {
        g_enemy_damage_pct = c->enemy_damage_pct;
        memcpy(g_enemy_damage_group_pct, c->enemy_damage_group_pct,
               sizeof g_enemy_damage_group_pct);
        char buf[256];
        int n = snprintf(buf, sizeof buf, "all %d%%", c->enemy_damage_pct);
        for (int g = 0; g < DMG_GROUP_COUNT && n < (int)sizeof buf; g++)
            n += snprintf(buf + n, sizeof buf - (size_t)n, ", %s %d%%", g_enemy_groups[g].id,
                          c->enemy_damage_group_pct[g]);
        LOGI("overlay", "enemy damage: %s", buf);
    }
    if (c->cpu_pct != a->cpu_pct || c->legacy_60 != a->legacy_60 ||
        c->legacy_balance != a->legacy_balance) {
        legacy_configure(c->legacy_60, c->legacy_balance, cycle_scale_for(c->cpu_pct));
        LOGI("overlay", "emulated CPU speed %d%%", c->cpu_pct);
    }
    render_sync_frame_queue(g_divided_frame_ns != 0);
    if (c->mouse_look != a->mouse_look || c->mouse_sens != a->mouse_sens) {
        opt.mouse_sens = c->mouse_sens;
        LOGI("overlay", "mouse look %s, sensitivity %.1f", c->mouse_look ? "on" : "off",
             (double)c->mouse_sens);
    }
    if (modern_pad_active(c) != modern_pad_active(a) || c->invert_stick_y != a->invert_stick_y ||
        c->stick_direct != a->stick_direct || c->stick_speed != a->stick_speed ||
        c->stick_dead_zone != a->stick_dead_zone || c->stick_curve != a->stick_curve) {
        apply_camera(c);
        LOGI("overlay", "sticks: %s, dead zone %d%%; camera stick speed %d%%, curve %s",
             c->stick_direct ? "responsive" : "original", c->stick_dead_zone, c->stick_speed,
             g_stick_curves[c->stick_curve].id);
    }
    if (memcmp(c->key, a->key, sizeof c->key) || memcmp(c->pad, a->pad, sizeof c->pad) ||
        memcmp(c->modern_pad, a->modern_pad, sizeof c->modern_pad))
        LOGI("overlay", "bindings changed");
    if (memcmp(c, a, sizeof *c))
        overrides_refresh();
    *a = *c;
}

/* ------------------------------------------------------------------ */
/* scripted overlay testing (--overlay-keys / --overlay-shot)          */

static void script_parse(const char *v) {
    char buf[2048];
    snprintf(buf, sizeof buf, "%s", v);
    char *colon = strchr(buf, ':');
    if (!colon) {
        fprintf(stderr, "bad --overlay-keys %s (use FRAME:KEY,KEY,...)\n", v);
        exit(1);
    }
    *colon = 0;
    g_script.start = atol(buf);
    for (char *tok = strtok(colon + 1, ","); tok; tok = strtok(NULL, ",")) {
        if (g_script.n >= (int)(sizeof g_script.tok / sizeof g_script.tok[0]))
            break;
        typeof(g_script.tok[0]) *t = &g_script.tok[g_script.n++];
        if (!strncmp(tok, "WAIT", 4)) {
            t->kind = TOK_WAIT;
            t->arg = tok[4] ? atoi(tok + 4) : 1;
        } else if (!strcmp(tok, "AUDIO")) {
            t->kind = TOK_AUDIO;
        } else if (!strcmp(tok, "SCALE")) {
            t->kind = TOK_SCALE;
        } else if (!strcmp(tok, "MSAA")) {
            t->kind = TOK_MSAA;
        } else if (!strcmp(tok, "VIDEO")) {
            t->kind = TOK_VIDEO;
        } else if (!strcmp(tok, "SHOT")) {
            t->kind = TOK_SHOT;
        } else if (!strncmp(tok, "pad:", 4)) {
            t->kind = TOK_PAD;
            t->arg = 3;
            char *len = strchr(tok + 4, ':');
            if (len) {
                *len = 0;
                t->arg = atoi(len + 1) < 1 ? 1 : atoi(len + 1);
            }
            for (char *p = tok + 4; p;) {
                char *plus = strchr(p, '+');
                if (plus)
                    *plus = 0;
                SDL_GamepadButton gb = SDL_GetGamepadButtonFromString(p);
                if (gb == SDL_GAMEPAD_BUTTON_INVALID) {
                    fprintf(stderr, "unknown controller button '%s' in --overlay-keys\n", p);
                    exit(1);
                }
                t->code |= 1 << gb;
                p = plus ? plus + 1 : NULL;
            }
            g_script.uses_pad = true;
        } else {
            t->kind = TOK_KEY;
            t->code = (int)SDL_GetScancodeFromName(tok);
            if (t->code == SDL_SCANCODE_UNKNOWN) {
                fprintf(stderr, "unknown key '%s' in --overlay-keys\n", tok);
                exit(1);
            }
        }
    }
}

/* A virtual controller driven by the "pad:" tokens. */
static SDL_JoystickID script_attach_pad(void) {
    SDL_VirtualJoystickDesc d;
    SDL_INIT_INTERFACE(&d);
    d.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    d.naxes = SDL_GAMEPAD_AXIS_COUNT;
    d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    d.name = "Scripted test controller";
    SDL_JoystickID id = SDL_AttachVirtualJoystick(&d);
    g_script.vpad = id ? SDL_OpenJoystick(id) : NULL;
    if (!g_script.vpad) {
        LOGW("main", "virtual controller: %s", SDL_GetError());
        return 0;
    }
    /* triggers at rest */
    SDL_SetJoystickVirtualAxis(g_script.vpad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, -32768);
    SDL_SetJoystickVirtualAxis(g_script.vpad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -32768);
    return id;
}

static void write_window_shot(void) {
    uint8_t *rgb;
    int w, h;
    char path[600];
    snprintf(path, sizeof path, "%s_%d.png", opt.overlay_shot ? opt.overlay_shot : "overlay",
             ++g_script.shots);
    if (render_capture_window(&rgb, &w, &h)) {
        png_write_rgb(path, rgb, w, h);
        free(rgb);
        LOGI("main", "frame %ld: wrote %s", g_frame, path);
    }
}

static bool script_done(void) { return g_script.pos >= g_script.n; }

/* Let only synthetic overlay keys through the silent window test. */
#define SCRIPT_KEYBOARD ((SDL_KeyboardID)0xfffffffeu)
static bool window_test_event(const SDL_Event *e) {
    return !opt.window_test || e->type == SDL_EVENT_QUIT || e->type == SDL_EVENT_WINDOW_CLOSE_REQUESTED ||
           ((e->type == SDL_EVENT_KEY_DOWN || e->type == SDL_EVENT_KEY_UP) &&
            e->key.which == SCRIPT_KEYBOARD);
}

static void script_tick(void) {
    if (script_done() || g_frame < g_script.start)
        return;
    typeof(g_script.tok[0]) *t = &g_script.tok[g_script.pos];
    int k = g_script.tick++;
    bool next = false;
    switch (t->kind) {
    case TOK_KEY:
        if (k <= 1) {
            /* SDL_Event is a union. Clear the full keyboard payload, including
             * the repeat and modifier fields used by the overlay. */
            SDL_Event e;
            SDL_zero(e);
            e.type = k == 0 ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
            e.key.windowID = SDL_GetWindowID(g_win);
            e.key.which = SCRIPT_KEYBOARD;
            e.key.scancode = (SDL_Scancode)t->code;
            e.key.key = SDL_GetKeyFromScancode(e.key.scancode, SDL_KMOD_NONE, false);
            e.key.down = k == 0;
            if (!SDL_PushEvent(&e))
                LOGW("script", "key event rejected at frame %ld: %s", g_frame, SDL_GetError());
        }
        next = k >= 3;
        break;
    case TOK_PAD:
        if (g_script.vpad && (k == 0 || k == t->arg))
            for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT; b++)
                if (t->code & (1 << b))
                    SDL_SetJoystickVirtualButton(g_script.vpad, b, k == 0);
        next = k >= t->arg + 2;
        break;
    case TOK_WAIT:
        next = k + 1 >= t->arg;
        break;
    case TOK_AUDIO:
        if (opt.window_test) g_cfg.audio_mode = (g_cfg.audio_mode+1)%3;
        next = true;
        break;
    case TOK_SCALE:
        if (opt.window_test) g_cfg.internal_scale = g_cfg.internal_scale == 3 ? 2 : 3;
        next = true;
        break;
    case TOK_MSAA:
        if (opt.window_test) g_cfg.video.msaa = g_cfg.video.msaa == 4 ? 0 : 4;
        next = true;
        break;
    case TOK_VIDEO:
        /* Isolated F2 regression fixture. No changes to the saved config. */
        if (opt.window_test) {
            bool high = g_cfg.internal_scale < 3;
            g_cfg.internal_scale = high ? 3 : 1;
            g_cfg.video = (VideoOptions){.msaa = high ? 4 : 0, .texture_filter = high ? TEX_MMPX2 : TEX_POINT,
                .texture_cache = high, .mipmaps = high, .anisotropy = high ? 4 : 0,
                .true_color = high, .dithering = !high, .scaler = high ? SCALE_CUBIC : SCALE_NEAREST,
                .fmv_scaler = high ? SCALE_LINEAR : SCALE_NEAREST, .downsample = high ? DOWN_BOX : DOWN_OFF};
            g_cfg.pgxp_world = g_cfg.pgxp_depth = high;
            g_cfg.vsync = !g_cfg.vsync;
        }
        next = true;
        break;
    case TOK_SHOT:
        /* a few frames after the previous input, so the UI has settled */
        if (k == 6)
            write_window_shot();
        next = k >= 6;
        break;
    }
    if (next) {
        g_script.pos++;
        g_script.tick = 0;
    }
}

/* ------------------------------------------------------------------ */
/* in-game overlay                                                     */

/* a player's own pack, then the one that comes with the port: rules are tried in
 * the order they were loaded */
static void load_texture_packs(void) {
    static bool loaded;
    if (g_texrep_on && !g_cfg.hd_textures)
        texrep_new_frame();
    g_texrep_on = g_cfg.hd_textures;
    if (!g_texrep_on || !g_gpu_ok || loaded)
        return;
    loaded = true;
    if (opt.textures) {
        render_load_texture_pack(opt.textures);
        return;
    }
    char path[1100];
    snprintf(path, sizeof path, "%s/textures", platform_data_dir());
    render_load_texture_pack(path);
    const char *base = SDL_GetBasePath();
    if (base) {
        snprintf(path, sizeof path, "%stextures", base);
        render_load_texture_pack(path);
    }
}

/* a quick save / load message and the map, over the game; the map closes
 * when the player leaves play (pause menu, cutscene) */
static void update_game_overlays(void) {
    if (!g_gpu_ok)
        return;
    AutomapView view;
    g_map_open = g_map_open && automap_view(&view);
    if (g_map_open)
        toast_prepare(g_win, render_gpu_device(), render_ui_format());
    render_set_overlay(toast_frame(g_map_open ? &view : NULL) ? toast_render : NULL);
}

/* Runs the overlay until the player resumes. The emulated machine is
 * paused meanwhile (this runs inside the vblank event), as is the audio;
 * the last game frame stays on screen under the menu. */
static void run_overlay(void) {
    if (!g_gpu_ok || !g_win)
        return;
    if (!overlay_open(g_win, render_gpu_device(), render_ui_format(), &g_cfg, &g_saved,
                      settings_path(), &g_overlay_info)) {
        LOGW("overlay", "cannot open the overlay (no GPU device)");
        return;
    }
    LOGI("overlay", "opened at frame %ld", g_frame);
    bool was_captured = g_mouse_captured;
    release_mouse(false);
    if (g_audio)
        SDL_PauseAudioStreamDevice(g_audio);
    float aspect_before = opt.aspect;
    render_hold_display_aspect(true);
    render_set_overlay(overlay_render);

    int result = OVERLAY_OPEN;
    int idle = 0;
    uint64_t next = SDL_GetTicksNS();
    while (result == OVERLAY_OPEN) {
        script_tick();
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (!window_test_event(&e)) continue;
            switch (e.type) {
            case SDL_EVENT_QUIT:
                result = OVERLAY_QUIT;
                break;
            case SDL_EVENT_GAMEPAD_ADDED:
                if (!g_pad)
                    open_pad(e.gdevice.which);
                break;
            case SDL_EVENT_GAMEPAD_REMOVED:
                if (g_pad && input_pad_id(g_pad) == e.gdevice.which) {
                    close_pad();
                    g_deck_touch.tracking = false;
                }
                break;
            default:
                break;
            }
            if (e.type==SDL_EVENT_WINDOW_HDR_STATE_CHANGED || e.type==SDL_EVENT_WINDOW_DISPLAY_CHANGED)
                render_display_changed();
            overlay_event(&e);
        }
        if (result != OVERLAY_OPEN)
            break;
        if (SDL_GetWindowFlags(g_win) & SDL_WINDOW_MINIMIZED) {
            SDL_Delay(16);
            continue;
        }
        result = overlay_update();
        apply_live();
        /* scripted test runs (--frames) must not hang in a forgotten overlay */
        if (opt.max_frames >= 0 && g_script.n && script_done() && ++idle > 600) {
            LOGW("overlay", "test run: closing the idle overlay");
            result = OVERLAY_RESUME;
        }
        if (result != OVERLAY_OPEN)
            break;
        render_present();
        uint64_t now = SDL_GetTicksNS();
        next += g_frame_ns;
        if (next > now)
            SDL_DelayNS(next - now);
        else if (now - next > 100000000ull)
            next = now;
    }
    overlay_close();
    render_calibration(false);
    render_set_overlay(NULL);
    render_hold_display_aspect(false);
    if (result != OVERLAY_QUIT) commit_video();
    if (result == OVERLAY_QUIT) {
        LOGI("overlay", "quit to desktop");
        exit(0);
    }
    if (result == OVERLAY_QUICK_SAVE || result == OVERLAY_QUICK_LOAD)
        slot_request(overlay_selected_slot(), result == OVERLAY_QUICK_LOAD, overlay_previous_save());
    LOGI("overlay", "resumed");
    if (g_audio && !g_refill_audio)
        SDL_ResumeAudioStreamDevice(g_audio);
    if (was_captured && g_mouse_look) {
        capture_mouse();
    }
    /* a new aspect ratio: reshape the window like at start-up */
    if (opt.aspect != aspect_before && !g_cfg.fullscreen &&
        !(SDL_GetWindowFlags(g_win) & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_FULLSCREEN))) {
        int w, h;
        SDL_GetWindowSize(g_win, &w, &h);
        SDL_SetWindowSize(g_win, (int)((float)h * opt.aspect + 0.5f), h);
    }
    g_input_hold = true;
    g_next_frame_ns = g_frame_end_ns = g_fps_ns = 0; /* no catching up on the paused time */
}

/* Inspect the shared random stream and the animation actually requested.
 * The log uses level ticks so the renderer and boot length do not enter
 * comparisons. This hook observes transfers in the interpreter only. */
static void trace_choice(uint32_t pc) {
    pc &= 0x1fffffffu;
    if ((pc != 0x4f5e0 && pc != 0x4fd8c) || g_region != REGION_USA ||
        !legacy_gameplay())
        return;
    uint32_t tick = mem_r32(0xa49c4);
    uint32_t caller = g_cpu->r[31] & 0x1fffffffu;
    uint32_t index = mem_r32(0xa489c) & 511;
    if (pc == 0x4f5e0) {
        LOGI("roll", "%u %u %u", tick, caller, (index + 1) & 511);
    } else {
        uint32_t object = g_cpu->r[4] & 0x1fffffffu;
        unsigned offset = object - 0x10d1d0;
        if (offset >= 96 * 388 || offset % 388) return;
        LOGI("pick", "%u %u %u %u %u %u %u", tick, caller, offset/388,
             mem_r16(object + 322), g_cpu->r[6], g_cpu->r[7], index);
    }
}

/* Observe the live USA object pool at VBlank. Read only the character
 * records, leaving the inactive slots and level objects alone. */
static void trace_actors(void) {
    for (unsigned i = 0; i < 96; i++) {
        uint32_t o = 0x10d1d0 + i * 388;
        unsigned type = mem_r16(o + 0x142);
        if (!mem_r8(o + 384)) continue;
        if (type == 138 || type == 139) {
            uint32_t player = mem_r32(0xa49e8) & 0x1fffffu;
            uint32_t tpl = mem_r32(o + 124) & 0x1fffffu;
            LOGI("lift", "%ld %u %u %u %d %u %u %u %u %u",
                 g_frame, i, type, mem_r16(o+326), (int16_t)mem_r16(tpl+42),
                 mem_r8(o+369), mem_r8(o+372), mem_r16(player+326),
                 mem_r8(0xa4a08), mem_r8(0xa88e4));
        }
        if (type < 9 || type > 39) continue;
        uint32_t state = mem_r32(o+100) & 0x1fffffffu;
        if (state >= 0x10000 && state <= 0x1fff80) {
            if (type == 18)
                LOGI("egg", "%ld %u %u %u %u %u %u %u", g_frame, i, mem_r8(o+369),
                     mem_r16(o+342), mem_r16(state+20), mem_r16(state+22),
                     mem_r16(state+16), mem_r32(0xa489c));
            if (i == 6 || i == 7 || i == 28 || i == 29)
                LOGI("mind", "%ld %u %u %u %u %u %u %u %u %u %u %u %u", g_frame, i, type,
                     mem_r8(state+2), mem_r8(state+3), mem_r32(state+44),
                     mem_r32(state+72), mem_r16(state+14), mem_r32(0xa489c), mem_r16(state+6),
                     mem_r16(state+8), mem_r16(state+16), mem_r32(state+28));
            if (type == 19 && (i == 12 || i == 13))
                LOGI("face", "%ld %u %u %u %u %u %u %u %u %u %u %u %u %u", g_frame,
                     mem_r8(state+1), mem_r8(state+3), mem_r16(state+8), mem_r16(state+10),
                     mem_r16(state+12), mem_r16(state+14), mem_r16(state+16), mem_r16(state+18),
                     mem_r32(state+24), mem_r32(state+32), i, mem_r32(0xa489c), mem_r8(state+2));
        }
        uint32_t a = mem_r32(o + 0x60) & 0x1fffffffu;
        if (a < 0x10000 || a > 0x1ffbd8) continue;
        LOGI("actor", "%ld %u %u %d %d %d %d %d %d %d %d %d %d %d %u %u %u %u %u %u %u",
             g_frame, i, type, (int16_t)mem_r16(o + 0x148),
             (int32_t)mem_r32(o + 0x30), (int32_t)mem_r32(o + 0x34), (int32_t)mem_r32(o + 0x38),
             (int32_t)mem_r32(o + 0x44), (int32_t)mem_r32(o + 0x48), (int32_t)mem_r32(o + 0x4c),
             (int32_t)mem_r32(o + 0x50), (int32_t)mem_r32(o + 0x54), (int32_t)mem_r32(o + 0x58),
             (int16_t)mem_r16(o + 0x15a), mem_r32(a + 0x3d8), mem_r16(a + 0x3fa),
             mem_r16(a + 0x3fc), mem_r16(a + 0x3fe), mem_r16(a + 0x404),
             mem_r16(a + 0x424), mem_r16(o + 0x3e));
    }
}

static uint64_t g_vblank_ns;
#ifdef _WIN32
uint64_t win32_thread_time_us(void);
void win32_frame_cpu(bool active);
#define frame_thread_time_us win32_thread_time_us
#elif defined(__linux__) && defined(CLOCK_THREAD_CPUTIME_ID)
/* CLOCK_THREAD_CPUTIME_ID excludes time blocked in the driver. This makes
 * the host trace useful on Deck without changing normal frame pacing. */
static uint64_t linux_thread_time_us(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t) != 0) return 0;
    return (uint64_t)t.tv_sec * 1000000 + (uint64_t)t.tv_nsec / 1000;
}
#define frame_thread_time_us linux_thread_time_us
#endif
#ifdef frame_thread_time_us
static uint64_t g_frame_thread_us;
#endif

static void timed_present(void) {
#ifdef _WIN32
    /* Give the simulation thread time to submit the next swapchain
     * image under CPU contention. Leave worker and audio priorities,
     * the process priority class and power settings alone. */
    static bool boosted;
    bool active = g_win && g_legacy_60 && (g_legacy_active || g_legacy_title) && !g_turbo &&
                  !(SDL_GetWindowFlags(g_win) & SDL_WINDOW_MINIMIZED);
    if (active != boosted) {
        if (!SDL_SetCurrentThreadPriority(active ? SDL_THREAD_PRIORITY_HIGH :
                                                 SDL_THREAD_PRIORITY_NORMAL))
            LOGW("main", "thread priority: %s", SDL_GetError());
        win32_frame_cpu(active);
        boosted = active;
    }
#endif
    uint64_t work_end = SDL_GetTicksNS();
    if (g_frame_end_ns)
        cpu_budget_host_time(work_end - g_frame_end_ns);
    if (opt.trace_perf && g_frame_end_ns && g_vblank_ns >= g_frame_end_ns) {
        uint64_t cpu_us = 0;
#ifdef frame_thread_time_us
        uint64_t thread = frame_thread_time_us();
        if (g_frame_thread_us && thread >= g_frame_thread_us) cpu_us = thread - g_frame_thread_us;
#endif
        LOGI("host", "%ld %llu %llu %llu", g_frame,
             (unsigned long long)((g_vblank_ns - g_frame_end_ns) / 1000),
             (unsigned long long)((work_end - g_vblank_ns) / 1000),
             (unsigned long long)cpu_us);
    }
    if (opt.pace_test) render_benchmark();
    else render_present();
    uint64_t submitted=auriga_report_dir ? SDL_GetTicksNS() : 0;
    if (opt.trace_perf) trace_perf(work_end);
    audio_rate_control();
    /* pacing: a timer caps the frame rate (at the display refresh when it is
     * close to the PS1's, so vsync'd presentation never judders; otherwise
     * at the PS1 rate). Under vsync the swapchain wait aligns frames with
     * the refresh; the timer keeps things correct when that wait does not
     * block (occluded window, high-refresh displays). */
    uint64_t now = SDL_GetTicksNS();
    if (!g_next_frame_ns)
        g_next_frame_ns = now;
    bool divided = g_divided_frame_ns && g_legacy_60 && g_legacy_active;
    uint64_t period = divided ? g_divided_frame_ns : g_frame_ns;
    if (g_three_two_ns && g_legacy_60 && g_legacy_active)
        period = g_three_two_ns;
    g_next_frame_ns += period;
    if (g_turbo) {
        g_next_frame_ns = now;
    } else if (g_next_frame_ns > now) {
        // Keep precise waits through the loading prompt on high refresh
        // displays. The disc clock still uses its original field period.
        bool precise = divided || (g_divided_frame_ns && g_legacy_60 && !opt.headless);
#ifdef _WIN32
        // A timer-driven 60 Hz frame can otherwise wake up a scheduler
        // tick late even when both CPU and GPU finished well in time.
        // Keep the same deadline, frame queue and post-wait input sample.
        precise |= !g_vsync_paced && g_legacy_60 && (g_legacy_active || g_legacy_title);
#endif
        if (precise)
            SDL_DelayPrecise(g_next_frame_ns - now);
        else SDL_DelayNS(g_next_frame_ns - now);
    } else if ((g_legacy_active || g_legacy_title) && g_legacy_60 && now - g_next_frame_ns > period) {
        /* After a host stall, leave at most half a refresh of debt.
         * Bursting several presents in a row makes both mouse motion
         * and the audio queue jump. Do not skip any guest updates. */
        g_next_frame_ns = now - period / 2;
    } else if (now - g_next_frame_ns > 100000000ull) {
        g_next_frame_ns = now; /* fell behind: resync */
    }
    uint64_t previous=g_frame_end_ns;
    g_frame_end_ns = SDL_GetTicksNS();
    if(auriga_report_dir && !auriga_capture) {
        uint64_t thread=0;
#ifdef frame_thread_time_us
        uint64_t now_thread=frame_thread_time_us();
        if (g_frame_thread_us && now_thread>=g_frame_thread_us)thread=now_thread-g_frame_thread_us;
#endif
        auriga_report_frame(g_frame,previous,work_end,submitted,g_frame_end_ns,period,thread,render_perf());
    }
#ifdef frame_thread_time_us
    if (opt.trace_perf || auriga_report_dir) g_frame_thread_us = frame_thread_time_us();
#endif
    // The benchmark records every interval in memory. Synchronous logging
    // here would charge terminal / redirected pipe stalls to the next frame.
    if (opt.pace_test || (opt.window_test && !auriga_report_dir))
        LOGI("pace", "%ld %llu %lld", g_frame, (unsigned long long)(g_frame_end_ns/1000),
             ((long long)g_frame_end_ns - (long long)g_next_frame_ns) / 1000);
}

void platform_vblank(void) {
    flush_audio();
    if (opt.trace_perf) g_vblank_ns = SDL_GetTicksNS();
    g_frame++;
    cdrom_section_tick(g_legacy_60 && g_region == REGION_USA);
    if (auriga_show && g_region == REGION_USA) {
        unsigned elapsed=(unsigned)(g_frame-auriga_load);
        unsigned section=auriga_section();
        if(!auriga_shot){
            if(!auriga_load && elapsed==874 && mem_r16(0xa4612)==0x401){
                mem_w16(0xa4612,section);
                mem_w16(0x96bbe,section);
            }
            if(auriga_load && elapsed<180 && mem_r16(0xa4612)==(section==0x201?0x102:(0x100|(section&255)))){
                mem_w16(0xa4612,section);
                mem_w16(0x96bbe,section);
            }
            if(elapsed>=(auriga_load?1100:auriga_pool_active()?1630:2060) && mem_r16(0xa4612)==section && stage4_is_gameplay_live()){
                g_turbo=false;
                g_next_frame_ns=g_frame_end_ns=0;
                if(g_win) SDL_SetWindowTitle(g_win, auriga_report_dir ?
                    ARLE_TITLE " / AURIGA    Benchmark    [Esc] Stop" :
                    ARLE_TITLE " / AURIGA    [Tab] Play    [Space] Pause");
                LOGI("Auriga","begin %04x at %ld",section,g_frame);
                if(auriga_ambush)auriga_ticks=auriga_ambush_start();
                auriga_trace=opt.trace_actors;
                auriga_shot=true;
            }else if(elapsed>2600) fatal("AURIGA could not start section %04x",section);
        }
        if(auriga_shot){
            if(auriga_ticks>=auriga_duration()){
                LOGI("Auriga","end %04x at %ld",section,g_frame);
                if(auriga_single || auriga_chapter==(auriga_stress ? AURIGA_INCIDENT : AURIGA_DIVE)) {
                    if (probe.width) probe_finish();
                    else auriga_report_finish(g_win,&g_applied,FRAME_HZ,!opt.no_vsync,true);
                    exit(0);
                }
                auriga_chapter++;
                if(g_win) SDL_SetWindowTitle(g_win, ARLE_TITLE " / AURIGA    Loading...");
                auriga_load=g_frame;
                auriga_ticks=0;
                auriga_shot=false;
                g_turbo=true;
                // The USA level-complete path loads the following level
                // and its overlays. Pick the destination during its load.
                mem_w16(0xa4612,auriga_section()==0x201 ? 0x101 : 0xff+(auriga_section()&255));
                mem_w16(0xa4610,0);
                mem_w32(0xa4630,3);
                mem_w16(0xa45d6,0x1000);
            }else {
                ++auriga_ticks;
                auriga_place();
            }
        }
    }
    if (auriga_capture) auriga_report_snapshot();
    if (g_gpu_ok && g_region == REGION_USA) {
        DisplayInfo d;
        gpu_display_info(&d);
        bool inset = !d.rgb24 && d.w == 368 && d.h == 240 &&
                     mem_r16(0xa4610)==2 && mem_r8(0xa47a8)==1;
        movie_tick(render_gpu_device(),g_audio,d.enabled && (d.rgb24 || inset) &&
                   settings_profile(&g_cfg) != PRESET_VANILLA,inset,g_turbo);
    }
    if (opt.show_fps)
        fps_tick();
    legacy_vblank();
    stage4_display_tick();
    if (g_trace_controls) {
        DisplayInfo d;
        gpu_display_info(&d);
        Stage4HudState hud;
        stage4_snapshot_hud(&hud);
        LOGI("view", "%ld %d %d %d %d %d %d %d", g_frame, g_ws_wide_display,
             g_ws_enabled, (int)(g_ws_aspect*1000.0f+.5f), d.w, d.h, d.rgb24, movie_inset());
        LOGI("hud", "%ld %llu %u %u %u %u %u %u %u %u %u %d %u %u %u",
             g_frame, (unsigned long long)g_gpu_flip_counter,
             mem_r8(rg(0x800A4612u)), mem_r8(rg(0x800A4613u)), mem_r32(rg(0x800A49E8u)),
             mem_r32(rg(0x800A48C4u)), mem_r32(rg(0x800A48CCu)), d.enabled, d.rgb24,
             d.w, d.h, (int16_t)mem_r16(rg(0x8010C572u)), mem_r32(rg(0x8010C550u)) & 0xffffff,
             g_legacy_active, hud.in_gameplay);
        if (g_region == REGION_USA) {
            uint32_t p = mem_r32(0x800A49E8u) & 0x1fffffu;
            bool valid = p >= 0x10000 && p <= 0x1ffe00;
            LOGI("scene", "%ld %u %u %u %d %u %u %d %d %d", g_frame,
                 mem_r16(0x800A4610u), mem_r32(0x800A4630u), mem_r8(0x800A47A8u),
                 (int16_t)mem_r16(0x800A45D6u), mem_r8(0x800A87B4u),
                 valid ? mem_r32(p + 40u) : 0, valid ? (int16_t)mem_r16(p + 0x148u) : 0,
                 stage4_is_gameplay_live(), hud.hud_visible);
            /* Disc-side HUD inputs alongside the host's decision. Compare with
             * Vanilla even when the host overlay is entirely disabled. */
            if (valid && mem_r16(0x800A4610u) == 2) {
                uint32_t inv = mem_r32(0x800A49F0u) & 0x1fffffu;
                LOGI("vital", "%ld %u %u %u %u %u %u %u %u %u %u %u %u %u %d %d %u %u %d %d",
                     g_frame, inv,
                     inv >= 0x10000 && inv <= 0x1fff00 ? mem_r16(inv + 78u) : 0,
                     mem_r32(0x8010C57Cu) & 0x1fffffu, mem_r16(p + 338u),
                     mem_r32(0x800941FCu), mem_r32(0x8010C580u) & 0x1fffffu,
                     mem_r16(p + 340u), mem_r32(0x80094204u),
                     mem_r32(0x800A4734u), hud.tracker_active, hud.tracker_blip_count,
                     mem_r32(0x800A4730u), hud.tracker_phase,
                     hud.infection.left, hud.infection.max, mem_r8(0x8010C575u),
                     (unsigned)hud.wheel_mode, hud.oxygen.left, hud.oxygen.max);
            }
        }
    }
    if (opt.trace_game && g_region == REGION_USA) {
        uint32_t obj = mem_r32(0x800A49E8u) & 0x1fffffu;
        bool valid = obj >= 0x10000 && obj <= 0x1ffe00;
        LOGI("game", "%ld %u %u %u %u %u %u %u %u %d %d %d %d %d",
             g_frame, g_cycle_scale, mem_r32(0x800A48C4u), mem_r32(0x800A86A4u),
             mem_r32(0x800A49C0u), mem_r32(0x800A49C4u),
             mem_r8(0x800A4612u), mem_r8(0x800A4613u), valid ? obj : 0u,
             valid ? (int16_t)mem_r16(obj + 0x148) : 0,
             valid ? (int16_t)mem_r16(obj + 0x15a) : 0,
             valid ? (int32_t)mem_r32(obj + 0x30) : 0,
             valid ? (int32_t)mem_r32(obj + 0x34) : 0,
             valid ? (int32_t)mem_r32(obj + 0x38) : 0);
        uint32_t cam = mem_r32(0x800A49FCu) & 0x1fffffu;
        if (valid && cam >= 0x10000 && cam < 0x1fff80)
            LOGI("eye", "%ld %u %d %d %d %d %d %d %d %d %d %d",
                 g_frame, cam, (int32_t)mem_r32(cam+48), (int32_t)mem_r32(cam+52), (int32_t)mem_r32(cam+56),
                 (int32_t)mem_r32(obj+68), (int32_t)mem_r32(obj+72), (int32_t)mem_r32(obj+76),
                 (int16_t)mem_r16(obj+0x142), mem_r8(obj+0x171), (int16_t)mem_r16(cam+0x15a),
                 (int16_t)mem_r16(cam+0x158));
        if (opt.trace_actors && valid) trace_actors();
        uint32_t inv = mem_r32(0x800A49F0u) & 0x1fffffu;
        uint32_t state = mem_r32(0x800A49ECu) & 0x1fffffu;
        if (valid && inv >= 0x10000 && inv <= 0x1fffb0 &&
            state >= 0x10000 && state <= 0x1fff80) {
            unsigned weapon = mem_r8(obj + 0x170);
            uint32_t ammo = inv + 12 + 2 * (weapon - 48u);
            bool armed = weapon >= 48 && weapon < 56;
            LOGI("arms", "%ld %u %d %d %u %u %u %u %u %u %u %u",
                 g_frame, weapon, armed ? (int16_t)mem_r16(ammo) : 0,
                 armed ? (int16_t)mem_r16(ammo + 16) : 0,
                 mem_r8(state + 0x36), mem_r8(state + 0x37),
                 mem_r32(0x800BDC18u), mem_r16(0x800A88C4u),
                 mem_r16(0x8011B3CEu), mem_r32(0x800A4A14u),
                 mem_r32(inv + 4), mem_r16(obj + 0x142));
        }
    }
    if (opt.trace_av) {
        int bytes = g_audio ? SDL_GetAudioStreamQueued(g_audio) : -1;
        LOGI("av", "%ld %llu %llu %d %llu", g_frame,
             (unsigned long long)g_gpu_flip_counter, (unsigned long long)g_mixed_frames,
             bytes < 0 ? -1 : bytes / 4, (unsigned long long)g_dropped_frames);
    }
    for (int i = 0; i < opt.nshots; i++)
        if (opt.shots[i].frame == g_frame)
            write_shot(opt.shots[i].path, opt.shots[i].vram);
    if (opt.record.count && g_frame >= opt.record.start &&
        (g_frame - opt.record.start) % opt.record.step == 0 &&
        (g_frame - opt.record.start) / opt.record.step < opt.record.count) {
        char path[600];
        snprintf(path, sizeof path, "%s_%04ld.png", opt.record.prefix,
                 (g_frame - opt.record.start) / opt.record.step);
        write_shot(path, false);
    }
    for (int i = 0; i < opt.ndumps; i++)
        if (opt.dumps[i].frame == g_frame) {
            FILE *f = fopen(opt.dumps[i].path, "wb");
            if (f) {
                fwrite(g_ram, 1, sizeof g_ram, f);
                fclose(f);
                LOGI("main", "frame %ld: dumped RAM to %s", g_frame, opt.dumps[i].path);
            }
        }
    state_tick();
    for (int i = 0; i < opt.nstates; i++)
        if (opt.states[i].frame == g_frame) {
            /* once: a load sets the frame counter back */
            opt.states[i].frame = -1;
            if (opt.states[i].load)
                state_request_load(opt.states[i].path);
            else
                state_request_save(opt.states[i].path);
        }
    for (int i = 0; i < opt.npokes; i++)
        if (opt.pokes[i].frame == g_frame) {
            uint32_t a = opt.pokes[i].addr & 0x1FFFFFu & ~(uint32_t)(opt.pokes[i].size - 1);
            memcpy(&g_ram[a], &opt.pokes[i].value, (size_t)opt.pokes[i].size); /* little endian */
            LOGI("main", "frame %ld: poked %08X = %X", g_frame, opt.pokes[i].addr,
                 opt.pokes[i].value);
        }
    if (opt.max_frames >= 0 && g_frame >= opt.max_frames) {
        movie_stop();
        auriga_report_finish(g_win,&g_applied,FRAME_HZ,!opt.no_vsync,false);
        if (g_gpu_ok && opt.headless) render_shutdown();
        LOGI("main", "reached frame limit %ld", g_frame);
        exit(0);
    }
    if (opt.headless) {
        poll_input();
        /* no window, but the frame's GPU work must still be submitted:
         * otherwise one command buffer collects every frame's draws and
         * uploads until the next screenshot, and memory grows without
         * bound (tens of GB on long runs) */
        uint64_t before = opt.trace_perf ? SDL_GetTicksNS() : 0;
        if (opt.pace_test) {
            timed_present();
            return;
        }
        if (probe.width && auriga_shot) {
            render_probe(probe.width, probe.height);
            probe_frame();
        } else if (g_gpu_ok)
            render_present();
        if (opt.trace_perf) trace_perf(before);
        return;
    }
    /* The guest consumes the next input sample only after this vblank.
     * Submit the finished view and wait for its deadline first, so that
     * mouse motion arriving during the wait reaches that same update.
     * Poll the whole queue once to keep buttons, wheels and focus changes
     * ordered. Leave title, pause and movie handling on their usual path. */
    bool live_view = !auriga_show && (!g_modern_controls || (!movie_inset() && stage4_is_gameplay_live()));
    bool late_input = g_legacy_60 && g_legacy_active && g_modern_controls &&
                      (g_mouse_look || g_scripted_mouse) && live_view;
    if (late_input) {
        update_game_overlays();
        timed_present();
    }
    // Keep the Windows title bar and resize borders reachable in all
    // menus. Alt temporarily unlocks an active view without pausing.
    if (g_mouse_captured && (!live_view || !g_mouse_look)) release_mouse(g_mouse_look);
    script_tick();
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (!window_test_event(&e))
            continue;
        if (opt.window_test && e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
            g_quit = true;
        switch (e.type) {
        case SDL_EVENT_QUIT:
            g_quit = true;
            break;
        case SDL_EVENT_GAMEPAD_ADDED:
            if (!g_pad)
                open_pad(e.gdevice.which);
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            if (g_pad && input_pad_id(g_pad) == e.gdevice.which) {
                close_pad();
                g_deck_touch.tracking = false;
            }
            break;
        case SDL_EVENT_MOUSE_WHEEL: {
            float dy = e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -e.wheel.y : e.wheel.y;
            input_wheel(dy);
            if (g_modern_controls) {
                if (dy > 0.0f) g_s4_wheel_accum++;
                else if (dy < 0.0f) g_s4_wheel_accum--;
            }
            break;
        }
        case SDL_EVENT_GAMEPAD_TOUCHPAD_DOWN:
        case SDL_EVENT_GAMEPAD_TOUCHPAD_UP:
            /* A lift and re-touch can both occur between two polls. */
            if (g_pad && e.gtouchpad.which == input_pad_id(g_pad) && e.gtouchpad.touchpad == 1)
                g_deck_touch.tracking = false;
            break;
        case SDL_EVENT_MOUSE_MOTION:
            if (g_mouse_captured) {
                g_mouse_dx += e.motion.xrel;
                g_mouse_dy += e.motion.yrel;
            }
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            if (!g_mouse_look)
                break;
            if (live_view && !g_mouse_captured) {
                if (!(SDL_GetModState() & SDL_KMOD_ALT)) capture_mouse();
            } else {
                g_mouse_buttons |= SDL_BUTTON_MASK(e.button.button);
            }
            break;
        case SDL_EVENT_MOUSE_BUTTON_UP:
            g_mouse_buttons &= ~SDL_BUTTON_MASK(e.button.button);
            break;
        case SDL_EVENT_WINDOW_HDR_STATE_CHANGED:
            if(g_win && e.window.windowID==SDL_GetWindowID(g_win)) render_display_changed();
            break;
        case SDL_EVENT_WINDOW_DISPLAY_CHANGED:
            if(g_win && e.window.windowID==SDL_GetWindowID(g_win)) render_display_changed();
            if (g_win && e.window.windowID == SDL_GetWindowID(g_win))
                update_pacing(!opt.no_vsync);
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            release_mouse(false);
            break;
        case SDL_EVENT_KEY_DOWN:
            if (auriga_show && e.key.scancode == SDL_SCANCODE_ESCAPE) {
                g_quit=true;
                break;
            }
            if (auriga_report_dir) break;
            if (auriga_shot && !e.key.repeat && e.key.scancode==SDL_SCANCODE_B) {
                auriga_reference=!auriga_reference;
                break;
            }
            if (auriga_shot && !e.key.repeat && e.key.scancode==SDL_SCANCODE_TAB) {
                auriga_handoff();
                break;
            }
            if (auriga_shot && !e.key.repeat && e.key.scancode==SDL_SCANCODE_SPACE) {
                if (g_audio) SDL_PauseAudioStreamDevice(g_audio);
                SDL_Event pause;
                while (SDL_WaitEvent(&pause)) {
                    if (pause.type==SDL_EVENT_QUIT || pause.type==SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                        g_quit=true;break;
                    }
                    if (pause.type!=SDL_EVENT_KEY_DOWN || pause.key.repeat) continue;
                    if (pause.key.scancode==SDL_SCANCODE_ESCAPE) { g_quit=true;break; }
                    if (pause.key.scancode==SDL_SCANCODE_TAB) { auriga_handoff(); break; }
                    if (pause.key.scancode==SDL_SCANCODE_SPACE) break;
                }
                if (g_audio) SDL_ResumeAudioStreamDevice(g_audio);
                g_next_frame_ns=g_frame_end_ns=0;
                break;
            }
            if (e.key.scancode == SDL_SCANCODE_F1) {
                release_mouse(false);
            } else if (e.key.scancode == SDL_SCANCODE_LALT || e.key.scancode == SDL_SCANCODE_RALT) {
                if (g_mouse_captured && !g_cfg.fullscreen) release_mouse(true);
            } else if (e.key.scancode == SDL_SCANCODE_F2 && !e.key.repeat) {
                g_overlay_want = true;
            } else if (e.key.scancode == SDL_SCANCODE_F12) {
                /* screenshot; Shift+F12 dumps the whole VRAM */
                bool vram = (e.key.mod & SDL_KMOD_SHIFT) != 0;
                char p[64];
                snprintf(p, sizeof p, ARLE_ID "_%s_%05ld.png", vram ? "vram" : "shot", g_frame);
                write_shot(p, vram);
            } else if (input_fullscreen_key(&e.key)) {
                bool enter = !g_cfg.fullscreen;
                if (SDL_SetWindowFullscreen(g_win, enter)) {
                    g_applied.fullscreen = g_cfg.fullscreen = enter;
                    if (!enter && (e.key.mod & SDL_KMOD_ALT)) release_mouse(true);
                } else {
                    LOGW("main", "fullscreen switch failed: %s", SDL_GetError());
                }
            }
            break;
        default:
            break;
        }
    }
    if (g_quit) {
        auriga_report_finish(g_win,&g_applied,FRAME_HZ,!opt.no_vsync,false);
        LOGI("main", "quit requested");
        exit(0);
    }
    if (live_view && g_mouse_resume && !(SDL_GetModState() & SDL_KMOD_ALT) &&
        !g_mouse_buttons && !g_overlay_want)
        capture_mouse();
    poll_input();
    if (g_overlay_want) {
        g_overlay_want = false;
        run_overlay();
        poll_input();
    }
    if (!late_input) {
        update_game_overlays();
        timed_present();
    }
}

static void vblank_event(int64_t now, int64_t late) {
    (void)late;
    irq_raise(IRQ_VBLANK);
    gpu_vblank();
    platform_vblank();
    sched_at(EV_VBLANK, now + PSX_NTSC_FRAME_CYCLES);
}

/* ------------------------------------------------------------------ */

static uint16_t button_by_name(const char *n) {
    static const struct { const char *n; uint16_t b; } t[] = {
        {"select", PAD_SELECT}, {"start", PAD_START}, {"up", PAD_UP},
        {"right", PAD_RIGHT}, {"down", PAD_DOWN}, {"left", PAD_LEFT},
        {"l2", PAD_L2}, {"r2", PAD_R2}, {"l1", PAD_L1}, {"r1", PAD_R1},
        {"triangle", PAD_TRIANGLE}, {"circle", PAD_CIRCLE},
        {"cross", PAD_CROSS}, {"square", PAD_SQUARE},
    };
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++)
        if (!strcmp(t[i].n, n))
            return t[i].b;
    fprintf(stderr, "unknown button %s\n", n);
    exit(1);
}

static void auriga_preset(void) {
    settings_preset(&g_cfg, PRESET_LEGACY);
    g_cfg.skip_intro = true;
    g_cfg.pgxp_depth = true;
    g_cfg.video.msaa = 2;
    g_cfg.video.texture_filter = TEX_MMPX4;
    g_cfg.video.anisotropy = 16;
    g_cfg.internal_scale = 3;
    g_cfg.audio_mode = 2;
}

static void parse_args(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        const char *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--extra-ammo") || !strcmp(a, "--automap") || !strcmp(a, "--limit-flashes") ||
            !strcmp(a, "--infinite-flashlight") || !strcmp(a, "--enemy-damage") ||
            !strcmp(a, "--sprint-speed") || !strcmp(a, "--cpu-speed")) {
            settings_gate_extras(&g_cfg);
            g_cfg.extras = true;
        }
        if (!strcmp(a, "--headless")) {
            opt.headless = true;
        } else if (!strcmp(a, "--frames") && v) {
            opt.max_frames = atol(v), i++;
        } else if (!strcmp(a, "--help") || !strcmp(a, "-h")) {
            printf(ARLE_TITLE " " ARLE_BUILD "\n"
                   "Usage: " ARLE_ID " [options]\n"
                   "  --version       show build information and exit\n"
                   "  --import-card PATH  import a raw card to an empty slot and exit\n"
                   "Without options the launcher opens (disc image, settings, controls).\n"
                   "Settings given here override config.ini for this run.\n"
#ifdef REBORN_GAME_FACILITY
                   "  --facility      enter the MERIDIAN test location without opening a disc\n"
#endif
                   "  --play          start the game directly (no launcher)\n"
                   "  --disc PATH     disc image: the .cue file or the folder containing it\n"
                   "  --audio-mode N  0 classic PS1, 1 enhanced, 2 headphones\n"
                   "  --auriga-benchmark DIR  measure paced frames, new report folder\n"
                   "  --auriga-capture DIR    capture fixed replay ticks with --headless\n"
                   "  --auriga-hold | --auriga-sweep   fixed camera or rapid pan\n"
                   "  --auriga-reference      omit flashlight cues or the mist study effects\n"
                   "  --auriga        live cinematic through campaign sections (US disc)\n"
                   "  --auriga-study  separate fog and moving point light study\n"
                   "  --output auto|sdr|scrgb|pq  requested display encoding, falls back to SDR\n"
                   "  --hdr-proof       linear FP16 + SDR previews for --auriga-capture or headless --shot\n"
                   "  --calibration     display OLED reference patches\n"
                   "  --auriga-displays  10 s chase then 18 s hall monitor and reflection study\n"
                   "  --auriga-stress  pursuit and explosion (21 s)\n"
                   "  --auriga-stress-v1  archived hall sweep (28 s)\n"
                   "  --auriga-hall   first mission and marine encounter\n"
                   "  --auriga-incident   first mission, lower decks\n"
                   "  --auriga-ambush  mission 2 feeding room\n"
                   "  --auriga-corridor   ventilation shafts and ambush\n"
                   "  --auriga-dive   dive and surface in the pump room\n"
                   "  --auriga-pool ID    8.2, 9.3-east, 9.8, 9.9-{high,low,ne,nw,se,sw}\n"
                   "  --skip-intro    skip the boot loader and intro movies\n"
                   "  --language ID   European disc: en, fr, de, it or es\n"
                   "  --fullscreen    start in fullscreen\n"
                   "  --aspect W:H    display aspect, e.g. 4:3 (default), 16:9, 16:10, 21:9\n"
                   "  --scale N       internal resolution multiplier (default 1)\n"
                   "  --renderer sw   software renderer\n"
                   "  --sharp         nearest-neighbour scaling to the window\n"
                   "  --no-vsync      present immediately (may tear, lowest latency)\n"
                   "  --crosshair 0..5      PS1, aperture, dot, ring, cross, hidden (HD HUD)\n"
                   "  --effect KEY=LEVEL   override one lighting effect (0 or 1, shafts also 2)\n"
                   "  --profile vanilla|legacy|reborn  original, Stage 3 or current Reborn preset\n"
                   "  --loc en|ru|de|es|fr|it    HD text with local presentation assets\n"
                   "  --prompt-style pc|ps|xbox|switch  action icons\n"
                   "  --modern-controls, --modern-hud, --modern-lighting (requires PGXP)\n"
                   "  --lens-flares, --no-lens-flares (with modern lighting)\n"
                   "  --[no-]reflections, --no-traced-reflections, --no-source-reflections, --[no-]color-grading, --[no-]ray-tracing, --[no-]path-tracing\n"
                   "  --contrast-lighting, --no-contrast-lighting (with modern lighting)\n"
                   "  --no-modern-controls, --classic-hud, --no-hd-text, --no-modern-lighting\n"
                   "  --no-room-relight, --no-room-masks, --no-room-shadows, --no-light-bounce, --no-light-specular  lighting diagnostics\n"
                   "  --[no-]dynamic-shadows, --[no-]path-shadows (requires Path Tracing)\n"
                   "  --trace-lighting, --force-flashlight, --no-flashlight-shadows  diagnostics\n"
                   "  --pgxp-cpu --pgxp-cull --pgxp-cache --pgxp-depth --no-pgxp-depth --pgxp-tolerance 0..16\n"
                   "  --msaa off|2|4|8 --downsample off|box|lanczos --true-color --dither\n"
                   "  --scaler and --fmv-scaler nearest|bilinear|bicubic|lanczos\n"
                   "  --texture-cache --texture-filter nearest|bilinear|mmpx2|mmpx4|jinc2\n"
                   "  --mipmaps --anisotropy off|2|4|8|16\n"
                   "  --trace-pgxp   report GPU precision coverage and CPU provenance per refresh\n"
                   "  --legacy-60, --original-rate     USA gameplay target, independent of graphics\n"
                   "  --legacy-balance, --original-balance  optional USA balance changes\n"
                   "  --window-test   scripted window, silent audio device, requires --save-dir and --frames\n"
                   "  --trace-choices log USA random draws and animations in the interpreter\n"
                   "  --trace-actors  add USA character movement and animation to --trace-game\n"
                   "  --trace-game    sample USA gameplay clocks and player state each refresh\n"
                   "  --pace-test     headless only: timed 1080p output and dummy audio sink\n"
                   "  --trace-hud-layout  render headless frames and report HUD clearances\n"
                   "  --trace-perf    host work, presentation, draw and texture counters\n"
                   "  --trace-av      log refresh, flips, mixed, queued and dropped audio frames\n"
                   "  --trace-cd      log drive commands with guest vblank numbers\n"
                   "  --show-fps      show the game's frame rate in the window title\n"
                   "  --pgxp, --hd-textures, --extra-ammo, --automap, --infinite-flashlight\n"
                   "                  enable optional enhancements for this run\n"
                   "  --limit-flashes  enable the optional flash limiter\n"
                   "  --no-pgxp       original integer geometry and affine textures\n"
#ifndef __APPLE__
                   "  --rt-backend MODE  auto (prefer Vulkan Ray Query) or software\n"
                   "  --gpu-driver API  auto (default), vulkan or direct3d12\n"
#endif
                   "  --cpu-speed PCT emulated CPU speed in percent (default 100, original)\n"
                   "  --sprint-speed PCT  movement speed while Shift is held (default 100, off)\n"
                   "  --no-infinite-flashlight  the flashlight battery runs down as in the original\n"
                   "  --fov DEG       horizontal field of view in degrees, up to 100 (default:\n"
                   "                  original, 67 at 16:9 and 53 at 4:3)\n"
                   "  --view-distance PCT  how far the 3D scene fades to black, in percent of\n"
                   "                  the game's distance, up to 300 (default 100 = original)\n"
                   "  --enemy-damage PCT|GROUP=PCT  damage taken from enemies (default 100;\n"
                   "                  groups as in config.ini [enemy_damage]; repeatable)\n"
                   "  --mouse-sens N  mouse-look sensitivity (default 6)\n"
                   "  --original-stick  both sticks through the game's own input path\n"
                   "                  (two frames of delay, 38%% dead zone)\n"
                   "  --save-dir DIR  folder for the memory card images\n"
                   "In game, F2 (or Select + Start held on a controller) opens the settings overlay.\n"
                   "See docs/BUILDING.md for testing and debugging options.\n");
            exit(0);
        } else if ((!strcmp(a, "--disc") || !strcmp(a, "--cue")) && v) {
            snprintf(g_cfg.disc, sizeof g_cfg.disc, "%s", v), i++;
        } else if (!strcmp(a, "--exe") && v) {
            opt.exe = v, i++;
        } else if (!strcmp(a, "--log") && v) {
            g_log_level = atoi(v), i++;
        } else if (!strcmp(a, "--watch") && v) {
            /* ADDR[:LEN] (hex) */
            char *end;
            g_watch_lo = (uint32_t)strtoul(v, &end, 16) & 0x1FFFFF;
            g_watch_len = (*end == ':') ? (uint32_t)strtoul(end + 1, NULL, 16) : 4;
            i++;
        } else if (!strcmp(a, "--verify") && v) {
            extern uint32_t g_verify_addr[16];
            extern int g_verify_count;
            if (g_verify_count < 16)
                g_verify_addr[g_verify_count++] =
                    0x80000000u | ((uint32_t)strtoul(v, NULL, 16) & 0x1FFFFFFF);
            i++;
        } else if (!strcmp(a, "--verify-limit") && v) {
            extern int g_verify_limit;
            g_verify_limit = atoi(v), i++;
        } else if (!strcmp(a, "--trace-bios")) {
            extern int g_bios_trace;
            g_bios_trace = 1;
        } else if (!strcmp(a, "--window-scale") && v) {
            opt.scale = (float)atof(v), i++;
        } else if (!strcmp(a, "--scale") && v) {
            g_cfg.internal_scale = atoi(v) < 1 ? 1 : atoi(v) > 8 ? 8 : atoi(v), i++;
        } else if (!strcmp(a, "--aspect") && v) {
            /* W:H, e.g. 16:9, 16:10, 21:9; 4:3 = original */
            int aw = 0, ah = 0;
            if (sscanf(v, "%d:%d", &aw, &ah) == 2 && aw > 0 && ah > 0) {
                g_cfg.widescreen = aw * 3 != ah * 4;
                if (g_cfg.widescreen)
                    g_cfg.aspect_w = aw, g_cfg.aspect_h = ah;
            } else {
                fprintf(stderr, "bad --aspect %s (use e.g. 16:9)\n", v);
                exit(1);
            }
            i++;
        } else if (!strcmp(a, "--renderer") && v) {
            opt.software = !strcmp(v, "sw") || !strcmp(v, "software");
            opt.renderer_set = true;
            i++;
        } else if (!strcmp(a, "--fuzz") && v) {
            /* FROM:SEED */
            int st = 0;
            sscanf(v, "%ld:%u:%d", &opt.fuzz_from, &opt.fuzz_seed, &st);
            opt.fuzz_start = st != 0;
            i++;
        } else if (!strcmp(a, "--wav") && v) {
            g_wav = fopen(v, "wb");
            if (g_wav)
                wav_header(g_wav, 0);
            atexit(wav_close);
            i++;
        } else if (!strcmp(a, "--mouse-sens") && v) {
            g_cfg.mouse_sens = (float)atof(v), i++;
        } else if (!strcmp(a, "--original-stick")) {
            g_cfg.stick_direct = false;
        } else if (!strcmp(a, "--mouse") && v) {
            /* FRAME:LEN:DX:DY scripted mouse motion per vblank (counts) */
            long f, len;
            int dx, dy;
            if (sscanf(v, "%ld:%ld:%d:%d", &f, &len, &dx, &dy) == 4 && opt.nmice < 32)
                opt.mice[opt.nmice++] = (typeof(opt.mice[0])){f, len, dx, dy};
            i++;
        } else if (!strcmp(a, "--cpu-speed") && v) {
            /* percent of the original CPU throughput */
            int pct = atoi(v);
            g_cfg.legacy_60 = false;
            g_cfg.cpu_pct = pct < 50 ? 50 : pct > 800 ? 800 : pct;
            i++;
        } else if (!strcmp(a, "--sprint-speed") && v) {
            int pct = atoi(v);
            g_cfg.sprint = pct > 100;
            if (g_cfg.sprint)
                g_cfg.sprint_pct = pct > 300 ? 300 : pct;
            i++;
        } else if (!strcmp(a, "--import-card") && v) {
            opt.import_card = v, i++;
        } else if (!strcmp(a, "--version")) {
            puts(ARLE_TITLE " " ARLE_BUILD);
            exit(0);
        } else if (!strcmp(a, "--save-dir") && v) {
            opt.save_dir = v, i++;
        } else if (!strcmp(a, "--gpu-driver") && v) {
            /* Windows: auto, vulkan or direct3d12 */
            snprintf(g_cfg.gpu_driver, sizeof g_cfg.gpu_driver, "%s", v), i++;
        } else if (!strcmp(a, "--interpret")) {
            /* development: run the game code in the interpreter even in a
             * recompiled build (as interpreted release builds do) */
            g_interp_only = true;
        } else if (!strcmp(a, "--profile") && v) {
            if (!strcmp(v, "modern") || !strcmp(v, "reborn")) settings_preset(&g_cfg, PRESET_LEGACY);
            else if (!strcmp(v, "legacy")) {
                /* Keep archived Stage 3 validation commands reproducible. */
                settings_preset(&g_cfg, PRESET_LEGACY);
                g_cfg.mouse_look = g_cfg.widescreen = g_cfg.quick_save = false;
                g_cfg.video.texture_cache = g_cfg.video.mipmaps = false;
                g_cfg.hd_text = g_cfg.modern_controls = false;
                g_cfg.modern_hud = g_cfg.modern_lighting = false;
            }
            else if (!strcmp(v, "vanilla")) settings_preset(&g_cfg, PRESET_VANILLA);
            else { fprintf(stderr, "Expected vanilla, reborn or legacy\n"); exit(1); }
            i++;
        } else if (!strcmp(a, "--audio-mode") && v) {
            if (v[0]<'0' || v[0]>'2' || v[1]) fatal("Expected --audio-mode 0, 1 or 2");
            g_cfg.audio_mode = v[0]-'0';
            ++i;
        } else if (!strcmp(a, "--trace-spatial")) {
            trace_spatial = true;
        } else if (!strcmp(a, "--texture-cache")) {
            g_cfg.video.texture_cache = true;
        } else if (!strcmp(a, "--mipmaps")) {
            g_cfg.video.mipmaps = true;
        } else if ((!strcmp(a, "--anisotropy") || !strcmp(a,"--msaa")) && v) {
            bool aniso = !strcmp(a, "--anisotropy");
            int n = video_samples(atoi(v), aniso);
            if (!n && strcmp(v, "off") && strcmp(v, "0") && strcmp(v, "1")) {
                fprintf(stderr, "Unsupported %s value %s\n", a, v);
                exit(1);
            }
            if (aniso) g_cfg.video.anisotropy = n;
            else g_cfg.video.msaa = n;
            i++;
        } else if (!strcmp(a, "--true-color")) {
            g_cfg.video.true_color = true;
        } else if (!strcmp(a, "--dither")) {
            g_cfg.video.dithering = true;
        } else if ((!strcmp(a, "--scaler") || !strcmp(a, "--fmv-scaler") ||
                    !strcmp(a,"--texture-filter") || !strcmp(a,"--downsample")) && v) {
            bool filter = !strcmp(a, "--texture-filter"), down = !strcmp(a,"--downsample");
            int m = video_option(v, filter ? texture_names : down ? downsample_names : scaler_names);
            if (m < 0) { fprintf(stderr, "Unsupported %s value %s\n", a, v); exit(1); }
            if (filter) g_cfg.video.texture_filter = m;
            else if (down) g_cfg.video.downsample = m;
            else if (!strcmp(a, "--fmv-scaler")) g_cfg.video.fmv_scaler = m;
            else g_cfg.video.scaler = m;
            if (!strcmp(a, "--scaler")) g_cfg.smooth = false;
            i++;
        } else if (!strcmp(a, "--pgxp-cpu")) {
            g_cfg.pgxp = g_cfg.pgxp_cpu = true;
        } else if (!strcmp(a, "--pgxp-cache")) {
            g_cfg.pgxp = g_cfg.pgxp_cpu = g_cfg.pgxp_cache = true;
        } else if (!strcmp(a, "--pgxp-cull")) {
            g_cfg.pgxp = g_cfg.pgxp_cull = true;
        } else if (!strcmp(a, "--no-pgxp-depth")) {
            g_cfg.pgxp_world = g_cfg.pgxp_depth = false;
        } else if (!strcmp(a, "--pgxp-depth")) {
            g_cfg.pgxp = g_cfg.pgxp_depth = true;
        } else if (!strcmp(a, "--pgxp-tolerance") && v) {
            char *end;
            float t = strtof(v, &end);
            if (*end || end == v || !(t >= 0 && t <= 16)) {
                fprintf(stderr, "Expected tolerance from 0 to 16 pixels\n");
                exit(1);
            }
            g_cfg.pgxp_tolerance = t;
            i++;
        } else if (!strcmp(a, "--pgxp")) {
            g_cfg.pgxp = true;
        } else if (!strcmp(a, "--hd-textures")) {
            g_cfg.hd_textures = true;
        } else if (!strcmp(a, "--extra-ammo")) {
            g_cfg.extra_ammo = true;
        } else if (!strcmp(a, "--limit-flashes")) {
            g_cfg.limit_flashes = true;
        } else if (!strcmp(a, "--automap")) {
            g_cfg.automap = true;
        } else if (!strcmp(a, "--infinite-flashlight")) {
            g_cfg.infinite_flashlight = true;
        } else if (!strcmp(a, "--no-pgxp")) {
            g_cfg.pgxp = false;
        } else if (!strcmp(a, "--no-hd-textures")) {
            g_cfg.hd_textures = false;
        } else if (!strcmp(a, "--textures") && v) {
            g_cfg.hd_textures = true;
            opt.textures = v, i++;
        } else if (!strcmp(a, "--no-infinite-flashlight")) {
            g_cfg.infinite_flashlight = false;
        } else if (!strcmp(a, "--fov") && v) {
            g_cfg.fov = !strcmp(v, "original") ? 0 : atoi(v);
            if (g_cfg.fov < 0 || g_cfg.fov > SETTINGS_FOV_MAX) {
                fprintf(stderr, "bad --fov %s (degrees up to %d, or original)\n", v,
                        SETTINGS_FOV_MAX);
                exit(1);
            }
            i++;
        } else if (!strcmp(a, "--view-distance") && v) {
            g_cfg.view_distance = !strcmp(v, "original") ? 100 : atoi(v);
            if (g_cfg.view_distance < 100 || g_cfg.view_distance > SETTINGS_VIEW_DISTANCE_MAX) {
                fprintf(stderr, "bad --view-distance %s (percent from 100 to %d, or original)\n", v,
                        SETTINGS_VIEW_DISTANCE_MAX);
                exit(1);
            }
            i++;
        } else if (!strcmp(a, "--enemy-damage") && v) {
            /* PCT (all enemies) or GROUP=PCT */
            const char *eq = strchr(v, '=');
            int pct = atoi(eq ? eq + 1 : v), g = DMG_GROUP_COUNT;
            pct = pct < 0 ? 0 : pct > ENEMY_DAMAGE_MAX ? ENEMY_DAMAGE_MAX : pct;
            if (eq)
                for (g = 0; g < DMG_GROUP_COUNT; g++)
                    if (!strncmp(v, g_enemy_groups[g].id, (size_t)(eq - v)) &&
                        !g_enemy_groups[g].id[eq - v])
                        break;
            if (!eq)
                g_cfg.enemy_damage_pct = pct;
            else if (g < DMG_GROUP_COUNT)
                g_cfg.enemy_damage_group_pct[g] = pct;
            else {
                fprintf(stderr, "unknown enemy group in --enemy-damage %s\n", v);
                exit(1);
            }
            i++;
        } else if (!strcmp(a, "--trace-pgxp")) {
            g_trace_pgxp = true;
        } else if (!strcmp(a, "--legacy-60") || !strcmp(a, "--original-rate")) {
            g_cfg.legacy_60 = !strcmp(a, "--legacy-60");
            g_cfg.cpu_pct = 100;
        } else if (!strcmp(a, "--legacy-balance") || !strcmp(a, "--original-balance")) {
            g_cfg.legacy_balance = !strcmp(a, "--legacy-balance");
        } else if (!strcmp(a, "--trace-choices")) {
            g_interp_block_hook = trace_choice;
            g_interp_only = true;
        } else if (!strcmp(a, "--trace-actors")) {
            opt.trace_game = opt.trace_actors = true;
        } else if (!strcmp(a, "--window-test")) {
            opt.window_test = opt.no_launcher = true;
        } else if (!strcmp(a, "--graphics-sample") && v) {
            probe_parse(v);
            ++i;
        } else if (!strcmp(a, "--pace-test")) {
            opt.pace_test = true;
        } else if (!strcmp(a, "--trace-perf")) {
            opt.trace_perf = true;
        } else if (!strcmp(a, "--trace-game")) {
            opt.trace_game = true;
        } else if (!strcmp(a, "--trace-av")) {
            opt.trace_av = true;
        } else if (!strcmp(a, "--trace-cd")) {
            g_trace_cd = true;
        } else if (!strcmp(a, "--show-fps")) {
            g_cfg.show_fps = true;
        } else if (!strcmp(a, "--no-vsync")) {
            g_cfg.vsync = false;
        } else if (!strcmp(a, "--sharp")) {
            g_cfg.smooth = false;
            g_cfg.video.scaler = SCALE_NEAREST;
        } else if (!strcmp(a,"--output")) {
            if (!v) fatal("Missing --output mode");
            if (!strcmp(v,"auto")) g_cfg.color.mode=COLOR_AUTO;
            else if (!strcmp(v,"sdr")) g_cfg.color.mode=COLOR_SDR;
            else if (!strcmp(v,"scrgb")) g_cfg.color.mode=COLOR_SCRGB;
            else if (!strcmp(v,"pq")) g_cfg.color.mode=COLOR_PQ;
            else fatal("Unknown --output encoding: %s",v);
            ++i;
        } else if (!strcmp(a,"--hdr-proof")) {
            opt.hdr_proof=true;
        } else if (!strcmp(a,"--calibration")) {
            opt.calibration=true;
        } else if (!strcmp(a, "--fullscreen")) {
            opt.fullscreen_test = true;
            g_cfg.fullscreen = true;
        } else if (v && (!strcmp(a,"--auriga-benchmark") || !strcmp(a,"--auriga-capture"))) {
            if(auriga_report_dir)fatal("One report mode per run");
            auriga_report_dir=v;
            auriga_capture=!strcmp(a,"--auriga-capture");
            ++i;
        } else if (!strcmp(a,"--auriga-pool") && v) {
            if(auriga_show || !auriga_pool(v))fatal("Select one AURIGA pool (see --help)");
            ++i;
            auriga_chapter=AURIGA_DIVE;
            auriga_single=auriga_show=opt.no_launcher=true;
        } else if (!strcmp(a,"--auriga-hold")) {
            auriga_hold=true;
        } else if (!strcmp(a,"--auriga-sweep")) {
            auriga_sweep=true;
        } else if (!strcmp(a,"--auriga-reference")) {
            auriga_reference=true;
        } else if (!strcmp(a,"--auriga") || !strcmp(a,"--auriga-dive") || !strcmp(a,"--auriga-corridor") || !strcmp(a,"--auriga-hall") || !strcmp(a,"--auriga-incident") || !strcmp(a,"--auriga-ambush") ||
                   !strcmp(a,"--auriga-displays") || !strcmp(a,"--auriga-study") || !strcmp(a,"--auriga-stress") || !strcmp(a,"--auriga-stress-v1")) {
            if(auriga_show)fatal("Choose only one AURIGA route");
            auriga_displays=!strcmp(a,"--auriga-displays");
            auriga_study=!strcmp(a,"--auriga-study");
            auriga_stress_v1=!strcmp(a,"--auriga-stress-v1");
            auriga_stress=auriga_stress_v1 || !strcmp(a,"--auriga-stress");
            auriga_ambush=!strcmp(a,"--auriga-ambush");
            auriga_single=strcmp(a,"--auriga")!=0 && strcmp(a,"--auriga-stress")!=0;
            auriga_chapter=!strcmp(a,"--auriga-incident")?AURIGA_INCIDENT:
                           !strcmp(a,"--auriga-dive")?AURIGA_DIVE:
                           (auriga_study || auriga_ambush || !strcmp(a,"--auriga-corridor"))?AURIGA_CORRIDOR:AURIGA_HALL;
            auriga_show = opt.no_launcher = true;
        } else if (!strcmp(a, "--skip-intro")) {
            g_cfg.skip_intro = true;
        } else if (!strcmp(a, "--language") && v) {
            snprintf(g_cfg.language, sizeof g_cfg.language, "%s",
                     region_language_code(v) >= 0 ? v : "");
            i++;
        } else if (!strcmp(a, "--hd-text")) {
            g_cfg.hd_text = true;
        } else if (!strcmp(a, "--no-hd-text")) {
            g_cfg.hd_text = false;
        } else if (!strcmp(a, "--loc") && v) {
            g_cfg.hd_text = true;
            snprintf(g_cfg.loc_lang, sizeof g_cfg.loc_lang, "%s", v);
            i++;
        } else if (!strcmp(a, "--prompt-style") && v) {
            if (!strcmp(v, "xbox")) g_cfg.prompt_style = 1;
            else if (!strcmp(v, "ps") || !strcmp(v, "dualsense")) g_cfg.prompt_style = 2;
            else if (!strcmp(v, "switch")) g_cfg.prompt_style = 3;
            else g_cfg.prompt_style = 0;
            i++;
        } else if (!strcmp(a, "--trace-loc")) {
            g_hd_text_trace = true;
        } else if (!strcmp(a, "--modern-lighting")) {
            g_cfg.modern_lighting = true;
        } else if (!strcmp(a, "--lens-flares")) {
            g_cfg.lens_flares = true;
        } else if (!strcmp(a, "--no-lens-flares")) {
            g_cfg.lens_flares = false;
        } else if (!strcmp(a, "--contrast-lighting")) {
            g_cfg.contrast_lighting = true;
        } else if (!strcmp(a, "--no-contrast-lighting")) {
            g_cfg.contrast_lighting = false;
        } else if (!strcmp(a, "--no-modern-lighting")) {
            g_cfg.modern_lighting = false;
        } else if (!strcmp(a, "--no-light-bounce")) {
            g_disable_light_bounce = true;
        } else if (!strcmp(a, "--no-room-shadows")) {
            g_disable_room_shadows = true;
        } else if (!strcmp(a, "--no-room-masks")) {
            g_disable_room_masks = true;
        } else if (!strcmp(a, "--no-room-relight")) {
            g_disable_room_relight = true;
        } else if (!strcmp(a, "--no-light-specular")) {
            g_disable_light_specular = true;
        } else if (!strcmp(a, "--reflections")) {
            g_cfg.reflections = g_cfg.traced_reflections = true;
        } else if (!strcmp(a, "--no-reflections")) {
            g_cfg.reflections = g_cfg.traced_reflections = false;
        } else if (!strcmp(a, "--no-traced-reflections")) {
            g_cfg.traced_reflections = false;
        } else if (!strcmp(a, "--no-source-reflections")) {
            g_cfg.reflections = false;
        } else if (!strcmp(a, "--color-grading")) {
            g_cfg.color_grading = true;
        } else if (!strcmp(a, "--no-color-grading")) {
            g_cfg.color_grading = false;
        } else if (!strcmp(a, "--no-dynamic-rear")) {
            g_disable_dynamic_rear = 7;
        } else if (!strcmp(a, "--omit-rear-warriors")) {
            g_disable_dynamic_rear |= 32;
        } else if (!strcmp(a, "--omit-rear-actors")) {
            g_disable_dynamic_rear |= 64;
        } else if (!strcmp(a, "--no-path-glass")) {
            g_disable_dynamic_rear |= 8;
        } else if (!strcmp(a, "--no-path-strips")) {
            g_disable_dynamic_rear |= 128;
        } else if (!strcmp(a, "--no-path-particles")) {
            g_disable_dynamic_rear |= 16;
        } else if (!strcmp(a, "--no-actor-rear")) {
            g_disable_dynamic_rear |= 1;
        } else if (!strcmp(a, "--no-door-rear")) {
            g_disable_dynamic_rear |= 2;
        } else if (!strcmp(a, "--no-prop-rear")) {
            g_disable_dynamic_rear |= 4;
        } else if (!strcmp(a, "--no-path-rear")) {
            g_disable_path_rear = true;
        } else if (!strcmp(a, "--test-pt-phase")) {
            g_test_pt_phase = true;
        } else if (!strcmp(a, "--test-shadow-phase")) {
            g_test_shadow_phase = true;
        } else if (!strcmp(a, "--dynamic-shadows") || !strcmp(a, "--no-dynamic-shadows")) {
            g_cfg.dynamic_shadows = !strcmp(a, "--dynamic-shadows");
        } else if (!strcmp(a, "--effect") && v) {
            if (!settings_effect(&g_cfg, v)) {
                fprintf(stderr,"invalid --effect key=level: %s\n",v);
                exit(1);
            }
            ++i;
        } else if (!strcmp(a, "--path-shadows")) {
            g_cfg.path_shadows = true;
        } else if (!strcmp(a, "--no-path-shadows")) {
            g_cfg.path_shadows = false;
        } else if (!strcmp(a, "--rt-backend") && v) {
            if (strcmp(v, "auto") && strcmp(v, "software")) {
                fprintf(stderr, "Expected --rt-backend auto or software\n");
                exit(2);
            }
            g_cfg.rt_software = !strcmp(v, "software");
            i++;
        } else if (!strcmp(a, "--path-tracing")) {
            g_cfg.path_tracing = true;
        } else if (!strcmp(a, "--no-path-tracing")) {
            g_cfg.path_tracing = false;
        } else if (!strcmp(a, "--ray-tracing")) {
            g_cfg.ray_tracing = true;
        } else if (!strcmp(a, "--no-ray-tracing")) {
            g_cfg.ray_tracing = false;
        } else if (!strcmp(a, "--no-flashlight-shadows")) {
            g_disable_lamp_shadows = true;
        } else if (!strcmp(a, "--force-flashlight")) {
            g_cfg.modern_lighting = true;
            g_stage6_force_flashlight = true;
        } else if (!strcmp(a, "--trace-lighting")) {
            g_trace_lighting = true;
        } else if (!strcmp(a, "--modern-controls")) {
            g_cfg.modern_controls = true;
            g_cfg.modern_hud = true;
            if (g_cfg.sprint_pct <= 135) g_cfg.sprint_pct = 185;
        } else if (!strcmp(a, "--no-modern-controls")) {
            g_cfg.modern_controls = false;
        } else if (!strcmp(a, "--crosshair") && v) {
            g_cfg.crosshair = atoi(argv[++i]);
            if (g_cfg.crosshair < 0 || g_cfg.crosshair > 5) fatal("Invalid crosshair");
        } else if (!strcmp(a, "--modern-hud")) {
            g_cfg.modern_hud = true;
        } else if (!strcmp(a, "--classic-hud")) {
            g_cfg.modern_hud = false;
        } else if (!strcmp(a, "--trace-hud-layout")) {
            g_trace_hud_layout = g_trace_controls = true;
        } else if (!strcmp(a, "--trace-controls")) {
            g_trace_controls = true;
        } else if (!strcmp(a, "--no-launcher") || !strcmp(a, "--play")) {
            opt.no_launcher = true;
        } else if (!strcmp(a, "--launcher-shot") && v) {
            opt.launcher_shot = v, i++;
        } else if (!strcmp(a, "--launcher-page") && v) {
            opt.launcher_page = v, i++;
        } else if (!strcmp(a, "--launcher-keys") && v) {
            opt.launcher_keys = v, i++;
        } else if (!strcmp(a, "--overlay-keys") && v) {
            script_parse(v), i++;
        } else if (!strcmp(a, "--overlay-shot") && v) {
            opt.overlay_shot = v, i++;
        } else if ((!strcmp(a, "--shot") || !strcmp(a, "--vram-shot")) && v) {
            const char *colon = strchr(v, ':');
            if (colon && opt.nshots >= 64) fatal("At most 64 --shot / --vram-shot captures per run");
            if (colon) {
                opt.shots[opt.nshots].frame = atol(v);
                snprintf(opt.shots[opt.nshots].path, 512, "%s", colon + 1);
                opt.shots[opt.nshots].vram = !strcmp(a, "--vram-shot");
                opt.nshots++;
            }
            i++;
        } else if (!strcmp(a, "--record") && v) {
            /* START:COUNT:STEP:PREFIX -> PREFIX_0000.png, ... */
            int n = 0;
            if (sscanf(v, "%ld:%ld:%ld:%n", &opt.record.start, &opt.record.count,
                       &opt.record.step, &n) < 3 || !n || opt.record.step < 1) {
                fprintf(stderr, "bad --record %s (use START:COUNT:STEP:PREFIX)\n", v);
                exit(1);
            }
            snprintf(opt.record.prefix, sizeof opt.record.prefix, "%s", v + n);
            i++;
        } else if (!strcmp(a, "--stick") && v) {
            /* FRAME:LEN:LX:LY:RX:RY (decimal 0-255, 128 = centre) */
            long f, len;
            int lx, ly, rx, ry;
            if (sscanf(v, "%ld:%ld:%d:%d:%d:%d", &f, &len, &lx, &ly, &rx, &ry) == 6 &&
                opt.nsticks < 64)
                opt.sticks[opt.nsticks++] = (typeof(opt.sticks[0])){f, len, lx, ly, rx, ry};
            i++;
        } else if (!strcmp(a, "--dump-ram") && v) {
            const char *colon = strchr(v, ':');
            if (colon && opt.ndumps < 16) {
                opt.dumps[opt.ndumps].frame = atol(v);
                snprintf(opt.dumps[opt.ndumps].path, 512, "%s", colon + 1);
                opt.ndumps++;
            }
            i++;
        } else if ((!strcmp(a, "--save-state") || !strcmp(a, "--load-state")) && v) {
            /* FRAME:PATH: request a save state / load at that frame */
            const char *colon = strchr(v, ':');
            if (colon && opt.nstates < 8) {
                opt.states[opt.nstates].frame = atol(v);
                opt.states[opt.nstates].load = !strcmp(a, "--load-state");
                snprintf(opt.states[opt.nstates].path, 512, "%s", colon + 1);
                opt.nstates++;
            }
            i++;
        } else if (!strcmp(a, "--poke") && v) {
            /* FRAME:ADDR:VALUE[:SIZE] (address and value hex, size 1/2/4) */
            long f;
            unsigned addr, val;
            int size = 4;
            if (sscanf(v, "%ld:%x:%x:%d", &f, &addr, &val, &size) < 3 ||
                (size != 1 && size != 2 && size != 4)) {
                fprintf(stderr, "bad --poke %s (use FRAME:ADDR:VALUE[:SIZE])\n", v);
                exit(1);
            }
            if (opt.npokes < 32)
                opt.pokes[opt.npokes++] = (typeof(opt.pokes[0])){f, addr, val, size};
            i++;
        } else if (!strcmp(a, "--press") && v) {
            /* FRAME:BUTTON[:LEN] */
            char buf[64];
            snprintf(buf, sizeof buf, "%s", v);
            char *f = strtok(buf, ":"), *bn = strtok(NULL, ":"), *ln = strtok(NULL, ":");
            if (f && bn && opt.npresses < 256) {
                opt.presses[opt.npresses].frame = atol(f);
                opt.presses[opt.npresses].sprint = !strcmp(bn, "sprint");
                opt.presses[opt.npresses].map = !strcmp(bn, "map");
                opt.presses[opt.npresses].s4_interact = !strcmp(bn, "interact");
                opt.presses[opt.npresses].s4_reload = !strcmp(bn, "reload");
                opt.presses[opt.npresses].s4_flashlight = !strcmp(bn, "flashlight");
                opt.presses[opt.npresses].s4_wpn_wheel = !strcmp(bn, "weapon_wheel");
                opt.presses[opt.npresses].s4_itm_wheel = !strcmp(bn, "item_wheel");
                opt.presses[opt.npresses].s4_wheel_next = !strcmp(bn, "wheel_next");
                opt.presses[opt.npresses].s4_quick_item = !strcmp(bn, "quick_item");
                opt.presses[opt.npresses].menu_accept = !strcmp(bn, "menu_enter");
                opt.presses[opt.npresses].menu_back = !strcmp(bn, "menu_esc");
                opt.presses[opt.npresses].menu_click = !strcmp(bn, "menu_click");
                bool is_host_act = opt.presses[opt.npresses].menu_accept || opt.presses[opt.npresses].menu_back ||
                                   opt.presses[opt.npresses].menu_click || opt.presses[opt.npresses].s4_quick_item ||
                                   opt.presses[opt.npresses].sprint || opt.presses[opt.npresses].map ||
                                   opt.presses[opt.npresses].s4_interact || opt.presses[opt.npresses].s4_reload ||
                                   opt.presses[opt.npresses].s4_flashlight || opt.presses[opt.npresses].s4_wpn_wheel ||
                                   opt.presses[opt.npresses].s4_itm_wheel || opt.presses[opt.npresses].s4_wheel_next;
                opt.presses[opt.npresses].button = is_host_act ? 0 : button_by_name(bn);
                opt.presses[opt.npresses].len = ln ? atol(ln) : 4;
                opt.npresses++;
            }
            i++;
        } else {
            fprintf(stderr, "unknown option %s\n", a);
            exit(1);
        }
    }
}

/* Runtime values from the settings (after the launcher). */
static void apply_settings(const Settings *c) {
    opt.aspect = settings_aspect(c);
    apply_extras(c);
    opt.render_scale = c->internal_scale;
    opt.no_pgxp = !c->pgxp;
    opt.no_vsync = !c->vsync;
    opt.smooth = c->smooth;
    opt.show_fps = c->show_fps;
    opt.mouse_sens = c->mouse_sens;
    g_infinite_flashlight = c->infinite_flashlight;
    camera_set_fov(c->fov);
    g_view_distance_pct = c->view_distance;
    legacy_configure(c->legacy_60, c->legacy_balance, cycle_scale_for(c->cpu_pct));
    g_enemy_damage_pct = c->enemy_damage_pct;
    memcpy(g_enemy_damage_group_pct, c->enemy_damage_group_pct, sizeof g_enemy_damage_group_pct);
    apply_camera(c);
    flashlight_sfx_init();
    apply_legacy_features(c, false);
    overrides_refresh();
    g_eu_language = region_language_code(c->language);
    if (!opt.exe && c->skip_intro)
        opt.exe = "ALIEN.BIN";
}

int main(int argc, char **argv) {
#ifdef ARLE_TEST_GUEST
    extern int legacy_guest_test(int, char **);
    return legacy_guest_test(argc, argv);
#endif
#ifdef REBORN_GAME_FACILITY
    if (argc > 1 && (!strcmp(argv[1], "--facility") || !strcmp(argv[1], "--showcase")))
        return facility_run(argc - 1, argv + 1);
#endif
    /* settings: defaults, then config.ini (interactive runs only, so test
     * runs are reproducible), then command-line overrides */
    SDL_SetAppMetadata(ARLE_TITLE, ARLE_BUILD, "org.alien-resurrection-reborn.AlienResurrectionReborn");
    settings_defaults(&g_cfg);
    bool headless = false, window_test = false, tracing = false, probing = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--headless"))
            headless = true;
        else if (!strcmp(argv[i], "--graphics-sample"))
            probing = true;
        else if (!strcmp(argv[i], "--window-test"))
            window_test = true;
        else if (!strncmp(argv[i], "--trace-", 8))
            tracing = true;
        else if (!strcmp(argv[i], "--save-dir") && i + 1 < argc)
            opt.save_dir = argv[++i];
    }
#ifdef _WIN32
    /* Use the executable icon for the window. */
    SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON, "1");
    SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON_SMALL, "1");
    {
        void win32_setup_console(const char *data_dir);
        if (!probing) win32_setup_console(platform_data_dir());
    }
#endif
    /* Actor/performance traces can generate dozens of writes inside
     * one refresh. Batch them only in noninteractive test runs. */
    if (tracing && (headless || window_test)) {
        static char trace_buffer[65536];
        setvbuf(stderr, trace_buffer, _IOFBF, sizeof trace_buffer);
    }
    LOGI("Reborn", "%s %s", ARLE_TITLE, ARLE_BUILD);
    SDL_SetLogOutputFunction(sdl_log_output, NULL);
    SDL_SetLogPriority(SDL_LOG_CATEGORY_GPU, SDL_LOG_PRIORITY_INFO);
    if (!headless) {
        settings_load(&g_cfg, settings_path());
    }
    g_saved = g_cfg;
    // Apply the cinematic defaults before CLI overrides. Explicit backend,
    // MSAA, scale and individual feature choices must survive startup.
    for (int i=1;i<argc;i++) {
        if (!strncmp(argv[i],"--auriga",8)) { auriga_preset();break; }
    }
    parse_args(argc, argv);
    if (probing) {
        if (!probe.width || !opt.headless || !opt.renderer_set || opt.software || !opt.save_dir ||
            !auriga_stress || auriga_stress_v1 || auriga_report_dir || opt.pace_test ||
            opt.hdr_proof || opt.nshots || opt.nstates || opt.npokes || opt.record.count)
            fatal("Use --graphics-sample with --headless --renderer hw --auriga-stress --save-dir DIR");
        graphics_apply(&g_cfg, probe.result.tier, graphics_tiers[probe.result.tier].msaa);
    }
    if (opt.hdr_proof && !auriga_capture && (!opt.headless || opt.software || !opt.nshots))
        fatal("--hdr-proof requires --auriga-capture or --headless --renderer hw --shot");
    if (auriga_report_dir) {
        if (!auriga_show || !opt.save_dir || opt.software || opt.pace_test ||
            opt.trace_perf || opt.nshots || opt.nstates || opt.npokes || opt.record.count ||
            opt.headless!=auriga_capture)
            fatal("Use --auriga, --renderer hw and --save-dir. Only --auriga-capture requires --headless. Do not combine with traces, shots or states.");
        auriga_report_start();
    }
    if (auriga_hold && auriga_sweep) fatal("Choose either --auriga-hold or --auriga-sweep");
    if (opt.import_card)
        return memcard_import(opt.import_card) ? 0 : 1;
    if (!g_cfg.disc[0]) {
        /* An unpacked build may sit beside the player's ISO directory. */
        const char *base = SDL_GetBasePath();
        char sibling[1100], cue[1024];
        snprintf(sibling, sizeof sibling, "%s../ISO", base ? base : "");
        /* First start after setup. An existing profile or explicit --disc
         * always wins. The hint is local, never part of a release. */
        char hint_file[1100], hint[1024] = {0};
        snprintf(hint_file, sizeof hint_file, "%s.reborn/disc.txt", base ? base : "");
        SDL_IOStream *file = base ? SDL_IOFromFile(hint_file, "rb") : NULL;
        if (file) {
            size_t bytes = SDL_ReadIO(file, hint, sizeof hint);
            SDL_CloseIO(file);
            if (bytes == sizeof hint) hint[0] = 0;
        }
        if ((hint[0] && disc_resolve(hint, cue, sizeof cue)) ||
            disc_resolve("ISO", cue, sizeof cue) ||
            (base && disc_resolve(sibling, cue, sizeof cue)) ||
            disc_resolve("AlienResurrectionBinary", cue, sizeof cue))
            snprintf(g_cfg.disc, sizeof g_cfg.disc, "%s", cue);
    }
    if (g_test_shadow_phase && !opt.headless) fatal("--test-shadow-phase requires --headless");
    if (g_test_pt_phase && !opt.headless) fatal("--test-pt-phase requires --headless");
    if (opt.window_test) {
        if (opt.headless || opt.pace_test || !opt.save_dir || opt.max_frames <= 0 ||
            opt.launcher_page || opt.launcher_shot || !opt.renderer_set || opt.software)
            fatal("--window-test requires --renderer hw, --save-dir and --frames");
        // Scripted tests ignore a saved fullscreen preference. Respect
        // an explicit --fullscreen for section traces as well as AURIGA.
        g_cfg.fullscreen = opt.fullscreen_test;
    }
    bool launcher = !opt.headless && (!opt.no_launcher || opt.launcher_shot || opt.launcher_page);

    bool want_gpu = !opt.headless || !opt.software || (opt.headless && opt.renderer_set);
    SDL_InitFlags flags = opt.headless ? 0 : (SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD);
    if (opt.pace_test) {
        if (!opt.headless || !opt.renderer_set || opt.software) fatal("--pace-test requires --headless --renderer hw");
        SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
        flags |= SDL_INIT_AUDIO;
    }
    if (opt.headless && !opt.renderer_set)
        opt.software = true;
    want_gpu = !opt.headless || !opt.software;
    if (want_gpu)
        flags |= SDL_INIT_VIDEO; /* the GPU device needs the video subsystem */
    if (!SDL_Init(flags)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_CreateDirectory(platform_data_dir());
    if (!opt.headless) {
        float aspect = g_cfg.widescreen ? (float)g_cfg.aspect_w / (float)g_cfg.aspect_h
                                        : 4.0f / 3.0f;
        g_win = SDL_CreateWindow(ARLE_TITLE, (int)(240 * opt.scale * aspect),
                                 (int)(240 * opt.scale),
                                 (opt.window_test && auriga_report_dir ? 0 : SDL_WINDOW_RESIZABLE) |
                                 SDL_WINDOW_HIGH_PIXEL_DENSITY |
                                 (opt.window_test ? SDL_WINDOW_NOT_FOCUSABLE : 0));
        if (!g_win) {
            fprintf(stderr, "window: %s\n", SDL_GetError());
            return 1;
        }
    }
    if (launcher) {
        if (opt.launcher_shot || opt.launcher_page)
            launcher_debug_shot(opt.launcher_shot, opt.launcher_page);
        if (opt.launcher_keys)
            launcher_debug_keys(opt.launcher_keys);
        static char driver[16];
        snprintf(driver, sizeof driver, "%s", g_cfg.gpu_driver);
        g_render_driver = driver;
        if (!launcher_run(g_win, &g_cfg, &g_saved, settings_path()))
            return 0;
        auriga_show=launcher_auriga_selected();
    }
    if (auriga_show) {
        if(launcher)g_cfg.skip_intro=true;
        g_turbo = true;
        if (g_win) {
            if (!g_cfg.fullscreen) SDL_SetWindowSize(g_win,1280,720);
            SDL_SetWindowTitle(g_win, ARLE_TITLE " / AURIGA    Loading...");
        }
    }
    g_applied = g_cfg;
    settings_gate_extras(&g_applied);
    apply_settings(&g_applied);
    apply_precision(&g_applied);
    g_pgxp_depth = g_applied.pgxp_depth;
    g_pgxp_world = g_pgxp_cpu && g_applied.pgxp_world;
    LOGI("Reborn", "Profile %s, Extras %d, PGXP CPU %d cull %d cache %d depth %d world %d",
         settings_profile(&g_cfg) == PRESET_VANILLA ? "Vanilla" :
         settings_profile(&g_cfg) == PRESET_LEGACY ? "Reborn" : "Custom",
         g_applied.extras, g_pgxp_cpu, g_pgxp_cull, g_pgxp_cache, g_pgxp_depth, g_pgxp_world);
    LOGI("Reborn", "CPU %d%%, aspect %.3f, scale %dx, PGXP %d, HD %d, extra ammo %d, "
         "sprint %d%%, flashlight lock %d, map %d, quick save %d, flash limiter %d, "
         "direct sticks %d, mouse look %d, skip intro %d",
         g_applied.cpu_pct, opt.aspect, opt.render_scale, g_cfg.pgxp, g_cfg.hd_textures,
         g_extra_ammo, g_sprint_pct, g_infinite_flashlight, g_automap_enabled, g_cfg.quick_save,
         g_limit_flashes, g_stick_direct, g_cfg.mouse_look, g_cfg.skip_intro);
    char cue[1024] = "";
    {
        char what[160];
        DiscStatus ds = disc_check(g_cfg.disc, cue, sizeof cue, what, sizeof what);
        if (ds == DISC_NONE || ds == DISC_NOT_FOUND) {
            fprintf(stderr, "Disc image not found%s%s. Choose it in the launcher, or pass it with --disc:\n"
                            "  " ARLE_ID " --disc \"/path/to/Alien Resurrection (USA).cue\"\n",
                    g_cfg.disc[0] ? ": " : "", g_cfg.disc);
            return 1;
        }
        if (ds != DISC_OK) {
            fprintf(stderr, "%s\n", what);
            LOGE("main", "%s", what);
            return 1;
        }
        LOGI("main", "disc: %s", what);
        if (auriga_show && g_region != REGION_USA) fatal("AURIGA requires SLUS-00633");
        /* the recompiled code is the USA program's: the European one is
         * interpreted from the disc */
        if (g_region == REGION_EUROPE && !g_interp_only) {
            LOGI("main", "European disc: game code runs in the interpreter");
            g_interp_only = true;
        }
    }
    cpu_select_runtime();
    if (!opt.exe)
        opt.exe = region_boot_exe();

    /* widescreen needs the hardware renderer to keep 2D elements in shape */
    ws_configure(opt.software ? 4.0f / 3.0f : opt.aspect);
    /* precision geometry also needs the hardware renderer */
    g_pgxp = !opt.software && !opt.no_pgxp;
    overrides_refresh();
    /* the in-game overlay applies later changes relative to these */
    g_overlay_info = (OverlayInfo){.software = opt.software,
                                   .running_scale = g_cfg.internal_scale,
                                   .running_video = g_cfg.video,
                                   .running_world = g_cfg.pgxp_world,
                                   .running_depth = g_cfg.pgxp_depth,
                                   .running_vsync = g_cfg.vsync,
                                   .running_skip_intro = g_cfg.skip_intro};
    if (g_win) {
        if (g_cfg.fullscreen)
            SDL_SetWindowFullscreen(g_win, true);
        else if (!(SDL_GetWindowFlags(g_win) & SDL_WINDOW_MAXIMIZED)) {
            /* the launcher may have changed the aspect ratio */
            int w, h;
            SDL_GetWindowSize(g_win, &w, &h);
            SDL_SetWindowSize(g_win, (int)((float)h * opt.aspect + 0.5f), h);
        }
    }
    if (g_win || opt.pace_test) {
        SDL_AudioSpec spec = {SDL_AUDIO_S16, 2, 44100};
        g_audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,
                                            &spec, NULL, NULL);
        if (opt.window_test && (!g_audio || !SDL_SetAudioStreamGain(g_audio, 0.0f)))
            fatal("Cannot open silent window test stream");
        if (g_audio)
            SDL_ResumeAudioStreamDevice(g_audio);
        else
            LOGW("main", "no audio: %s", SDL_GetError());
        if (opt.pace_test && !g_audio) fatal("Cannot open dummy audio");
    }
    if (g_win) {
        /* a controller that was already connected sends no "added" event */
        int n = 0;
        SDL_JoystickID *pads = SDL_GetGamepads(&n);
        if (g_script.uses_pad)
            g_pad = SDL_OpenGamepad(script_attach_pad());
        else if (n > 0)
            open_pad(pads[0]);
        SDL_free(pads);
    }
    if (g_win && !opt.no_vsync) {
        const SDL_DisplayMode *dm = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(g_win));
        float hz = dm ? dm->refresh_rate : 0.0f;
        set_display_rate(hz);
        LOGI("main", "display refresh %.2f Hz: %s", hz,
             g_vsync_paced ? "vsync paced" : "timer paced, vsync presentation");
    }
    if (want_gpu) {
        RenderConfig rc = {.color=g_cfg.color, .hdr_proof=opt.hdr_proof, .calibration=opt.calibration, .probe_wide=probe.wide,
                           .video = g_cfg.video, .scale = opt.render_scale, .software = opt.software,
                           .headless = opt.headless, .smooth = opt.smooth,
                           .vsync = !opt.no_vsync, .vsync_paced = g_vsync_paced, .trace_perf = opt.trace_perf || (auriga_report_dir && !auriga_capture)};
        static char driver[16]; /* the API this run uses (the overlay compares) */
        snprintf(driver, sizeof driver, "%s", g_cfg.gpu_driver);
        g_render_driver = driver;
        g_rt_software = g_cfg.rt_software;
        g_gpu_ok = render_init(g_win, &rc);
        if (probe.width) {
            if (!g_gpu_ok) fatal("Cannot initialize graphics sample");
            probe.result.hardware = g_rt_hardware;
            probe.result.msaa = render_msaa();
#if SDL_VERSION_ATLEAST(3,4,0)
            const char *name = SDL_GetStringProperty(SDL_GetGPUDeviceProperties(render_gpu_device()),
                                                      SDL_PROP_GPU_DEVICE_NAME_STRING, "");
            printf("DEVICE %.160s\n", name);
            fflush(stdout);
#endif
        }
        if (g_gpu_ok) render_sync_frame_queue(g_divided_frame_ns != 0);
        if (!g_gpu_ok && !opt.headless) {
            fprintf(stderr, "GPU initialisation failed\n");
            platform_show_gpu_error(g_win);
            return 1;
        }
    }
    load_texture_packs();
    g_rgb = malloc(1024 * 512 * 3);

    static CPU cpu;
    g_cpu = &cpu;
    cpu.next_event = 0;
    sched_init();
    bios_init(&cpu);
    dma_init();
    timers_init();
    gpu_init();
    cdrom_init();
    if (g_region == REGION_USA && g_gpu_ok) movie_init();
    spu_init();
    spu_set_mix(settings_profile(&g_cfg)==PRESET_VANILLA ? 0 : g_cfg.audio_mode,trace_spatial);
    mdec_init();
    sio_init();
    sched_register(EV_VBLANK, vblank_event);
    sched_at(EV_VBLANK, PSX_NTSC_FRAME_CYCLES);
    cpu.next_event = sched_next();

    bios_boot(&cpu, opt.exe);
    LOGI("main", "program exited");
    return 0;
}
