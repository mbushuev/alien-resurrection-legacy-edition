/* Link settings.c with SDL3 and pass an unused path for the config. */
#ifdef NDEBUG
#undef NDEBUG  /* The Zig release driver defines this even at -O1. */
#endif
#include "settings.h"
#include "graphics_tune.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

const char *platform_data_dir(void) { return "."; }
int region_language_code(const char *id) { (void)id; return -1; }
double fov_original_deg(double k) { (void)k; return 53.0; }

static void test_tuning(void) {
    assert(graphics_limit(1280,800,16,9) == 5); /* active area 1280x720 */
    assert(graphics_limit(1280,800,16,10) == 7);
    assert(graphics_limit(1280,800,4,3) == 7);
    assert(graphics_limit(1920,1080,16,9) == 8);
    assert(graphics_limit(3840,2160,16,9) == GRAPHICS_COUNT - 1);
    for (int top=5; top<GRAPHICS_COUNT; ++top) {
        for (int pass=-1; pass<=top; ++pass) {
            GraphicsSearch s = {-1,top+1,{0}};
            int trials = 0;
            while (graphics_next(&s) >= 0) {
                assert(++trials <= 4);
                int i = graphics_next(&s);
                GraphicsResult r = {i,graphics_tiers[i].msaa,1,1136,15000,16200,16667};
                if (i > pass) ++r.worst_us;
                assert(graphics_record(&s,r));
            }
            assert(s.low == pass && s.choice.tier == (pass<0 ? 0 : pass));
            assert(graphics_fits(s.choice) == (pass>=0));
        }
    }
    /* Deck OLED: 2x maps can miss the peak budget while 3x MSAA2 with
     * traced shadows passes. Do not assume cost rises across backends. */
    GraphicsSearch deck = {-1,graphics_limit(1280,800,16,9)+1,{0}};
    int count = 0;
    while (graphics_next(&deck) >= 0) {
        assert(++count <= 4);
        int i = graphics_next(&deck);
        bool pass = i <= 2 || i == 4 || i == 5;
        GraphicsResult r = {i,graphics_tiers[i].msaa,1,1136,13000,15962,pass ? 16501 : 17705};
        assert(graphics_record(&deck,r));
    }
    assert(deck.choice.tier == 5 && deck.choice.msaa == 2);

    GraphicsSearch s = {-1,12,{0}};
    GraphicsResult bad = {4,4,1,1136,12000,14000,14500};
    assert(!graphics_record(&s,bad)); /* MSAA higher than requested */
    bad.msaa = 0;
    bad.frames = 0;
    assert(!graphics_record(&s,bad) && s.low == -1 && s.high == 12);
    bad.frames = 1136;
    assert(graphics_record(&s,bad) && s.choice.msaa == 0);

    Settings a;
    settings_defaults(&a);
    settings_preset(&a,PRESET_LEGACY);
    a.rt_software = a.fullscreen = true;
    a.color.mode = COLOR_PQ;
    a.video.fmv_scaler = SCALE_CUBIC;
    a.video.scaler = SCALE_LANCZOS;
    a.video.downsample = DOWN_BOX;
    a.audio_mode = 2;
    a.lens_flares = false;
    a.aspect_h = 10;
    a.mouse_sens = 17;
    for (int i=0; i<GRAPHICS_COUNT; ++i) {
        Settings probe = a;
        probe.effects = reborn_effects(false);
        a.effects = reborn_effects(true);
        graphics_apply(&probe,i,graphics_tiers[i].msaa);
        graphics_apply(&a,i,graphics_tiers[i].msaa);
        assert(same_effects(probe.effects,a.effects));
        assert(a.effects.volumetric_lighting == (i < 2 ? 0 : i < 4 ? 1 : 2));
        assert(a.effects.volumetric_fog == (i >= 3));
        assert(a.effects.particle_lighting == (i >= 2));
        assert(a.effects.contact_shadows == (i >= 1));
        assert(a.effects.water_effects == (i >= 1));
        assert(a.effects.enhanced_materials == (i >= 1));
        assert(a.effects.recessed_grilles == (i >= 1));
        if (i >= 4) assert(same_effects(a.effects,reborn_effects(true)));
        assert(a.modern_lighting && a.reflections && a.dynamic_shadows);
        assert(!a.path_shadows || a.path_tracing);
        assert(!a.path_tracing || a.ray_tracing);
        assert(a.fullscreen && a.rt_software && !a.lens_flares);
        assert(a.mouse_sens == 17 && a.aspect_h == 10 && a.audio_mode == 2);
        assert(a.video.fmv_scaler == SCALE_CUBIC && a.color.mode == COLOR_PQ);
        assert(a.video.scaler == SCALE_LANCZOS && a.video.downsample == DOWN_BOX);
    }
}

int main(int argc, char **argv) {
    test_tuning();
    assert(argc == 2);
    bool keys[SDL_SCANCODE_COUNT] = {0};
    for (int pad = 0; pad <= 1; ++pad) {
        SDL_KeyboardEvent e = {0};
        e.scancode = pad ? SDL_SCANCODE_KP_ENTER : SDL_SCANCODE_RETURN;
        keys[e.scancode] = true;
        e.mod = pad ? SDL_KMOD_RALT : SDL_KMOD_LALT;
        assert(input_fullscreen_key(&e) && !input_enter_held(keys));
        e.repeat = true;
        e.mod = SDL_KMOD_NONE;
        assert(!input_fullscreen_key(&e) && !input_enter_held(keys));
        e.repeat = false;
        assert(!input_fullscreen_key(&e) && input_enter_held(keys));
        keys[e.scancode] = false;
    }
    int fd = open(argv[1],O_CREAT|O_EXCL|O_WRONLY,S_IREAD|S_IWRITE);
    assert(fd >= 0);
    FILE *f = fdopen(fd, "w");
    assert(f);
    fputs("[legacy]\nreflections = false\n[gameplay]\nautomap = true\ncpu_speed = 200\n[enemy_damage]\nall = 33\n", f);
    fclose(f);
    Settings s, t;
    settings_defaults(&s);
    assert(s.color.mode == COLOR_AUTO && s.color.peak == 800 && s.color.paper == 120);
    assert(s.color.hud == 100 && s.color.knee == 55 && !s.color.black && !s.color.exposure);
    assert(s.crosshair == 4 && s.dynamic_shadows && s.path_shadows);
    assert(settings_profile(&s) == PRESET_VANILLA && !s.extras);
    assert(settings_load(&s,argv[1]) && s.automap && s.enemy_damage_pct == 33);
    assert(!s.reflections && !s.traced_reflections && s.dynamic_shadows);
    settings_gate_extras(&s);
    assert(!s.automap && s.enemy_damage_pct == 100 && s.cpu_pct == 100);
    s.key[ACT_RELOAD][0] = BIND_WHEEL_UP;
    s.pad[ACT_INTERACT] = SDL_GAMEPAD_BUTTON_SOUTH;
    strcpy(s.loc_lang, "ru");
    settings_preset(&s,PRESET_LEGACY);
    assert(s.widescreen && s.aspect_w == 16 && s.aspect_h == 9);
    assert(s.mouse_look && s.quick_save && s.modern_controls && s.modern_hud && s.hd_text);
    assert(s.video.texture_cache && s.video.mipmaps && !strcmp(s.loc_lang,"ru"));
    s.aspect_w = 21;
    assert(settings_profile(&s) == PRESET_CUSTOM);
    s.aspect_w = 16;
    s.quick_save = false;
    assert(settings_profile(&s) == PRESET_CUSTOM);
    s.quick_save = true;
    assert(settings_profile(&s) == PRESET_LEGACY && s.pgxp_cpu && !s.extras);
    assert(s.legacy_60 && !s.legacy_balance && s.pgxp_world);
    assert(s.modern_lighting && s.contrast_lighting && s.lens_flares && s.crosshair == 4);
    assert(s.reflections && s.color_grading && s.ray_tracing && s.path_tracing && !s.rt_software);
    assert(s.dynamic_shadows && s.path_shadows);
    assert(same_effects(s.effects,reborn_effects(true)));
    Settings vanilla=s;
    settings_preset(&vanilla,PRESET_VANILLA);
    assert(same_effects(vanilla.effects,reborn_effects(false)));
    assert(!settings_effect(&vanilla,"water_effects=2"));
    assert(!settings_effect(&vanilla,"unknown=1"));
    for (int mode=0;mode<3;mode++) for (int bits=0;bits<64;bits++) {
        Settings r=s;
        r.effects=(RebornEffects){mode,bits&1,bits&2,bits&4,bits&8,bits&16,bits&32};
        assert(settings_profile(&r)==(bits==63 && mode==2 ? PRESET_LEGACY : PRESET_CUSTOM));
        assert(settings_save(&r,argv[1]));
        settings_defaults(&t);
        assert(settings_load(&t,argv[1]) && same_effects(t.effects,r.effects));
    }
    for (int bits=0;bits<128;bits++) {
        Settings r=s;
        r.rt_software=(bits&1)!=0;
        r.reflections=(bits&1)!=0;
        r.color_grading=(bits&2)!=0;
        r.ray_tracing=(bits&4)!=0;
        r.path_tracing=(bits&8)!=0;
        r.path_shadows=(bits&16)!=0;
        r.traced_reflections=(bits&32)!=0;
        r.dynamic_shadows=(bits&64)!=0;
        assert(settings_profile(&r)==(bits==127 ? PRESET_LEGACY : PRESET_CUSTOM));
        assert(settings_save(&r,argv[1]));
        settings_defaults(&t);
        assert(settings_load(&t,argv[1]));
        assert(t.reflections==r.reflections && t.color_grading==r.color_grading && t.ray_tracing==r.ray_tracing);
        assert(t.rt_software==r.rt_software);
        assert(t.path_tracing==r.path_tracing && t.path_shadows==r.path_shadows);
        assert(t.traced_reflections==r.traced_reflections && t.dynamic_shadows==r.dynamic_shadows);
        assert(t.contrast_lighting && t.lens_flares);
    }
    s.contrast_lighting = false;
    assert(settings_profile(&s) == PRESET_CUSTOM);
    s.contrast_lighting = true;
    s.lens_flares = false;
    assert(settings_profile(&s) == PRESET_CUSTOM);
    s.lens_flares = true;
    s.pgxp_world = false;
    assert(settings_profile(&s) == PRESET_CUSTOM);
    s.pgxp_world = true;
    s.legacy_balance = true;
    assert(settings_profile(&s) == PRESET_CUSTOM);
    s.pgxp_world = false;
    s.extras = s.automap = s.pgxp_depth = true;
    s.cpu_pct = 400;
    settings_gate_extras(&s);
    assert(s.cpu_pct == 100);
    assert(s.audio_mode == 1);
    s.audio_mode = 2;
    s.color = (DisplayColor){COLOR_PQ, 1050, 125, 90, 65, -3, 2};
    s.crosshair = 3;
    s.lens_flares = false;
    s.contrast_lighting = false;
    s.video.msaa = 4;
    s.video.anisotropy = 16;
    s.video.texture_filter = TEX_MMPX4;
    s.video.downsample = DOWN_LANCZOS;
    s.use_modern_pad = s.invert_stick_y = true;
    s.modern_pad[ACT_OVERLAY] = SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1;
    assert(settings_profile(&s) == PRESET_CUSTOM);
    assert(settings_save(&s,argv[1]));
    settings_defaults(&t);
    assert(settings_load(&t,argv[1]));
    assert(!memcmp(&s.color,&t.color,sizeof s.color));
    assert(!memcmp(&s.video,&t.video,sizeof s.video) && t.pgxp_depth && !t.pgxp_world && t.extras && t.automap);
    assert(t.legacy_60 && t.legacy_balance);
    assert(modern_pad_active(&t) && t.invert_stick_y && t.stick_direct);
    assert(!memcmp(s.modern_pad, t.modern_pad, sizeof s.modern_pad));
    assert(!memcmp(s.pad, t.pad, sizeof s.pad));
    assert(t.mouse_look && t.quick_save && t.widescreen && !strcmp(t.loc_lang,"ru"));
    assert(t.audio_mode == 2);
    assert(t.modern_lighting && !t.contrast_lighting && !t.lens_flares && t.crosshair == 3);
    char text[64];
    assert(!strcmp(action_label(&t,ACT_RELOAD,0,SDL_GAMEPAD_TYPE_UNKNOWN,text,sizeof text),"Wheel Up"));
    assert(!strcmp(action_label(&t,ACT_INTERACT,2,SDL_GAMEPAD_TYPE_XBOXONE,text,sizeof text),"A"));
    assert(!strcmp(action_label(&t,ACT_INTERACT,2,SDL_GAMEPAD_TYPE_PS5,text,sizeof text),"Cross"));
    InputState in;
    assert(SDL_Init(0));
    input_wheel(1);
    input_read(&t,NULL,0,true,&in);
    assert(in.held[ACT_RELOAD] && !in.buttons);
    input_read(&t,NULL,0,true,&in);
    assert(!in.held[ACT_RELOAD]);
    settings_preset(&t,PRESET_VANILLA);
    assert(settings_profile(&t) == PRESET_VANILLA && !t.pgxp && !t.extras && !t.automap);
    assert(t.key[ACT_RELOAD][0] == BIND_WHEEL_UP && t.video.msaa == 0);
    assert(t.audio_mode == 0);
    assert(t.crosshair == 3); /* Keep explicit choices across presets. */
    assert(!t.legacy_60 && !t.legacy_balance);
    assert(!t.mouse_look && !t.quick_save && !t.widescreen && !t.modern_hud);
    assert(!t.video.texture_cache && !t.video.mipmaps && !strcmp(t.loc_lang,"ru"));
    f = fopen(argv[1], "w");
    assert(f);
    fputs("[legacy]\nmodern_controls = true\n[controller]\ninteract = lefttrigger\n", f);
    fclose(f);
    settings_defaults(&t);
    assert(settings_load(&t, argv[1]));
    assert(!t.use_modern_pad && t.pad[ACT_INTERACT] == PAD_TRIGGER_L);
    SDL_Quit();
    return 0;
}
