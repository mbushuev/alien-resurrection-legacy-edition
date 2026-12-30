/*
 * Stage 5: HD UTF-8 Typography & Dynamic Button Icon Overlay Renderer.
 */
#include "hd_text.h"
#include "../runtime/auriga.h"
#include "../platform/settings.h"
#include "render.h"
#include "shaders_gen.h"
#include "ui_icons_atlas.h"
#include "../runtime/controls_stage4.h"
#include "../runtime/psx.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "../../third_party/imgui/imstb_truetype.h"
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

bool g_hd_text_enabled = false;
char g_hd_text_lang[16] = "en";
LocPlatform g_hd_text_plat = LOC_PLAT_PC;
bool g_hd_text_trace = false;
bool g_trace_hud_layout = false;

/* ------------------------------------------------------------------ */
/* Geometry matching k_draw_vert / HwVertex layout                     */

typedef struct HdQuadVert {
    float x, y;
    uint8_t r, g, b, a;
    float u, v;
    uint32_t info[4];
    float w;
} HdQuadVert;

#define HD_MAX_CMDS   256
#define HD_MAX_QUADS  4096
#define HD_MAX_VERTS  (HD_MAX_QUADS * 6)
#define HD_ATLAS_W    1024
#define HD_ATLAS_H    1024
#define HD_FONT_PX    32.0f
#define HD_FONT_COUNT 3

typedef struct HdTextCmd {
    char utf8[256];
    int align;
    int x, y;
    int font_id;
    int blend_mode;
    uint32_t psx_rgb;
} HdTextCmd;

typedef struct HdTextQueue {
    HdTextCmd cmds[HD_MAX_CMDS];
    int count, cursor_y;
} HdTextQueue;

typedef struct BakedGlyph {
    uint32_t cp;
    float u0, v0, u1, v1;
    float xoff, yoff, w, h;
    float advance;
} BakedGlyph;

#define HD_MAX_GLYPHS 320

typedef struct BakedFont {
    BakedGlyph glyphs[HD_MAX_GLYPHS];
    int nglyphs;
    float ascent;
    float descent;
    float line_gap;
    float px_height;
} BakedFont;

typedef enum HdTexId {
    HD_TEX_FONT = 0,
    HD_TEX_ICON = 1,
    HD_TEX_PANEL = 2,
    HD_TEX_WHEEL = 3,
    HD_TEX_WEAPONS = 4,
    HD_TEX_SCREEN = 5,
    HD_TEX_LOGO = 6,
    HD_TEX_TRACKER = 7
} HdTexId;

#define HD_ANIM_SLOTS 32
#define HD_ANIM_CHARS 128

typedef struct TextAnimSlot {
    bool used;
    int x, y, font_id;
    uint32_t last_seen_vb;
    int cp_count;
    uint32_t cps[HD_ANIM_CHARS];
    uint32_t born_vb[HD_ANIM_CHARS];
} TextAnimSlot;

typedef enum HdScreenId {
    HD_SCR_NONE = 0,
    HD_SCR_SPLASH_DARK = 1,
    HD_SCR_LOAD_GENERIC = 2,
    HD_SCR_LOAD_RIPLEY = 3,
    HD_SCR_LOAD_CALL = 4,
    HD_SCR_LOAD_DISTEPHANO = 5,
    HD_SCR_LOAD_CHRISTIE = 6,
    HD_SCR_CALIB = 7,
    HD_SCR_COUNT = 8
} HdScreenId;

typedef struct HdBatch {
    uint32_t first;
    uint32_t count;
    uint8_t tex_id;
} HdBatch;

#define TW_MAX_LINES 16

typedef struct TwState {
    uint32_t active_start;
    int en_skip0;
    int en_len;
    int en_nlines;
    char en_raw[512];
    int en_lstart[TW_MAX_LINES];
    int en_lend[TW_MAX_LINES];
    char en_lines[TW_MAX_LINES][40];
    char tr_lines[TW_MAX_LINES][160];
    int tr_line_cps[TW_MAX_LINES];
    char slot_prev_en[4][34];
    char slot_tr[4][160];
} TwState;

static struct {
    LocEngine *loc;
    LocEngine *en_loc; /* English source mirror for RAM-copied / typewriter subtitles */
    bool loc_ready;
    char root_dir[512];

    uint32_t main_ptrs[384];
    uint16_t main_count;
    uint32_t lvl_ptrs[160];
    uint16_t lvl_count;
    TwState tw;

    BakedFont fonts[HD_FONT_COUNT];
    uint8_t *font_atlas_rgba;
    bool font_baked;

    HdTextQueue back;
    HdTextQueue front;
    bool have_front;

    /* GPU state */
    SDL_GPUDevice *dev;
    SDL_GPUTexture *font_tex;
    SDL_GPUTexture *icon_tex;
    SDL_GPUTexture *panel_tex;
    SDL_GPUTexture *wheel_tex;
    SDL_GPUTexture *weapons_tex;
    SDL_GPUTexture *logo_tex;
    SDL_GPUTexture *tracker_tex;
    bool slim_tracker;
    SDL_GPUTexture *screen_tex[HD_SCR_COUNT];
    bool screen_tried[HD_SCR_COUNT];
    HdScreenId active_screen;
    bool screen_vram_dirty;
    float load_bar_pct;
    uint32_t screen_enter_tick;
    uint32_t anim_frame;
    TextAnimSlot text_anim[HD_ANIM_SLOTS];
    SDL_GPUSampler *sampler;
    SDL_GPUBuffer *vbuf;
    SDL_GPUTransferBuffer *vtb;
    SDL_GPUGraphicsPipeline *pipe_off;
    SDL_GPUGraphicsPipeline *pipe_win;

    HdQuadVert verts[HD_MAX_VERTS];
    uint32_t nverts;
    HdBatch batches[256];
    uint32_t nbatches;
} T;

/* ------------------------------------------------------------------ */
/* Helpers: UTF-8 decoding, asset root discovery, file loading         */

static uint32_t utf8_next(const char **pp) {
    const unsigned char *s = (const unsigned char *)*pp;
    if (!*s) return 0;
    uint32_t cp;
    if (s[0] < 0x80) {
        cp = s[0]; *pp += 1;
    } else if ((s[0] & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) {
        cp = ((uint32_t)(s[0] & 0x1F) << 6) | (uint32_t)(s[1] & 0x3F);
        *pp += 2;
    } else if ((s[0] & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
        cp = ((uint32_t)(s[0] & 0x0F) << 12) | ((uint32_t)(s[1] & 0x3F) << 6) | (uint32_t)(s[2] & 0x3F);
        *pp += 3;
    } else if ((s[0] & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80) {
        cp = ((uint32_t)(s[0] & 0x07) << 18) | ((uint32_t)(s[1] & 0x3F) << 12) |
             ((uint32_t)(s[2] & 0x3F) << 6) | (uint32_t)(s[3] & 0x3F);
        *pp += 4;
    } else {
        cp = '?'; *pp += 1;
    }
    return cp;
}

static bool file_exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fclose(f);
    return true;
}

static uint8_t *read_whole_file(const char *path, size_t *out_size) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    if (sz <= 0) { fclose(f); return NULL; }
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) { fclose(f); return NULL; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        free(buf); fclose(f); return NULL;
    }
    fclose(f);
    if (out_size) *out_size = (size_t)sz;
    return buf;
}

static bool find_asset_root(char *out, size_t cap) {
    const char *base = SDL_GetBasePath();
    const char *candidates[6];
    char buf0[512] = "", buf1[512] = "", buf2[512] = "";
    int n = 0;
    if (base && base[0]) {
        snprintf(buf0, sizeof buf0, "%s", base);
        snprintf(buf1, sizeof buf1, "%s..", base);
        snprintf(buf2, sizeof buf2, "%s../..", base);
        candidates[n++] = buf0;
        candidates[n++] = buf1;
        candidates[n++] = buf2;
    }
    candidates[n++] = ".";
    candidates[n++] = "..";
    candidates[n++] = "../..";

    for (int i = 0; i < n; i++) {
        char probe[640];
        snprintf(probe, sizeof probe, "%s/localization/locales/en.json", candidates[i]);
        if (file_exists(probe)) {
            snprintf(out, cap, "%s", candidates[i]);
            return true;
        }
    }
    return false;
}

/* ------------------------------------------------------------------ */
/* TrueType baking into 1024x1024 premultiplied RGBA8 atlas            */

static int collect_codepoints(uint32_t *out, int cap) {
    int n = 0;
    for (uint32_t cp = 0x0020; cp <= 0x007E && n < cap; cp++) out[n++] = cp;
    for (uint32_t cp = 0x00A0; cp <= 0x00FF && n < cap; cp++) out[n++] = cp;
    static const uint32_t extra[] = {
        0x0152, 0x0153, 0x0178, 0x0401, 0x0451,
        0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D,
        0x2022, 0x2026, 0x2116, 0x00D7
    };
    for (size_t i = 0; i < sizeof(extra) / sizeof(extra[0]) && n < cap; i++)
        out[n++] = extra[i];
    for (uint32_t cp = 0x0410; cp <= 0x044F && n < cap; cp++) out[n++] = cp;
    return n;
}

static bool bake_fonts(void) {
    if (T.font_baked) return true;
    static const char *font_files[HD_FONT_COUNT] = {
        "localization/fonts/Jura-Bold.ttf",
        "localization/fonts/Exo2-SemiBold.ttf",
        "localization/fonts/IBMPlexMono-Bold.ttf"
    };
    T.font_atlas_rgba = (uint8_t *)calloc((size_t)HD_ATLAS_W * HD_ATLAS_H * 4, 1);
    if (!T.font_atlas_rgba) return false;

    uint32_t cps[HD_MAX_GLYPHS];
    int ncp = collect_codepoints(cps, HD_MAX_GLYPHS);
    int pen_x = 2, pen_y = 2, row_h = 0;

    for (int fi = 0; fi < HD_FONT_COUNT; fi++) {
        char path[640];
        snprintf(path, sizeof path, "%s/%s", T.root_dir, font_files[fi]);
        size_t sz = 0;
        uint8_t *ttf = read_whole_file(path, &sz);
        if (!ttf) {
            LOGW("hd_text", "missing font: %s", path);
            continue;
        }
        stbtt_fontinfo info;
        if (!stbtt_InitFont(&info, ttf, stbtt_GetFontOffsetForIndex(ttf, 0))) {
            free(ttf);
            LOGW("hd_text", "invalid TTF: %s", path);
            continue;
        }
        float scale = stbtt_ScaleForPixelHeight(&info, HD_FONT_PX);
        int asc = 0, desc = 0, lgap = 0;
        stbtt_GetFontVMetrics(&info, &asc, &desc, &lgap);
        BakedFont *bf = &T.fonts[fi];
        bf->nglyphs = 0;
        bf->ascent = (float)asc * scale;
        bf->descent = (float)desc * scale;
        bf->line_gap = (float)lgap * scale;
        bf->px_height = HD_FONT_PX;

        for (int i = 0; i < ncp && bf->nglyphs < HD_MAX_GLYPHS; i++) {
            uint32_t cp = cps[i];
            int adv = 0, lsb = 0;
            stbtt_GetCodepointHMetrics(&info, (int)cp, &adv, &lsb);
            int gw = 0, gh = 0, xoff = 0, yoff = 0;
            unsigned char *bmp = stbtt_GetCodepointBitmap(&info, scale, scale, (int)cp,
                                                          &gw, &gh, &xoff, &yoff);
            BakedGlyph *g = &bf->glyphs[bf->nglyphs++];
            memset(g, 0, sizeof *g);
            g->cp = cp;
            g->advance = (float)adv * scale;
            g->xoff = (float)xoff;
            g->yoff = (float)yoff;
            g->w = (float)gw;
            g->h = (float)gh;

            if (bmp && gw > 0 && gh > 0) {
                if (pen_x + gw + 2 >= HD_ATLAS_W) {
                    pen_x = 2;
                    pen_y += row_h + 2;
                    row_h = 0;
                }
                if (pen_y + gh + 2 < HD_ATLAS_H) {
                    for (int y = 0; y < gh; y++) {
                        for (int x = 0; x < gw; x++) {
                            uint8_t a = bmp[y * gw + x];
                            uint8_t *dst = T.font_atlas_rgba +
                                ((size_t)(pen_y + y) * HD_ATLAS_W + (size_t)(pen_x + x)) * 4;
                            dst[0] = a; dst[1] = a; dst[2] = a; dst[3] = a;
                        }
                    }
                    g->u0 = (float)pen_x / (float)HD_ATLAS_W;
                    g->v0 = (float)pen_y / (float)HD_ATLAS_H;
                    g->u1 = (float)(pen_x + gw) / (float)HD_ATLAS_W;
                    g->v1 = (float)(pen_y + gh) / (float)HD_ATLAS_H;
                    pen_x += gw + 2;
                    if (gh > row_h) row_h = gh;
                }
            }
            if (bmp) stbtt_FreeBitmap(bmp, NULL);
        }
        free(ttf);
        LOGI("hd_text", "baked font %d (%s): %d glyphs (atlas y=%d/%d)",
             fi, font_files[fi], bf->nglyphs, pen_y + row_h, HD_ATLAS_H);
    }
    for (int i = 0; i < HD_FONT_COUNT; ++i) {
        if (!T.fonts[i].nglyphs) {
            free(T.font_atlas_rgba);
            T.font_atlas_rgba = NULL;
            return false;
        }
    }
    /* Solid 4x4 white swatch at (1018, 1018) for Stage 4 HUD bars & radial wheel panels */
    for (int y = HD_ATLAS_H - 6; y < HD_ATLAS_H - 2; y++) {
        for (int x = HD_ATLAS_W - 6; x < HD_ATLAS_W - 2; x++) {
            uint8_t *dst = T.font_atlas_rgba + ((size_t)y * HD_ATLAS_W + (size_t)x) * 4;
            dst[0] = dst[1] = dst[2] = dst[3] = 255;
        }
    }
    T.font_baked = true;
    return true;
}

static const BakedGlyph *find_glyph(const BakedFont *bf, uint32_t cp) {
    for (int i = 0; i < bf->nglyphs; i++)
        if (bf->glyphs[i].cp == cp)
            return &bf->glyphs[i];
    for (int i = 0; i < bf->nglyphs; i++)
        if (bf->glyphs[i].cp == '?')
            return &bf->glyphs[i];
    return bf->nglyphs ? &bf->glyphs[0] : NULL;
}

/* Heuristic: short numeric/timer strings use IBM Plex Mono */
static int choose_font_index(const char *utf8, int font_id) {
    if (font_id == 0) return 0; /* Jura-Bold headers */
    bool has_digit = false, only_num = true;
    for (const char *p = utf8; *p; p++) {
        unsigned char ch = (unsigned char)*p;
        if (ch >= '0' && ch <= '9') { has_digit = true; continue; }
        if (ch == ':' || ch == '/' || ch == '%' || ch == '.' || ch == '-' || ch == ' ')
            continue;
        only_num = false;
        break;
    }
    if (has_digit && only_num) return 2; /* IBM Plex Mono */
    return 1; /* Exo 2 SemiBold */
}

/* Virtual pixel height per PS1 font_id (in 320x240 native coordinates) */
static float virtual_font_px(int font_id) {
    return (font_id == 0) ? 12.5f : 10.5f;
}

static float virtual_line_height(int font_id) {
    return (font_id == 0) ? 11.0f : 10.0f;
}

/* ------------------------------------------------------------------ */
/* Locale init / shutdown & guest hooks                                */

/* SDL identifies physical positions. The Switch atlas lacks D-pad and
 * thumbstick glyphs, so use the matching direction/stick from the Xbox set. */
static int pad_glyph(int code) {
    static const struct { int code, xbox, ps, sw; } buttons[] = {
#define ICON(b,x,p,s) {b, UI_ICON_BTN_XBOX_##x, UI_ICON_BTN_PS_##p, UI_ICON_BTN_##s}
        ICON(SDL_GAMEPAD_BUTTON_SOUTH, A, CROSS, SWITCH_B),
        ICON(SDL_GAMEPAD_BUTTON_EAST, B, CIRCLE, SWITCH_A),
        ICON(SDL_GAMEPAD_BUTTON_WEST, X, SQUARE, SWITCH_Y),
        ICON(SDL_GAMEPAD_BUTTON_NORTH, Y, TRIANGLE, SWITCH_X),
        ICON(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, LB, L1, SWITCH_L),
        ICON(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, RB, R1, SWITCH_R),
        ICON(PAD_TRIGGER_L, LT, L2, SWITCH_ZL),
        ICON(PAD_TRIGGER_R, RT, R2, SWITCH_ZR),
        ICON(SDL_GAMEPAD_BUTTON_LEFT_STICK, LS, L3, XBOX_LS),
        ICON(SDL_GAMEPAD_BUTTON_RIGHT_STICK, RS, R3, XBOX_RS),
        ICON(SDL_GAMEPAD_BUTTON_DPAD_UP, DPAD_UP, DPAD_UP, XBOX_DPAD_UP),
        ICON(SDL_GAMEPAD_BUTTON_DPAD_DOWN, DPAD_DOWN, DPAD_DOWN, XBOX_DPAD_DOWN),
        ICON(SDL_GAMEPAD_BUTTON_DPAD_LEFT, DPAD_LEFT, DPAD_LEFT, XBOX_DPAD_LEFT),
        ICON(SDL_GAMEPAD_BUTTON_DPAD_RIGHT, DPAD_RIGHT, DPAD_RIGHT, XBOX_DPAD_RIGHT),
        ICON(SDL_GAMEPAD_BUTTON_START, MENU, OPTIONS, SWITCH_PLUS),
        ICON(SDL_GAMEPAD_BUTTON_BACK, VIEW, CREATE, SWITCH_MINUS)
#undef ICON
    };
    for (size_t i = 0; i < SDL_arraysize(buttons); ++i)
        if (buttons[i].code == code)
            return g_hd_text_plat == LOC_PLAT_PS ? buttons[i].ps :
                   g_hd_text_plat == LOC_PLAT_SWITCH ? buttons[i].sw : buttons[i].xbox;
    return -1;
}

void hd_text_gamepad_icons(const Settings *settings) {
    if (!T.loc) return;
    loc_reset_action_icons(T.loc);
    if (!modern_pad_active(settings) || g_hd_text_plat == LOC_PLAT_PC) return;
    static const struct { LocActionId loc; Action action; } map[] = {
        {LOC_ACT_INTERACT, ACT_INTERACT}, {LOC_ACT_RELOAD, ACT_RELOAD},
        {LOC_ACT_FLASHLIGHT, ACT_FLASHLIGHT}, {LOC_ACT_FIRE, ACT_R1},
        {LOC_ACT_CROUCH, ACT_CROSS}, {LOC_ACT_SPRINT, ACT_SPRINT},
        {LOC_ACT_QUICK_TURN, ACT_R3}, {LOC_ACT_USE_ITEM, ACT_USE_ITEM},
        {LOC_ACT_WEAPON_WHEEL, ACT_WEAPON_WHEEL}, {LOC_ACT_ITEM_WHEEL, ACT_ITEM_WHEEL},
        {LOC_ACT_WEAPON_NEXT, ACT_L1}, {LOC_ACT_WEAPON_PREV, ACT_L2},
        {LOC_ACT_ITEM_NEXT, ACT_TRIANGLE}, {LOC_ACT_ITEM_PREV, ACT_SQUARE},
        {LOC_ACT_PAUSE, ACT_START}
    };
    for (size_t i = 0; i < SDL_arraysize(map); ++i)
        loc_set_action_icon(T.loc, g_hd_text_plat, map[i].loc, pad_glyph(settings->modern_pad[map[i].action]));
}

bool hd_text_init_locale(const char *lang_code, LocPlatform plat) {
    if (!find_asset_root(T.root_dir, sizeof T.root_dir)) {
        LOGW("hd_text", "localization/ assets not found; HD text disabled");
        return false;
    }
    if (!T.loc)
        T.loc = loc_create();
    if (!T.loc)
        return false;
    loc_set_platform(T.loc, plat);
    char path[640];
    snprintf(path, sizeof path, "%s/localization/locales/%s.json",
             T.root_dir, (lang_code && lang_code[0]) ? lang_code : "en");
    if (!loc_load_file(T.loc, path)) {
        LOGW("hd_text", "failed to load locale %s", path);
        return false;
    }
    if (!T.en_loc)
        T.en_loc = loc_create();
    if (T.en_loc) {
        char en_path[640];
        snprintf(en_path, sizeof en_path, "%s/localization/locales/en.json", T.root_dir);
        loc_load_file(T.en_loc, en_path);
    }
    T.loc_ready = true;
    if (!T.font_baked)
        bake_fonts();
    if (!T.font_baked) return false;
    /* Re-register any already-captured .TUK banks so live language switching in F2 updates immediately! */
    if (T.main_count > 0) {
        uint32_t ptrs[384];
        for (uint16_t i = 0; i < T.main_count; i++) ptrs[i] = 0x80000000u | T.main_ptrs[i];
        loc_register_tuk_bank(T.loc, "TEXTUK.TUK", ptrs, T.main_count, "", true);
    }
    if (T.lvl_count > 0) {
        uint32_t ptrs[160];
        for (uint16_t i = 0; i < T.lvl_count; i++) ptrs[i] = 0x80000000u | T.lvl_ptrs[i];
        char first_buf[128] = "";
        size_t n = 0;
        while (n + 1 < sizeof first_buf) {
            uint8_t ch = mem_r8(ptrs[0] + (uint32_t)n);
            if (ch == 0u) break;
            first_buf[n++] = (char)ch;
        }
        first_buf[n] = '\0';
        loc_register_tuk_bank(T.loc, NULL, ptrs, T.lvl_count, first_buf, false);
        memset(&T.tw, 0, sizeof T.tw);
    }
    LOGI("hd_text", "loaded locale '%s' (banks=%u, ui=%u), platform=%d, root=%s",
         (lang_code && lang_code[0]) ? lang_code : "en", (unsigned)loc_bank_count(T.loc),
         (unsigned)loc_ui_count(T.loc), (int)plat, T.root_dir);
    return true;
}

void hd_text_shutdown_locale(void) {
    if (T.loc) {
        loc_destroy(T.loc);
        T.loc = NULL;
    }
    if (T.en_loc) {
        loc_destroy(T.en_loc);
        T.en_loc = NULL;
    }
    T.loc_ready = false;
    free(T.font_atlas_rgba);
    T.font_atlas_rgba = NULL;
    T.font_baked = false;
}

void hd_text_on_tuk_fixup(uint32_t bank_base, uint16_t count, const uint32_t *guest_ptrs,
                          const char *(*read_cstr)(uint32_t addr, char *buf, size_t cap)) {
    if (count == 0 || !guest_ptrs) return;
    bool is_main = ((bank_base & 0x1FFFFFFFu) == (rg(0x800BC1B0u) & 0x1FFFFFFFu));
    if (is_main) {
        T.main_count = count < 384 ? count : 384;
        for (uint16_t i = 0; i < T.main_count; i++)
            T.main_ptrs[i] = guest_ptrs[i] & 0x1FFFFFFFu;
    } else {
        T.lvl_count = count < 160 ? count : 160;
        for (uint16_t i = 0; i < T.lvl_count; i++)
            T.lvl_ptrs[i] = guest_ptrs[i] & 0x1FFFFFFFu;
        memset(&T.tw, 0, sizeof T.tw);
    }
    if (!T.loc_ready || !T.loc) return;
    char first_buf[128] = "";
    if (read_cstr)
        read_cstr(guest_ptrs[0], first_buf, sizeof first_buf);
    bool ok = loc_register_tuk_bank(T.loc, is_main ? "TEXTUK.TUK" : NULL,
                                    guest_ptrs, count, first_buf, is_main);
    LOGI("hd_text", "registered .TUK bank base=0x%08X count=%u main=%d first=\"%s\" -> ok=%d",
         bank_base, (unsigned)count, (int)is_main, first_buf, (int)ok);
}

static size_t utf8_count_cps(const char *s, size_t byte_len) {
    size_t n = 0;
    const char *p = s, *pe = s + byte_len;
    while (p < pe && *p) { utf8_next(&p); n++; }
    return n;
}

static void utf8_copy_n_cps(const char *src, int max_cps, char *dst, size_t cap) {
    if (!dst || cap == 0) return;
    if (!src || max_cps <= 0) { dst[0] = '\0'; return; }
    const char *p = src;
    int taken = 0;
    while (*p && taken < max_cps) {
        const char *next = p;
        utf8_next(&next);
        size_t clen = (size_t)(next - p);
        if ((size_t)(p - src) + clen >= cap) break;
        p = next;
        taken++;
    }
    size_t bytes = (size_t)(p - src);
    if (bytes >= cap) bytes = cap - 1;
    memcpy(dst, src, bytes);
    dst[bytes] = '\0';
}

/* Locate the registered .TUK string start address containing a live typewriter cursor ptr */
static bool find_tuk_string_containing(uint32_t cur_ptr, uint32_t *out_start) {
    uint32_t cur = cur_ptr & 0x1FFFFFFFu;
    if (cur == 0u || cur >= 0x1FFF00u) return false;
    uint32_t best = 0u;
    uint32_t best_dist = 1024u;
    for (int bank = 0; bank < 2; bank++) {
        const uint32_t *arr = (bank == 0) ? T.lvl_ptrs : T.main_ptrs;
        uint16_t cnt = (bank == 0) ? T.lvl_count : T.main_count;
        for (uint16_t i = 0; i < cnt; i++) {
            uint32_t p = arr[i];
            if (p != 0u && cur >= p && (cur - p) < best_dist) {
                best = p;
                best_dist = cur - p;
            }
        }
    }
    if (best == 0u) return false;
    /* Verify cur lies within [best, best + strlen(best) + 1] */
    uint32_t len = 0u;
    while (len < 512u && mem_r8(0x80000000u | (best + len)) != 0u) len++;
    if (cur > best + len + 1u) return false;
    *out_start = 0x80000000u | best;
    return true;
}

/* Build lockstep wrapped lines matching ALIEN.BIN's 32-char typewriter (0x8002FE00) */
static void tw_prepare_message(uint32_t str_start) {
    memset(&T.tw.en_lstart, 0, sizeof T.tw.en_lstart);
    memset(&T.tw.en_lend, 0, sizeof T.tw.en_lend);
    memset(&T.tw.en_lines, 0, sizeof T.tw.en_lines);
    memset(&T.tw.tr_lines, 0, sizeof T.tw.tr_lines);
    memset(&T.tw.tr_line_cps, 0, sizeof T.tw.tr_line_cps);
    T.tw.active_start = str_start;
    T.tw.en_nlines = 0;

    char en_raw[512];
    int elen = 0;
    while (elen < 510) {
        uint8_t ch = mem_r8(str_start + (uint32_t)elen);
        if (ch == 0u) break;
        en_raw[elen++] = (char)ch;
    }
    en_raw[elen] = '\0';
    memcpy(T.tw.en_raw, en_raw, (size_t)elen + 1u);
    T.tw.en_len = elen;

    int pos = 0;
    if (elen > 0 && (unsigned char)en_raw[0] >= 0x0Fu && (unsigned char)en_raw[0] <= 0x17u)
        pos = 1;
    T.tw.en_skip0 = pos;

    /* Simulate 0x8002FE00..0x8002FE84 exact 32-char word wrap (33-byte slot fits 32 chars + NUL -> wrap on > 32) */
    int col = 0, lstart = pos;
    while (pos < elen && T.tw.en_nlines < TW_MAX_LINES) {
        unsigned char c = (unsigned char)en_raw[pos];
        if (c == '\r' || c == '\n') {
            T.tw.en_lstart[T.tw.en_nlines] = lstart;
            T.tw.en_lend[T.tw.en_nlines] = pos;
            T.tw.en_nlines++;
            pos++;
            while (pos < elen && (en_raw[pos] == '\r' || en_raw[pos] == '\n')) pos++;
            lstart = pos;
            col = 0;
            continue;
        }
        if (c == ' ') {
            /* Look ahead to next word length */
            int wlen = 0;
            while (pos + 1 + wlen < elen && en_raw[pos + 1 + wlen] != ' ' &&
                   en_raw[pos + 1 + wlen] != '\r' && en_raw[pos + 1 + wlen] != '\n')
                wlen++;
            if (col + 1 + wlen > 32) {
                T.tw.en_lstart[T.tw.en_nlines] = lstart;
                T.tw.en_lend[T.tw.en_nlines] = pos;
                T.tw.en_nlines++;
                pos++;
                lstart = pos;
                col = 0;
                continue;
            }
        }
        pos++;
        col++;
    }
    if (lstart < elen && T.tw.en_nlines < TW_MAX_LINES) {
        T.tw.en_lstart[T.tw.en_nlines] = lstart;
        T.tw.en_lend[T.tw.en_nlines] = elen;
        T.tw.en_nlines++;
    }
    if (T.tw.en_nlines <= 0) {
        T.tw.en_nlines = 1;
        T.tw.en_lstart[0] = T.tw.en_skip0;
        T.tw.en_lend[0] = elen;
    }
    for (int i = 0; i < T.tw.en_nlines; i++) {
        int l0 = T.tw.en_lstart[i], l1 = T.tw.en_lend[i];
        int n = (l1 > l0) ? (l1 - l0) : 0;
        if (n >= (int)sizeof T.tw.en_lines[i]) n = (int)sizeof(T.tw.en_lines[i]) - 1;
        memcpy(T.tw.en_lines[i], en_raw + l0, (size_t)n);
        T.tw.en_lines[i][n] = '\0';
    }

    const char *tr_raw = loc_resolve_guest_ptr(T.loc, str_start);
    const char *tr = tr_raw ? tr_raw : en_raw;
    if ((unsigned char)tr[0] >= 0x0Fu && (unsigned char)tr[0] <= 0x17u) tr++;

    /* Flatten \r/\n into spaces when partitioning proportionally across exact E lines,
     * unless explicit line count matches E directly */
    int explicit_breaks = 1;
    for (const char *p = tr; *p; p++)
        if (*p == '\r' || *p == '\n') explicit_breaks++;

    int E = T.tw.en_nlines;
    if (explicit_breaks == E) {
        const char *p = tr;
        for (int i = 0; i < E; i++) {
            const char *e = p;
            while (*e && *e != '\r' && *e != '\n') e++;
            size_t blen = (size_t)(e - p);
            if (blen >= sizeof T.tw.tr_lines[i]) blen = sizeof(T.tw.tr_lines[i]) - 1;
            memcpy(T.tw.tr_lines[i], p, blen);
            T.tw.tr_lines[i][blen] = '\0';
            T.tw.tr_line_cps[i] = (int)utf8_count_cps(T.tw.tr_lines[i], blen);
            p = (*e) ? e + 1 : e;
        }
        return;
    }

    /* Normalize whitespace into a clean single-space UTF-8 string and split cleanly into E lines */
    char clean[512];
    size_t clen = 0;
    for (const char *p = tr; *p && clen + 1 < sizeof clean; p++) {
        char ch = (*p == '\r' || *p == '\n') ? ' ' : *p;
        if (ch == ' ' && (clen == 0 || clean[clen - 1] == ' ')) continue;
        clean[clen++] = ch;
    }
    while (clen > 0 && clean[clen - 1] == ' ') clen--;
    clean[clen] = '\0';

    size_t total_cps = utf8_count_cps(clean, clen);
    int total_en = (elen > T.tw.en_skip0) ? (elen - T.tw.en_skip0) : 1;
    const char *cur_p = clean;
    for (int i = 0; i < E; i++) {
        while (*cur_p == ' ') cur_p++;
        if (i == E - 1) {
            size_t rem = strlen(cur_p);
            if (rem >= sizeof T.tw.tr_lines[i]) rem = sizeof(T.tw.tr_lines[i]) - 1;
            memcpy(T.tw.tr_lines[i], cur_p, rem);
            T.tw.tr_lines[i][rem] = '\0';
        } else {
            int en_end_rel = T.tw.en_lend[i] - T.tw.en_skip0;
            size_t target_cp = (size_t)((double)total_cps * (double)en_end_rel / (double)total_en + 0.5);
            const char *tp = clean;
            for (size_t k = 0; k < target_cp && *tp; k++) utf8_next(&tp);
            if (tp < cur_p) tp = cur_p;
            /* Snap to nearest space boundary so words stay intact */
            const char *left = tp, *right = tp;
            while (left > cur_p && *left != ' ') left--;
            while (*right && *right != ' ') right++;
            const char *split = tp;
            if (*right == ' ' && (left <= cur_p || (right - tp) <= (tp - left)))
                split = right;
            else if (left > cur_p && *left == ' ')
                split = left;
            size_t blen = (size_t)(split - cur_p);
            if (blen >= sizeof T.tw.tr_lines[i]) blen = sizeof(T.tw.tr_lines[i]) - 1;
            memcpy(T.tw.tr_lines[i], cur_p, blen);
            T.tw.tr_lines[i][blen] = '\0';
            cur_p = (*split == ' ') ? split + 1 : split;
        }
        T.tw.tr_line_cps[i] = (int)utf8_count_cps(T.tw.tr_lines[i], strlen(T.tw.tr_lines[i]));
    }
}

/* Synchronize 0x800BDA2C[0..3] with exact character-by-character translated typewriter */
static const char *tw_resolve_slot(int slot) {
    char cur_en[4][34];
    for (int s = 0; s < 4; s++) {
        uint32_t addr = rg(0x800BDA2Cu) + (uint32_t)(s * 33);
        int k = 0;
        while (k < 33) {
            uint8_t ch = mem_r8(addr + (uint32_t)k);
            if (ch == 0u) break;
            cur_en[s][k++] = (char)ch;
        }
        cur_en[s][k] = '\0';
    }

    /* Detect 1-line upward scroll in ALIEN.BIN (0x8002FCA0 shifts lines[1..3] -> lines[0..2]) */
    bool scrolled = false;
    for (int s = 0; s < 3; s++) {
        if (T.tw.slot_prev_en[s + 1][0] != '\0' &&
            strcmp(cur_en[s], T.tw.slot_prev_en[s + 1]) == 0 &&
            strcmp(cur_en[s], T.tw.slot_prev_en[s]) != 0) {
            scrolled = true;
            break;
        }
    }
    if (scrolled) {
        for (int s = 0; s < 3; s++)
            memcpy(T.tw.slot_tr[s], T.tw.slot_tr[s + 1], sizeof T.tw.slot_tr[s]);
        T.tw.slot_tr[3][0] = '\0';
    }
    for (int s = 0; s < 4; s++) {
        if (cur_en[s][0] == '\0')
            T.tw.slot_tr[s][0] = '\0';
        memcpy(T.tw.slot_prev_en[s], cur_en[s], sizeof cur_en[s]);
    }

    uint32_t cur_src_ptr = mem_r32(rg(0x800BD9B0u) + 0x10u);
    uint32_t str_start = 0u;
    if (cur_src_ptr != 0u && find_tuk_string_containing(cur_src_ptr, &str_start)) {
        if (str_start != T.tw.active_start)
            tw_prepare_message(str_start);
        int en_pos = (int)((cur_src_ptr & 0x1FFFFFFFu) - (str_start & 0x1FFFFFFFu));

        /* Match cur_en[3] by exact prefix against en_lines[i] so scroll-pause (0x0D) never
         * prematurely overwrites a finished line with the first character of the next line! */
        int li = -1;
        size_t en3_len = strlen(cur_en[3]);
        if (en3_len > 0) {
            int best_dist = 1000000;
            for (int i = 0; i < T.tw.en_nlines; i++) {
                if (strncmp(T.tw.en_lines[i], cur_en[3], en3_len) == 0) {
                    int dist = abs(T.tw.en_lstart[i] + (int)en3_len - en_pos);
                    if (dist < best_dist) { best_dist = dist; li = i; }
                }
            }
            /* Safety net: if ALIEN.BIN wrapped a word slightly differently than our estimate,
             * verify cur_en[3] matches the active en_raw right at en_pos so we NEVER flash raw English! */
            if (li < 0) {
                bool belongs = false;
                for (int delta = -2; delta <= 2 && !belongs; delta++) {
                    int cand_start = en_pos + delta - (int)en3_len;
                    if (cand_start >= 0 && cand_start + (int)en3_len <= T.tw.en_len &&
                        strncmp(T.tw.en_raw + cand_start, cur_en[3], en3_len) == 0)
                        belongs = true;
                }
                if (belongs) {
                    int best_i = T.tw.en_nlines - 1;
                    for (int i = 0; i < T.tw.en_nlines; i++) {
                        if (en_pos <= T.tw.en_lend[i] + 2) { best_i = i; break; }
                    }
                    li = best_i;
                }
            }
        }
        if (li < 0) {
            /* Slot 3 does not match any line of the active voice message (e.g. an item pickup
             * notice interrupted voice subtitles) — do NOT duplicate the voice line here! */
            T.tw.slot_tr[3][0] = '\0';
        } else if (en3_len > 0) {
            /* Reveal current line (slot 3) strictly character-by-character in lockstep with SPU beeps */
            int l0 = T.tw.en_lstart[li], l1 = T.tw.en_lend[li];
            int line_len = (l1 > l0) ? (l1 - l0) : 1;
            int typed = (int)en3_len;
            if (typed < 1) typed = 1;
            if (typed > line_len) typed = line_len;
            int total_cps = T.tw.tr_line_cps[li];
            int reveal = (total_cps * typed + line_len - 1) / line_len;
            if (reveal < 1 && total_cps > 0) reveal = 1;
            if (reveal > total_cps) reveal = total_cps;
            utf8_copy_n_cps(T.tw.tr_lines[li], reveal, T.tw.slot_tr[3], sizeof T.tw.slot_tr[3]);
            /* Backfill already-scrolled lines of the same message if empty (e.g. mid-message load) */
            for (int back = 1; back <= 3; back++) {
                int s = 3 - back;
                int prev_li = li - back;
                if (prev_li >= 0 && cur_en[s][0] != '\0' && T.tw.slot_tr[s][0] == '\0')
                    snprintf(T.tw.slot_tr[s], sizeof T.tw.slot_tr[s], "%s", T.tw.tr_lines[prev_li]);
            }
        }
    }

    if (T.tw.slot_tr[slot][0] != '\0')
        return T.tw.slot_tr[slot];
    return NULL;
}

static const char *k_known_banks[] = {
    "TEXTUK.TUK",
    "LEV01UK.TUK", "LEV02UK.TUK", "LEV03UK.TUK", "LEV04UK.TUK", "LEV05UK.TUK",
    "LEV06UK.TUK", "LEV07UK.TUK", "LEV08UK.TUK", "LEV09UK.TUK", "LEV12UK.TUK"
};

static const char *strip_speaker_prefix(const char *s) {
    if (!s) return "";
    unsigned char c0 = (unsigned char)s[0];
    if (c0 >= 0x0Fu && c0 <= 0x17u) return s + 1;
    return s;
}

/* Match RAM-copied / typewriter-buffered English string back to (bank, idx) in active locale */
static const char *match_english_fallback(const char *raw, char *out_buf, size_t out_cap) {
    if (!T.en_loc || !T.loc || !raw || !raw[0]) return NULL;
    const char *needle = strip_speaker_prefix(raw);
    size_t nlen = strlen(needle);
    if (nlen < 3) return NULL;

    for (size_t b = 0; b < sizeof(k_known_banks) / sizeof(k_known_banks[0]); b++) {
        const char *bname = k_known_banks[b];
        for (uint16_t idx = 0; idx < 350; idx++) {
            const char *en_s = loc_get_bank_string(T.en_loc, bname, idx);
            if (!en_s) break;
            const char *en_clean = strip_speaker_prefix(en_s);
            if (strcmp(en_clean, needle) == 0) {
                const char *tr = loc_get_bank_string(T.loc, bname, idx);
                if (tr) return tr;
            }
        }
    }
    /* Line-by-line match (ALIEN.BIN splits multi-line radio/intercom subtitles on \r/\n) */
    for (size_t b = 0; b < sizeof(k_known_banks) / sizeof(k_known_banks[0]); b++) {
        const char *bname = k_known_banks[b];
        for (uint16_t idx = 0; idx < 350; idx++) {
            const char *en_s = loc_get_bank_string(T.en_loc, bname, idx);
            if (!en_s) break;
            const char *en_clean = strip_speaker_prefix(en_s);
            const char *tr = loc_get_bank_string(T.loc, bname, idx);
            if (!tr) continue;
            const char *tr_clean = strip_speaker_prefix(tr);

            /* Walk matching line indices in en_clean and tr_clean */
            const char *ep = en_clean, *tp = tr_clean;
            while (*ep && *tp) {
                const char *ee = ep;
                while (*ee && *ee != '\r' && *ee != '\n') ee++;
                const char *te = tp;
                while (*te && *te != '\r' && *te != '\n') te++;
                size_t elen = (size_t)(ee - ep);
                size_t tlen = (size_t)(te - tp);
                if (elen == nlen && strncmp(ep, needle, nlen) == 0) {
                    size_t copy = tlen < out_cap - 1 ? tlen : out_cap - 1;
                    memcpy(out_buf, tp, copy);
                    out_buf[copy] = '\0';
                    return out_buf;
                }
                ep = (*ee) ? ee + 1 : ee;
                tp = (*te) ? te + 1 : te;
            }

            /* Runtime word-wrapped substring match (strict word boundaries + >=12 chars
             * so partial prefixes like "WAREH" NEVER misfire onto unrelated dictionary lines!) */
            if (nlen >= 12) {
                const char *hit = strstr(en_clean, needle);
                bool left_ok = (hit != NULL) && (hit == en_clean || hit[-1] == ' ' || hit[-1] == '\r' || hit[-1] == '\n');
                bool right_ok = (hit != NULL) && (hit[nlen] == '\0' || hit[nlen] == ' ' || hit[nlen] == '\r' || hit[nlen] == '\n');
                if (hit && left_ok && right_ok) {
                    size_t elen = strlen(en_clean);
                    size_t off = (size_t)(hit - en_clean);
                    size_t total_cps = 0;
                    for (const char *q = tr_clean; *q; ) { utf8_next(&q); total_cps++; }
                    size_t cp0 = (size_t)((double)total_cps * (double)off / (double)elen + 0.5);
                    size_t cp1 = (size_t)((double)total_cps * (double)(off + nlen) / (double)elen + 0.5);
                    if (cp1 > total_cps) cp1 = total_cps;
                    /* Convert codepoint indices to byte offsets */
                    const char *p0 = tr_clean, *p1 = tr_clean;
                    for (size_t k = 0; k < cp0 && *p0; k++) utf8_next(&p0);
                    for (size_t k = 0; k < cp1 && *p1; k++) utf8_next(&p1);
                    /* Snap to word boundaries so Cyrillic words are never split mid-word */
                    if (off > 0 && p0 > tr_clean && p0[-1] != ' ') {
                        while (*p0 && *p0 != ' ') utf8_next(&p0);
                        while (*p0 == ' ') p0++;
                    }
                    if (off + nlen < elen && *p1 && *p1 != ' ') {
                        while (*p1 && *p1 != ' ') utf8_next(&p1);
                    }
                    if (p1 < p0) p1 = p0;
                    size_t copy = (size_t)(p1 - p0);
                    if (copy >= out_cap) copy = out_cap - 1;
                    memcpy(out_buf, p0, copy);
                    out_buf[copy] = '\0';
                    return out_buf;
                }
            }
        }
    }
    return NULL;
}

const char *hd_text_resolve_guest(uint32_t guest_ptr, char *fallback_buf, size_t fallback_cap) {
    if (T.loc_ready && T.loc) {
        const char *hit = loc_resolve_guest_ptr(T.loc, guest_ptr);
        if (hit) return hit;

        /* Live character-by-character typewriter buffer at 0x800BDA2C (4 lines x 33 bytes) */
        uint32_t off = guest_ptr & 0x1FFFFFFFu;
        uint32_t tw_base = rg(0x800BDA2Cu) & 0x1FFFFFFFu;
        if (off >= tw_base && off < tw_base + 4u * 33u && ((off - tw_base) % 33u) == 0u) {
            int slot = (int)((off - tw_base) / 33u);
            const char *tw_hit = tw_resolve_slot(slot);
            if (tw_hit) return tw_hit;
        }
    }
    /* Read guest ASCII string directly from PS1 RAM */
    if (!fallback_buf || fallback_cap == 0) return "";
    size_t n = 0;
    while (n + 1 < fallback_cap) {
        uint8_t ch = mem_r8(guest_ptr + (uint32_t)n);
        if (ch == 0) break;
        fallback_buf[n++] = (char)ch;
    }
    fallback_buf[n] = '\0';
    if (T.loc_ready && T.en_loc) {
        char raw_copy[256];
        snprintf(raw_copy, sizeof raw_copy, "%s", fallback_buf);
        const char *matched = match_english_fallback(raw_copy, fallback_buf, fallback_cap);
        if (matched) return matched;
    }
    return fallback_buf;
}

static float measure_line_virtual(const LocSegment *segs, int start, int end,
                                  int font_idx, float vpx) {
    const BakedFont *bf = &T.fonts[font_idx];
    float scale = (bf->px_height > 0.0f) ? (vpx / bf->px_height) : 1.0f;
    float icon_w = vpx * 1.15f;
    float w = 0.0f;
    for (int i = start; i < end; i++) {
        if (segs[i].kind == LOC_SEG_TEXT && segs[i].text) {
            const char *p = segs[i].text;
            const char *pe = segs[i].text + segs[i].len;
            while (p < pe) {
                uint32_t cp = utf8_next(&p);
                if (cp < 0x20) continue;
                const BakedGlyph *g = find_glyph(bf, cp);
                if (g) w += g->advance * scale;
            }
        } else if (segs[i].kind == LOC_SEG_ICON) {
            if (segs[i].icon_id == -2)      w += vpx * 0.80f; /* slider pip */
            else if (segs[i].icon_id == -3) w += vpx * 2.85f; /* [ENTER] badge */
            else if (segs[i].icon_id == -4) w += vpx * 1.40f; /* [G] badge */
            else                            w += icon_w + vpx * 0.22f;
        }
    }
    return w;
}

int hd_text_measure_virtual(const char *utf8, int font_id) {
    if (!utf8 || !utf8[0] || !T.font_baked || !T.loc) return 0;
    LocSegment segs[64];
    size_t nseg = loc_tokenize(T.loc, utf8, segs, 64);
    int fi = choose_font_index(utf8, font_id);
    float vpx = virtual_font_px(font_id);
    float max_w = 0.0f;
    int line_start = 0;
    for (int i = 0; i <= (int)nseg; i++) {
        if (i == (int)nseg || segs[i].kind == LOC_SEG_NEWLINE) {
            float lw = measure_line_virtual(segs, line_start, i, fi, vpx);
            if (lw > max_w) max_w = lw;
            line_start = i + 1;
        }
    }
    return (int)(max_w + 0.5f);
}

void hd_text_queue(const char *utf8, int align, int x, int y,
                   int font_id, int blend_mode, uint32_t psx_rgb,
                   int *out_final_x, int *out_final_y) {
    if (!utf8) utf8 = "";
    int lines = 1;
    int last_w = 0;
    if (T.font_baked && T.loc) {
        LocSegment segs[64];
        size_t nseg = loc_tokenize(T.loc, utf8, segs, 64);
        int fi = choose_font_index(utf8, font_id);
        float vpx = virtual_font_px(font_id);
        int line_start = 0;
        lines = 0;
        for (int i = 0; i <= (int)nseg; i++) {
            if (i == (int)nseg || segs[i].kind == LOC_SEG_NEWLINE) {
                last_w = (int)(measure_line_virtual(segs, line_start, i, fi, vpx) + 0.5f);
                lines++;
                line_start = i + 1;
            }
        }
        if (lines == 0) lines = 1;
    }
    if (out_final_x) {
        if (align == 1) *out_final_x = x;
        else if (align == 2) *out_final_x = x + last_w / 2;
        else *out_final_x = x + last_w;
    }
    if (out_final_y)
        *out_final_y = y + (lines - 1) * (int)virtual_line_height(font_id);

    if (T.back.count < HD_MAX_CMDS && utf8[0] != '\0') {
        HdTextCmd *c = &T.back.cmds[T.back.count++];
        snprintf(c->utf8, sizeof c->utf8, "%s", utf8);
        c->align = align;
        c->x = x;
        c->y = y;
        c->font_id = font_id;
        c->blend_mode = blend_mode;
        c->psx_rgb = psx_rgb;
    }
}

static TextAnimSlot *text_anim_find(int x, int y, int font_id) {
    for (int ai = 0; ai < HD_ANIM_SLOTS; ai++) {
        if (T.text_anim[ai].used &&
            T.text_anim[ai].x == x && T.text_anim[ai].y == y &&
            T.text_anim[ai].font_id == font_id)
            return &T.text_anim[ai];
    }
    return NULL;
}

static void text_anim_track_cmd(const HdTextCmd *c, uint32_t now_f) {
    uint32_t cur_cps[HD_ANIM_CHARS];
    int cur_cp_n = 0;
    const char *tp = c->utf8;
    while (*tp && cur_cp_n < HD_ANIM_CHARS) {
        uint32_t cp = utf8_next(&tp);
        if (cp >= 0x20u) cur_cps[cur_cp_n++] = cp;
    }
    TextAnimSlot *aslot = text_anim_find(c->x, c->y, c->font_id);
    if (!aslot) {
        int oldest_idx = 0;
        uint32_t oldest_t = 0xFFFFFFFFu;
        for (int ai = 0; ai < HD_ANIM_SLOTS; ai++) {
            if (!T.text_anim[ai].used) { oldest_idx = ai; break; }
            if (T.text_anim[ai].last_seen_vb < oldest_t) {
                oldest_t = T.text_anim[ai].last_seen_vb;
                oldest_idx = ai;
            }
        }
        aslot = &T.text_anim[oldest_idx];
        memset(aslot, 0, sizeof *aslot);
        aslot->used = true;
        aslot->x = c->x;
        aslot->y = c->y;
        aslot->font_id = c->font_id;
    }
    bool stale = (aslot->cp_count == 0) || ((uint32_t)(now_f - aslot->last_seen_vb) > 10u);
    int common = 0;
    if (!stale) {
        int lim = cur_cp_n < aslot->cp_count ? cur_cp_n : aslot->cp_count;
        while (common < lim && cur_cps[common] == aslot->cps[common]) common++;
    }
    for (int k = common; k < cur_cp_n; k++) {
        aslot->cps[k] = cur_cps[k];
        /* Never delay/hide characters (prevents scrolled/menu lines from jumping or blinking);
         * live typed chars bloom softly from phosphor emerald-white into target color! */
        aslot->born_vb[k] = now_f;
    }
    aslot->cp_count = cur_cp_n;
    aslot->last_seen_vb = now_f;
}

void hd_text_on_flip(void) {
    T.anim_frame++;
    T.front = T.back;
    T.have_front = (T.front.count > 0);
    T.back.count = T.back.cursor_y = 0;
    if (g_hd_text_enabled && T.have_front) {
        for (int i = 0; i < T.front.count; i++)
            text_anim_track_cmd(&T.front.cmds[i], T.anim_frame);
    }
}

void hd_text_clear_all(void) {
    T.back.count = T.back.cursor_y = 0;
    T.front.count = 0;
    T.have_front = false;
    memset(T.text_anim, 0, sizeof T.text_anim);
}

/* ------------------------------------------------------------------ */
/* GPU pipeline & texture upload                                       */

static SDL_GPUGraphicsPipeline *make_text_pipeline(SDL_GPUDevice *dev,
                                                   SDL_GPUShader *vs, SDL_GPUShader *fs,
                                                   SDL_GPUTextureFormat fmt) {
    SDL_GPUVertexBufferDescription vbd = {
        .slot = 0, .pitch = sizeof(HdQuadVert),
        .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX
    };
    SDL_GPUVertexAttribute attrs[5] = {
        {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(HdQuadVert, x)},
        {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, offsetof(HdQuadVert, r)},
        {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(HdQuadVert, u)},
        {3, 0, SDL_GPU_VERTEXELEMENTFORMAT_UINT4, offsetof(HdQuadVert, info)},
        {4, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT, offsetof(HdQuadVert, w)},
    };
    SDL_GPUColorTargetBlendState blend = {0};
    blend.enable_blend = true;
    blend.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    blend.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    blend.color_blend_op = SDL_GPU_BLENDOP_ADD;
    blend.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    blend.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    blend.alpha_blend_op = SDL_GPU_BLENDOP_ADD;

    SDL_GPUColorTargetDescription ctd = { .format = fmt, .blend_state = blend };
    SDL_GPUGraphicsPipelineCreateInfo ci = {
        .vertex_shader = vs,
        .fragment_shader = fs,
        .vertex_input_state = {&vbd, 1, attrs, 5},
        .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .rasterizer_state = {.fill_mode = SDL_GPU_FILLMODE_FILL, .cull_mode = SDL_GPU_CULLMODE_NONE},
        .target_info = {.color_target_descriptions = &ctd, .num_color_targets = 1},
    };
    return SDL_CreateGPUGraphicsPipeline(dev, &ci);
}

static SDL_GPUTexture *upload_rgba_texture(SDL_GPUDevice *dev, const void *rgba,
                                           int w, int h, int pitch, bool mipmaps) {
    Uint32 levels = 1;
    if (mipmaps)
        for (int m = w > h ? w : h; m > 1; m /= 2) levels++;
    SDL_GPUTextureCreateInfo ti = {
        .type = SDL_GPU_TEXTURETYPE_2D,
        .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | (mipmaps ? SDL_GPU_TEXTUREUSAGE_COLOR_TARGET : 0),
        .width = (Uint32)w, .height = (Uint32)h,
        .layer_count_or_depth = 1, .num_levels = levels
    };
    SDL_GPUTexture *tex = SDL_CreateGPUTexture(dev, &ti);
    SDL_GPUTransferBufferCreateInfo bi = {
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
        .size = (Uint32)(w * h * 4)
    };
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(dev, &bi);
    if (!tex || !tb) {
        if (tex) SDL_ReleaseGPUTexture(dev, tex);
        if (tb) SDL_ReleaseGPUTransferBuffer(dev, tb);
        return NULL;
    }
    uint8_t *dst = (uint8_t *)SDL_MapGPUTransferBuffer(dev, tb, false);
    for (int y = 0; y < h; y++)
        memcpy(dst + (size_t)y * (size_t)w * 4, (const uint8_t *)rgba + (size_t)y * (size_t)pitch,
               (size_t)w * 4);
    SDL_UnmapGPUTransferBuffer(dev, tb);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(dev);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureTransferInfo src = {tb, 0, (Uint32)w, (Uint32)h};
    SDL_GPUTextureRegion r = {.texture = tex, .w = (Uint32)w, .h = (Uint32)h, .d = 1};
    SDL_UploadToGPUTexture(cp, &src, &r, false);
    SDL_EndGPUCopyPass(cp);
    if (mipmaps && levels > 1)
        SDL_GenerateMipmapsForGPUTexture(cmd, tex);
    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(dev, tb);
    return tex;
}

/* The HUD glyphs share the same texture as full-colour pad buttons.
 * Remove the baked green only from equipment and vital signs, before
 * premultiplication. Preserve warm details such as the flashlight rays. */
static void neutralize_hud_icons(SDL_Surface *rgba) {
    for (int id = UI_ICON_WPN_PISTOL; id <= UI_ICON_ITEM_HUD_STAMINA; ++id) {
        const UiIconRect *rect = &g_ui_icon_rects[id];
        if (rect->x + rect->w > rgba->w || rect->y + rect->h > rgba->h) continue;
        for (int y = rect->y; y < rect->y + rect->h; ++y) {
            uint8_t *p = (uint8_t *)rgba->pixels + y * rgba->pitch + 4 * rect->x;
            for (int x = 0; x < rect->w; ++x, p += 4)
                if (p[1] >= p[0] && p[1] >= p[2]) p[0] = p[2] = p[1];
        }
    }
}

typedef enum { KEEP_COLOR, CHROME_MASK, ICON_ATLAS } HdTintMode;

static SDL_GPUTexture *load_premult_png_tex(SDL_GPUDevice *dev, const char *path, const char *label,
                                           HdTintMode tint) {
    SDL_Surface *png = SDL_LoadPNG(path);
    if (!png) {
        LOGW("hd_text", "%s not loaded (%s): %s", label, path, SDL_GetError());
        return NULL;
    }
    SDL_Surface *rgba = SDL_ConvertSurface(png, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(png);
    if (!rgba) return NULL;
    if (tint == ICON_ATLAS) neutralize_hud_icons(rgba);
    for (int y = 0; y < rgba->h; y++) {
        uint8_t *p = (uint8_t *)rgba->pixels + y * rgba->pitch;
        for (int x = 0; x < rgba->w; x++, p += 4) {
            /* The dedicated chrome atlases have a baked green cast. Use
             * their brightness as a mask for the live player tint. */
            if (tint == CHROME_MASK) p[0] = p[2] = p[1];
            for (int c = 0; c < 3; c++)
                p[c] = (uint8_t)((p[c] * p[3] + 127) / 255);
        }
    }
    SDL_GPUTexture *tex = upload_rgba_texture(dev, rgba->pixels, rgba->w, rgba->h, rgba->pitch, true);
    SDL_DestroySurface(rgba);
    if (tex) LOGI("hd_text", "loaded %s: %s", label, path);
    return tex;
}

// Profiles, localization and game textures may live under different
// roots after an in-place upgrade. Prefer the running build's artwork.
static void load_title(SDL_GPUDevice *dev) {
    const char *roots[] = { SDL_GetBasePath(), T.root_dir };
    const char *files[] = { "textures/main_menu_logo.png", "assets/textures/main_menu_logo.png" };
    for (unsigned i=0;i<2;i++) {
        if (!roots[i] || !roots[i][0] || (i && roots[0] && !strcmp(roots[0],roots[i]))) continue;
        for (unsigned j=0;j<2;j++) {
            char path[640];
            snprintf(path,sizeof path,"%s/%s",roots[i],files[j]);
            if (!SDL_GetPathInfo(path,NULL)) continue;
            T.logo_tex=load_premult_png_tex(dev,path,"HD Alien Resurrection logo",KEEP_COLOR);
            if (T.logo_tex) return;
        }
    }
    LOGW("hd_text","Loading title unavailable, using font fallback");
}

bool hd_text_needs_gpu(void) {
    return !T.dev && T.loc_ready && T.font_baked &&
           (g_hd_text_enabled || g_modern_controls || g_modern_hud);
}

bool hd_text_gpu_init(SDL_GPUDevice *dev, SDL_GPUTextureFormat off_fmt,
                      SDL_GPUTextureFormat win_fmt, SDL_GPUSampler *linear_sampler) {
    if (!dev) return false;
    if (!T.root_dir[0]) find_asset_root(T.root_dir, sizeof T.root_dir);
    if (!T.font_baked && T.root_dir[0]) bake_fonts();
    if (!T.font_baked) return false;
    T.dev = dev;
    T.sampler = linear_sampler;

    SDL_GPUShader *vs = render_create_shader(dev, &k_draw_vert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
    SDL_GPUShader *fs = render_create_shader(dev, &k_hd_frag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0);
    if (!vs || !fs) {
        if (vs) SDL_ReleaseGPUShader(dev, vs);
        if (fs) SDL_ReleaseGPUShader(dev, fs);
        return false;
    }
    T.pipe_off = make_text_pipeline(dev, vs, fs, off_fmt);
    if (win_fmt != SDL_GPU_TEXTUREFORMAT_INVALID)
        T.pipe_win = make_text_pipeline(dev, vs, fs, win_fmt);
    SDL_ReleaseGPUShader(dev, vs);
    SDL_ReleaseGPUShader(dev, fs);

    SDL_GPUBufferCreateInfo bci = {
        .usage = SDL_GPU_BUFFERUSAGE_VERTEX,
        .size = (Uint32)(HD_MAX_VERTS * sizeof(HdQuadVert))
    };
    T.vbuf = SDL_CreateGPUBuffer(dev, &bci);
    SDL_GPUTransferBufferCreateInfo tci = {
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
        .size = (Uint32)(HD_MAX_VERTS * sizeof(HdQuadVert))
    };
    T.vtb = SDL_CreateGPUTransferBuffer(dev, &tci);

    T.font_tex = upload_rgba_texture(dev, T.font_atlas_rgba, HD_ATLAS_W, HD_ATLAS_H,
                                     HD_ATLAS_W * 4, true);

    char path[640];
    snprintf(path, sizeof path, "%s/ui_design/atlas/ui_icons_atlas.png", T.root_dir);
    T.icon_tex = load_premult_png_tex(dev, path, "HiDPI icon atlas", ICON_ATLAS);

    snprintf(path, sizeof path, "%s/ui_design/chrome/hud_panel_9slice.png", T.root_dir);
    T.panel_tex = load_premult_png_tex(dev, path, "industrial HUD 9-slice panel", CHROME_MASK);

    snprintf(path, sizeof path, "%s/ui_design/chrome/wheel_backdrop.png", T.root_dir);
    T.wheel_tex = load_premult_png_tex(dev, path, "industrial radial wheel ring", CHROME_MASK);

    snprintf(path, sizeof path, "%s/ui_design/chrome/weapons_2k_atlas.png", T.root_dir);
    T.weapons_tex = load_premult_png_tex(dev, path, "2K weapon blueprint atlas", CHROME_MASK);

    snprintf(path, sizeof path, "%s/ui_design/chrome/tracker_slim.png", T.root_dir);
    if (file_exists(path))
        T.tracker_tex = load_premult_png_tex(dev, path, "slim tracker", CHROME_MASK);
    T.slim_tracker = T.tracker_tex != NULL;
    if (!T.slim_tracker) {
        snprintf(path, sizeof path, "%s/ui_design/chrome/motion_tracker_bezel.png", T.root_dir);
        T.tracker_tex = load_premult_png_tex(dev, path, "2K motion tracker bezel", CHROME_MASK);
    }

    load_title(dev);
    return T.pipe_off && T.font_tex && T.vbuf && T.vtb;
}

void hd_text_gpu_shutdown(SDL_GPUDevice *dev) {
    if (!dev) return;
    if (T.font_tex) { SDL_ReleaseGPUTexture(dev, T.font_tex); T.font_tex = NULL; }
    if (T.icon_tex) { SDL_ReleaseGPUTexture(dev, T.icon_tex); T.icon_tex = NULL; }
    if (T.panel_tex) { SDL_ReleaseGPUTexture(dev, T.panel_tex); T.panel_tex = NULL; }
    if (T.wheel_tex) { SDL_ReleaseGPUTexture(dev, T.wheel_tex); T.wheel_tex = NULL; }
    if (T.weapons_tex) { SDL_ReleaseGPUTexture(dev, T.weapons_tex); T.weapons_tex = NULL; }
    if (T.logo_tex) { SDL_ReleaseGPUTexture(dev, T.logo_tex); T.logo_tex = NULL; }
    T.slim_tracker = false;
    if (T.tracker_tex) { SDL_ReleaseGPUTexture(dev, T.tracker_tex); T.tracker_tex = NULL; }
    for (int i = 0; i < HD_SCR_COUNT; i++) {
        if (T.screen_tex[i]) { SDL_ReleaseGPUTexture(dev, T.screen_tex[i]); T.screen_tex[i] = NULL; }
        T.screen_tried[i] = false;
    }
    T.active_screen = HD_SCR_NONE;
    if (T.vbuf) { SDL_ReleaseGPUBuffer(dev, T.vbuf); T.vbuf = NULL; }
    if (T.vtb) { SDL_ReleaseGPUTransferBuffer(dev, T.vtb); T.vtb = NULL; }
    if (T.pipe_off) { SDL_ReleaseGPUGraphicsPipeline(dev, T.pipe_off); T.pipe_off = NULL; }
    if (T.pipe_win) { SDL_ReleaseGPUGraphicsPipeline(dev, T.pipe_win); T.pipe_win = NULL; }
    T.dev = NULL;
}

/* ------------------------------------------------------------------ */
/* Quad emission & per-frame upload                                    */

static void push_quad_grad_v(uint8_t tex_id, float x0, float y0, float x1, float y1,
                             float u0, float v0, float u1, float v1,
                             uint8_t r0, uint8_t g0, uint8_t b0, uint8_t a0,
                             uint8_t r1, uint8_t g1, uint8_t b1, uint8_t a1) {
    if (T.nverts + 6 > HD_MAX_VERTS) return;
    if (T.nbatches == 0 || T.batches[T.nbatches - 1].tex_id != tex_id) {
        if (T.nbatches >= 256) return;
        T.batches[T.nbatches++] = (HdBatch){T.nverts, 0, tex_id};
    }
    uint32_t first = T.nverts;
    const float px[6] = {x0, x1, x0, x1, x1, x0};
    const float py[6] = {y0, y0, y1, y0, y1, y1};
    const float pu[6] = {u0, u1, u0, u1, u1, u0};
    const float pv[6] = {v0, v0, v1, v0, v1, v1};
    const bool bot[6] = {false, false, true, false, true, true};
    for (int i = 0; i < 6; i++) {
        T.verts[first + (uint32_t)i] = (HdQuadVert){
            .x = px[i], .y = py[i],
            .r = bot[i] ? r1 : r0, .g = bot[i] ? g1 : g0,
            .b = bot[i] ? b1 : b0, .a = bot[i] ? a1 : a0,
            .u = pu[i], .v = pv[i],
            .info = {0, 0, 0, 0},
            .w = 1.0f
        };
    }
    T.nverts += 6;
    T.batches[T.nbatches - 1].count += 6;
}

static void push_quad_grad_h(uint8_t tex_id, float x0, float y0, float x1, float y1,
                             float u0, float v0, float u1, float v1,
                             uint8_t r0, uint8_t g0, uint8_t b0, uint8_t a0,
                             uint8_t r1, uint8_t g1, uint8_t b1, uint8_t a1) {
    if (T.nverts + 6 > HD_MAX_VERTS) return;
    if (T.nbatches == 0 || T.batches[T.nbatches - 1].tex_id != tex_id) {
        if (T.nbatches >= 256) return;
        T.batches[T.nbatches++] = (HdBatch){T.nverts, 0, tex_id};
    }
    uint32_t first = T.nverts;
    const float px[6] = {x0, x1, x0, x1, x1, x0};
    const float py[6] = {y0, y0, y1, y0, y1, y1};
    const float pu[6] = {u0, u1, u0, u1, u1, u0};
    const float pv[6] = {v0, v0, v1, v0, v1, v1};
    const bool rgt[6] = {false, true, false, true, true, false};
    for (int i = 0; i < 6; i++) {
        T.verts[first + (uint32_t)i] = (HdQuadVert){
            .x = px[i], .y = py[i],
            .r = rgt[i] ? r1 : r0, .g = rgt[i] ? g1 : g0,
            .b = rgt[i] ? b1 : b0, .a = rgt[i] ? a1 : a0,
            .u = pu[i], .v = pv[i],
            .info = {0, 0, 0, 0},
            .w = 1.0f
        };
    }
    T.nverts += 6;
    T.batches[T.nbatches - 1].count += 6;
}

static void push_quad(uint8_t tex_id, float x0, float y0, float x1, float y1,
                      float u0, float v0, float u1, float v1,
                      uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    push_quad_grad_v(tex_id, x0, y0, x1, y1, u0, v0, u1, v1, r, g, b, a, r, g, b, a);
}

/* ------------------------------------------------------------------ */
/* 2K 16:9 Static 2D Screen Replacement (SPLASH.BIN, ELOAD*, ECALIB)   */

static const char *k_screen_files[HD_SCR_COUNT] = {
    NULL,
    "ui_design/screens_16x9/ready/splash_dark.png",
    "ui_design/screens_16x9/ready/load_generic.png",
    "ui_design/screens_16x9/ready/load_ripley.png",
    "ui_design/screens_16x9/ready/load_call.png",
    "ui_design/screens_16x9/ready/load_distephano.png",
    "ui_design/screens_16x9/ready/load_christie.png",
    "ui_design/screens_16x9/ready/calib_facehugger.png",
};

static uint64_t hash_vram_bands(const uint16_t *vram, int dx, int dy, int w_words) {
    uint64_t h = 0xcbf29ce484222325ULL;
    for (int band = 0; band < 2; band++) {
        int y0 = (band == 0) ? 20 : 195;
        int y1 = (band == 0) ? 90 : 230;
        for (int y = y0; y < y1; y += 2) {
            int vy = (dy + y) & 511;
            const uint16_t *row = vram + vy * 1024;
            for (int x = 0; x < w_words; x += 7) {
                uint16_t w = row[(dx + x) & 1023];
                h ^= (uint64_t)w;
                h *= 0x100000001b3ULL;
            }
        }
    }
    return h;
}

static HdScreenId match_vram_screen(const uint16_t *vram, int dx, int dy, int dw, int dh, bool rgb24) {
    if (!vram || dh < 200) return HD_SCR_NONE;
    if (rgb24 && dw == 320) {
        uint64_t h = hash_vram_bands(vram, dx, dy, 480);
        if (h == 0x780447C8F69AB913ULL || h == 0xEB13304AC64B6442ULL || h == 0xACC55161799115CAULL)
            return HD_SCR_SPLASH_DARK;
        return HD_SCR_NONE;
    }
    if (!rgb24) {
        /* Try both displayed width and native 512 / 384 widths (for ELOAD / ECALIB) */
        int widths[3] = {dw, 512, 384};
        for (int wi = 0; wi < 3; wi++) {
            int w = widths[wi];
            if (w != 512 && w != 384) continue;
            if (wi > 0 && w == dw) continue;
            uint64_t h = hash_vram_bands(vram, dx, dy, w);
            if (w == 384 && (h == 0x4F2180AA4EA78C7AULL || h == 0x13CF091DC80453B4ULL))
                return HD_SCR_CALIB;
            if (w == 512) {
                if (h == 0x3748D02B5B44FB54ULL) return HD_SCR_LOAD_RIPLEY;
                if (h == 0x75228375192D6A69ULL) return HD_SCR_LOAD_CALL;
                if (h == 0x2C27C19F384B2849ULL) return HD_SCR_LOAD_GENERIC;
                if (h == 0xC73D7C671AFC8B8EULL) return HD_SCR_LOAD_DISTEPHANO;
                if (h == 0x0F92A56BFF37C161ULL) return HD_SCR_LOAD_CHRISTIE;
            }
        }
    }
    return HD_SCR_NONE;
}

void hd_screen_note_vram_write(int x, int y, int w, int h) {
    if (w >= 128 && h >= 16) {
        T.screen_vram_dirty = true;
        if (g_hd_text_trace)
            LOGI("hd_text", "vram_write rect=(%d,%d %dx%d)", x, y, w, h);
    }
}

void hd_screen_note_bar_rect(int x, int y, int w, int h) {
    if (T.active_screen < HD_SCR_LOAD_GENERIC || T.active_screen > HD_SCR_LOAD_CHRISTIE)
        return;
    /* ELOAD green progress bar lives around y=160..176, x=165..345 (max width ~178px) */
    int y_rel = y % 240;
    if (y_rel >= 145 && y_rel <= 190 && h >= 2 && h <= 16 && w >= 2 && w <= 260 && x >= 110 && x <= 400) {
        float pct = (float)w / 178.0f;
        if (pct > 1.0f) pct = 1.0f;
        if (pct > T.load_bar_pct) T.load_bar_pct = pct;
    }
}

void hd_screen_update(const uint16_t *vram, int dx, int dy, int dw, int dh,
                      bool rgb24, bool widescreen_active) {
    static int last_dx = -1, last_dy = -1, last_dw = -1, last_rgb24 = -1;
    if (!g_hd_text_enabled || !widescreen_active || !T.dev || !T.root_dir[0]) {
        T.active_screen = HD_SCR_NONE;
        return;
    }
    bool disp_changed = (dx != last_dx || dy != last_dy || dw != last_dw || (int)rgb24 != last_rgb24);
    if (!T.screen_vram_dirty && !disp_changed && T.active_screen == HD_SCR_NONE)
        return;
    T.screen_vram_dirty = false;
    last_dx = dx; last_dy = dy; last_dw = dw; last_rgb24 = (int)rgb24;
    HdScreenId id = match_vram_screen(vram, dx, dy, dw, dh, rgb24);
    if (g_hd_text_trace) {
        int ww = rgb24 ? (dw * 3 / 2) : dw;
        LOGI("hd_text", "screen_check disp=(%d,%d %dx%d rgb24=%d) hash(w=%d)=0x%016llX -> id=%d",
             dx, dy, dw, dh, (int)rgb24, ww,
             (unsigned long long)(ww > 0 ? hash_vram_bands(vram, dx, dy, ww) : 0ULL), (int)id);
    }
    if (id != HD_SCR_NONE) {
        if (!T.screen_tex[id] && !T.screen_tried[id]) {
            T.screen_tried[id] = true;
            char path[640];
            snprintf(path, sizeof path, "%s/%s", T.root_dir, k_screen_files[id]);
            T.screen_tex[id] = load_premult_png_tex(T.dev, path, k_screen_files[id], KEEP_COLOR);
        }
        if (!T.screen_tex[id]) {
            T.active_screen = HD_SCR_NONE;
            return;
        }
        if (id != T.active_screen) {
            if (!T.logo_tex && id >= HD_SCR_LOAD_GENERIC && id <= HD_SCR_LOAD_CHRISTIE)
                load_title(T.dev);
            T.active_screen = id;
            T.load_bar_pct = 0.0f;
            T.screen_enter_tick = (uint32_t)SDL_GetTicks();
            LOGI("hd_text", "2K 16:9 screen active: %s", k_screen_files[id]);
        }
        /* Sample real green loading bar pixels directly from the ELOAD VRAM framebuffer */
        if (id >= HD_SCR_LOAD_GENERIC && id <= HD_SCR_LOAD_CHRISTIE && vram && !rgb24) {
            int max_lit = 0;
            for (int ry = 152; ry <= 184; ry++) {
                int vy = (dy + ry) & 511;
                const uint16_t *row = vram + vy * 1024;
                int lit = 0;
                for (int rx = 120; rx <= 392; rx++) {
                    uint16_t px = row[(dx + rx) & 1023];
                    int r5 = px & 31, g5 = (px >> 5) & 31, b5 = (px >> 10) & 31;
                    if (g5 >= 10 && g5 > r5 + 3 && g5 > b5 + 3) lit++;
                }
                if (lit > max_lit) max_lit = lit;
            }
            if (max_lit > 2) {
                float pct = (float)max_lit / 176.0f;
                if (pct > 1.0f) pct = 1.0f;
                if (pct > T.load_bar_pct) T.load_bar_pct = pct;
            }
        }
    } else {
        T.active_screen = HD_SCR_NONE;
    }
}

bool hd_screen_is_active(void) {
    return T.active_screen != HD_SCR_NONE && T.screen_tex[T.active_screen] != NULL;
}

bool hd_text_calibration(void) {
    return T.active_screen == HD_SCR_CALIB && hd_screen_is_active();
}

static bool menu_label(const HdTextCmd *c, uint16_t index) {
    const char *label = T.loc ? loc_get_bank_string(T.loc, "TEXTUK.TUK", index) : NULL;
    return label && *label && !strcmp(label, c->utf8);
}

// The GPU encounters the stripe after the text queue has flipped.
// Suppress it only when this queue has both a replacement panel and
// an actual focus row. Title, save and original-font screens keep it.
static bool menu_settings_title(const HdTextCmd *c) {
    return menu_label(c,113) || menu_label(c,114) || menu_label(c,115) ||
           menu_label(c,116) || menu_label(c,146);
}

bool hd_text_menu_cursor(int y) {
    T.back.cursor_y = y;
    bool panel = false, row = false;
    for (int i=0; i<T.front.count; ++i) {
        const HdTextCmd *c = &T.front.cmds[i];
        if (c->align == 2 && c->y <= 56)
            panel |= menu_settings_title(c) || menu_label(c,145) || menu_label(c,18);
        row |= c->y == y && c->align != 0;
    }
    return T.dev && T.font_tex && panel && row;
}

bool hd_text_menu_has_back(void) {
    if (!g_hd_text_enabled || !T.have_front) return false;
    for (int i = 0; i < T.front.count; i++) {
        const char *s = T.front.cmds[i].utf8;
        if (strstr(s, "{BTN_CANCEL}") || strstr(s, "{BTN_BACK}")) return true;
    }
    return false;
}

bool hd_text_is_skip_screen(void) {
    if (!T.have_front || T.front.count == 0) return true;
    if (T.front.count <= 2)
        for (int i = 0; i < T.front.count; i++)
            if (menu_label(&T.front.cmds[i], 110)) return true;
    return false;
}

bool hd_text_has_frame_draws(void) {
    if (!T.dev || !T.font_tex) return false;
    if (hd_screen_is_active()) return true;
    if (g_hd_text_enabled && T.have_front && T.front.count > 0) return true;
    if (g_modern_controls || g_modern_hud) {
        Stage4HudState hud;
        stage4_snapshot_hud(&hud);
        if (!hud.in_gameplay && hud.sight >= 1 && hud.sight <= 4) return true;
        if (hud.in_gameplay &&
            (hud.wheel_mode != S4_WHEEL_NONE ||
             (hud.hud_visible && (g_modern_hud || hud.stamina < 0.995f || hud.sprint_active ||
                                  hud.interact_available))))
            return true;
    }
    return false;
}

/* ------------------------------------------------------------------ */
/* Stage 4 FATHER HUD & Radial Weapon/Item Wheel primitives            */

static void draw_solid_rect(float x0, float y0, float x1, float y1,
                            uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    const float wu = (float)(HD_ATLAS_W - 4) / (float)HD_ATLAS_W;
    const float wv = (float)(HD_ATLAS_H - 4) / (float)HD_ATLAS_H;
    push_quad(HD_TEX_FONT, x0, y0, x1, y1, wu, wv, wu, wv, r, g, b, a);
}

static void draw_grad_rect_v(float x0, float y0, float x1, float y1,
                             uint8_t r0, uint8_t g0, uint8_t b0, uint8_t a0,
                             uint8_t r1, uint8_t g1, uint8_t b1, uint8_t a1) {
    const float wu = (float)(HD_ATLAS_W - 4) / (float)HD_ATLAS_W;
    const float wv = (float)(HD_ATLAS_H - 4) / (float)HD_ATLAS_H;
    push_quad_grad_v(HD_TEX_FONT, x0, y0, x1, y1, wu, wv, wu, wv,
                     r0, g0, b0, a0, r1, g1, b1, a1);
}

static void draw_grad_rect_h(float x0, float y0, float x1, float y1,
                             uint8_t r0, uint8_t g0, uint8_t b0, uint8_t a0,
                             uint8_t r1, uint8_t g1, uint8_t b1, uint8_t a1) {
    const float wu = (float)(HD_ATLAS_W - 4) / (float)HD_ATLAS_W;
    const float wv = (float)(HD_ATLAS_H - 4) / (float)HD_ATLAS_H;
    push_quad_grad_h(HD_TEX_FONT, x0, y0, x1, y1, wu, wv, wu, wv,
                     r0, g0, b0, a0, r1, g1, b1, a1);
}

static void draw_rect_border(float x0, float y0, float x1, float y1, float t,
                             uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    draw_solid_rect(x0, y0, x1, y0 + t, r, g, b, a);
    draw_solid_rect(x0, y1 - t, x1, y1, r, g, b, a);
    draw_solid_rect(x0, y0 + t, x0 + t, y1 - t, r, g, b, a);
    draw_solid_rect(x1 - t, y0 + t, x1, y1 - t, r, g, b, a);
}

/* 9-slice heavy riveted USM Auriga titanium/CRT frame (falls back gracefully if texture missing) */
static void draw_panel_9slice(float x0, float y0, float x1, float y1, float border_px,
                              uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (!T.panel_tex) {
        draw_solid_rect(x0, y0, x1, y1, 8, 13, 10, a);
        draw_rect_border(x0, y0, x1, y1, 1.5f, r / 3, g / 2, b / 3, a);
        return;
    }
    float w = x1 - x0, h = y1 - y0;
    float bx = fminf(border_px, w * 0.42f);
    float by = fminf(border_px, h * 0.42f);
    const float uL = 100.0f / 1024.0f, uR = 924.0f / 1024.0f;
    const float vT = 68.0f / 512.0f,   vB = 444.0f / 512.0f;
    const float xs[4] = {x0, x0 + bx, x1 - bx, x1};
    const float ys[4] = {y0, y0 + by, y1 - by, y1};
    const float us[4] = {0.0f, uL, uR, 1.0f};
    const float vs[4] = {0.0f, vT, vB, 1.0f};
    for (int gy = 0; gy < 3; gy++) {
        for (int gx = 0; gx < 3; gx++) {
            if (xs[gx + 1] <= xs[gx] + 0.1f || ys[gy + 1] <= ys[gy] + 0.1f) continue;
            push_quad(HD_TEX_PANEL, xs[gx], ys[gy], xs[gx + 1], ys[gy + 1],
                      us[gx], vs[gy], us[gx + 1], vs[gy + 1], r, g, b, a);
        }
    }
}

static void draw_icon_fit(int icon_id, float cx, float cy, float max_w, float max_h,
                          uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (!T.icon_tex || icon_id < 0 || icon_id >= UI_ICON_COUNT) return;
    const UiIconRect *ir = &g_ui_icon_rects[icon_id];
    float aspect = (float)ir->w / (float)(ir->h > 0 ? ir->h : 1);
    float w = max_w, h = w / aspect;
    if (h > max_h) { h = max_h; w = h * aspect; }
    push_quad(HD_TEX_ICON, cx - w * 0.5f, cy - h * 0.5f, cx + w * 0.5f, cy + h * 0.5f,
              ir->u0, ir->v0, ir->u1, ir->v1, r, g, b, a);
}

static void draw_glow_icon(int icon_id, float cx, float cy, float max_w, float max_h,
                           uint8_t r, uint8_t g, uint8_t b, uint8_t a,
                           uint8_t gr, uint8_t gg, uint8_t gb, uint8_t ga) {
    if (ga > 4) {
        draw_icon_fit(icon_id, cx, cy, max_w * 1.07f, max_h * 1.07f, gr, gg, gb, ga);
    }
    draw_icon_fit(icon_id, cx, cy, max_w, max_h, r, g, b, a);
}

/* Draw high-detail 2K CRT weapon schematic from weapons_2k_atlas.png (4x2 cells of 512x256) */
static void draw_weapon_art(int weapon_code, int fallback_icon_id,
                            float cx, float cy, float max_w, float max_h,
                            uint8_t r, uint8_t g, uint8_t b, uint8_t a, bool highlight) {
    int wi = weapon_code - 48;
    if (T.weapons_tex && wi >= 0 && wi < 8) {
        int col = wi & 3, row = wi >> 2;
        float u0 = (float)col * 0.25f, u1 = u0 + 0.25f;
        float v0 = (float)row * 0.5f,  v1 = v0 + 0.5f;
        /* Cell aspect is 2:1 (512x256) */
        float w = max_w, h = w * 0.5f;
        if (h > max_h) { h = max_h; w = h * 2.0f; }
        if (highlight) {
            push_quad(HD_TEX_WEAPONS,
                      cx - w * 0.52f, cy - h * 0.52f, cx + w * 0.52f, cy + h * 0.52f,
                      u0, v0, u1, v1, 42, 255, 110, (uint8_t)(a / 3));
        }
        push_quad(HD_TEX_WEAPONS,
                  cx - w * 0.5f, cy - h * 0.5f, cx + w * 0.5f, cy + h * 0.5f,
                  u0, v0, u1, v1, r, g, b, a);
        return;
    }
    draw_glow_icon(fallback_icon_id, cx, cy, max_w, max_h, r, g, b, a,
                   75, 245, 122, highlight ? 120 : 50);
}

static void draw_scanlines(float x0, float y0, float x1, float y1, float step_px, uint8_t alpha) {
    if (step_px < 2.0f) step_px = 2.0f;
    for (float y = y0; y < y1 - 1.0f; y += step_px)
        draw_solid_rect(x0, y, x1, y + 1.0f, 0, 0, 0, alpha);
}

/*
 * Authentic USM Auriga pressurized glass bio-tube gauge (inspired by original PS1 HUD):
 * machined gunmetal steel trough + end clamps + concave smoked glass chamber +
 * 5-layer cylindrical volumetric plasma fill + etched millimeter scale + glowing meniscus.
 */
static void draw_auriga_gauge(float x0, float y0, float x1, float y1, float frac,
                              float u, int ticks, float pulse,
                              uint8_t r_dark, uint8_t g_dark, uint8_t b_dark,
                              uint8_t r_mid,  uint8_t g_mid,  uint8_t b_mid,
                              uint8_t r_hi,   uint8_t g_hi,   uint8_t b_hi,
                              uint8_t alpha) {
    if (x1 <= x0 + 8.0f * u || y1 <= y0 + 3.0f * u) return;
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    float a_f = (float)alpha / 255.0f;
    /* Even the slim stamina bar needs a lit interior at 1x. */
    float p1 = fminf(fmaxf(1.0f, u), (y1-y0) * 0.18f);
    float clamp_w = fmaxf(3.0f, 4.0f * u);

    /* 1. Outer recessed gunmetal housing & machined bevel */
    draw_solid_rect(x0 - p1, y0 - p1, x1 + p1, y1 + p1, 4, 7, 5, (uint8_t)(235.0f * a_f));
    draw_solid_rect(x0, y0, x1, y0 + p1, 48, 62, 54, (uint8_t)(150.0f * a_f));
    draw_solid_rect(x0, y1 - p1, x1, y1, 86, 106, 94, (uint8_t)(175.0f * a_f));
    draw_solid_rect(x0, y0, x0 + p1, y1, 36, 48, 42, (uint8_t)(165.0f * a_f));
    draw_solid_rect(x1 - p1, y0, x1, y1, 66, 84, 74, (uint8_t)(165.0f * a_f));

    /* Left & right brushed steel end-cap clamps gripping the glass vial */
    draw_grad_rect_v(x0 + p1, y0 + p1, x0 + clamp_w, y1 - p1,
                     82, 98, 88, (uint8_t)(235.0f * a_f), 32, 42, 36, (uint8_t)(235.0f * a_f));
    draw_grad_rect_v(x1 - clamp_w, y0 + p1, x1 - p1, y1 - p1,
                     82, 98, 88, (uint8_t)(235.0f * a_f), 32, 42, 36, (uint8_t)(235.0f * a_f));
    draw_solid_rect(x0 + clamp_w, y0 + p1, x0 + clamp_w + p1, y1 - p1, 6, 10, 8, (uint8_t)(240.0f * a_f));
    draw_solid_rect(x1 - clamp_w - p1, y0 + p1, x1 - clamp_w, y1 - p1, 6, 10, 8, (uint8_t)(240.0f * a_f));

    /* 2. Inner concave smoked-glass chamber */
    float gx0 = x0 + clamp_w + p1;
    float gx1 = x1 - clamp_w - p1;
    float gy0 = y0 + p1 * 1.6f;
    float gy1 = y1 - p1 * 1.6f;
    float gw = gx1 - gx0;
    float gh = gy1 - gy0;
    if (gw <= 2.0f || gh < 1.0f) return;

    draw_grad_rect_v(gx0, gy0, gx1, gy0 + gh * 0.45f,
                     4, 9, 6, (uint8_t)(245.0f * a_f), 11, 20, 15, (uint8_t)(235.0f * a_f));
    draw_grad_rect_v(gx0, gy0 + gh * 0.45f, gx1, gy1,
                     11, 20, 15, (uint8_t)(235.0f * a_f), 5, 11, 8, (uint8_t)(245.0f * a_f));

    /* Faint etched scale ticks along the empty glass chamber */
    if (ticks > 1) {
        for (int t = 1; t < ticks; t++) {
            float tx = gx0 + gw * ((float)t / (float)ticks);
            bool major = ((ticks >= 8 && (t % (ticks / 4) == 0)) || (ticks == 4 && t == 2));
            float th = major ? (gh * 0.48f) : (gh * 0.28f);
            draw_solid_rect(tx, gy1 - th, tx + p1, gy1, 74, 116, 88, (uint8_t)((major ? 78.0f : 44.0f) * a_f));
        }
    }

    /* 3. Volumetric 3D cylindrical liquid / phosphor plasma fill */
    float fill_w = gw * frac;
    if (fill_w >= 1.5f) {
        float fx1 = gx0 + fill_w;
        float glow_a = (0.78f + 0.22f * pulse) * a_f;

        /* Soft internal phosphor bloom ahead of the fluid tip */
        float spill_x1 = fminf(gx1, fx1 + fminf(18.0f * u, gw * 0.16f));
        if (spill_x1 > fx1 + 0.5f) {
            draw_grad_rect_h(fx1, gy0, spill_x1, gy1,
                             r_mid, g_mid, b_mid, (uint8_t)(95.0f * glow_a),
                             r_mid, g_mid, b_mid, 0);
        }

        /* Vertical cylindrical 5-band glass tube shading */
        float y_a = gy0;
        float y_b = gy0 + gh * 0.18f;
        float y_c = gy0 + gh * 0.38f;
        float y_d = gy0 + gh * 0.72f;
        float y_e = gy1;

        /* Upper meniscus dark -> luminous specular crest */
        draw_grad_rect_v(gx0, y_a, fx1, y_b,
                         r_dark, g_dark, b_dark, (uint8_t)(235.0f * a_f),
                         r_mid,  g_mid,  b_mid,  (uint8_t)(248.0f * a_f));
        /* Bright glossy upper-cylinder reflection band */
        draw_grad_rect_v(gx0, y_b, fx1, y_c,
                         r_mid, g_mid, b_mid, (uint8_t)(250.0f * a_f),
                         r_hi,  g_hi,  b_hi,  (uint8_t)(255.0f * glow_a));
        /* Rich saturated plasma core -> deep underside */
        draw_grad_rect_v(gx0, y_c, fx1, y_d,
                         r_hi,  g_hi,  b_hi,  (uint8_t)(248.0f * a_f),
                         r_mid, g_mid, b_mid, (uint8_t)(245.0f * a_f));
        draw_grad_rect_v(gx0, y_d, fx1, y_e,
                         r_mid,  g_mid,  b_mid,  (uint8_t)(240.0f * a_f),
                         r_dark, g_dark, b_dark, (uint8_t)(248.0f * a_f));

        /* Crisp glass specular tube highlight streak */
        draw_solid_rect(gx0, gy0 + gh * 0.19f, fx1, gy0 + gh * 0.30f,
                        235, 255, 245, (uint8_t)(96.0f * glow_a));
        /* Subtle bounce reflection along lower glass edge */
        draw_solid_rect(gx0, gy1 - fmaxf(1.0f, gh * 0.09f), fx1, gy1,
                        r_hi, g_hi, b_hi, (uint8_t)(62.0f * a_f));

        /* Subtle dark etched calibration grooves OVER the glowing fluid */
        if (ticks > 1) {
            for (int t = 1; t < ticks; t++) {
                float tx = gx0 + gw * ((float)t / (float)ticks);
                if (tx >= fx1 - 1.5f * u) break;
                bool major = ((ticks >= 8 && (t % (ticks / 4) == 0)) || (ticks == 4 && t == 2));
                draw_solid_rect(tx, gy0, tx + p1, gy1,
                                4, 12, 8, (uint8_t)((major ? 105.0f : 56.0f) * a_f));
            }
        }

        /* Hot glowing vertical meniscus frontier at the fluid edge */
        float men_w = fmaxf(1.5f, 2.0f * u);
        float mx0 = fmaxf(gx0, fx1 - men_w);
        draw_solid_rect(mx0, gy0, fx1, gy1,
                        (uint8_t)fminf(255.0f, (float)r_hi + 30.0f),
                        (uint8_t)fminf(255.0f, (float)g_hi + 30.0f),
                        (uint8_t)fminf(255.0f, (float)b_hi + 30.0f),
                        (uint8_t)(235.0f * glow_a));
    }

    /* 4. Continuous physical glass lens sheen + subtle vertical CRT scanline across full vial */
    draw_grad_rect_v(gx0, gy0, gx1, gy0 + gh * 0.24f,
                     205, 240, 222, (uint8_t)(34.0f * a_f), 205, 240, 222, 0);
    if (gh >= 8.0f * u)
        draw_scanlines(gx0, gy0, gx1, gy1, 3.0f * u, (uint8_t)(24.0f * a_f));
}

/* Connect adjacent samples with sloped strips. Overlap the end caps by
 * half a pixel along the trace so the tallest peaks survive downsampling. */
static void draw_ecg_trace(float x0, float y0, float x1, float y1, float u,
                           const Stage4HudState *hud, uint8_t r, uint8_t g, uint8_t b) {
    const float h = y1 - y0, mid = y0 + 0.62f*h;
    const float step = (x1 - x0) / (STAGE4_ECG_SAMPLES - 1);
    const float hair = fmaxf(1.0f, u);
    draw_solid_rect(x0, y0, x1, y1, 4, 9, 6, 188);
    for (int i = 1; i < 10; ++i) {
        float x = x0 + (x1 - x0)*i/10.0f;
        draw_solid_rect(x, y0, x + hair, y1, r, g, b, 23);
    }
    draw_solid_rect(x0, mid, x1, mid + hair, r, g, b, 42);
    if (!hud->ecg_samples) return;
    float last = mid;
    for (unsigned i = 0; i < STAGE4_ECG_SAMPLES; ++i) {
        unsigned idx = (hud->ecg_head + i) % STAGE4_ECG_SAMPLES;
        float y = mid - hud->ecg_samples[idx] * h * 0.54f;
        if (i) {
            float x = x0 + step*(i-1), dy = y - last;
            float radius = fmaxf(0.65f, 0.80f*u) / sqrtf(step*step + dy*dy);
            float nx = -dy*radius, ny = step*radius;
            uint32_t first = T.nverts;
            draw_solid_rect(x, last, x+step, y, r, g, b,
                            (uint8_t)(126 + 128*i/(STAGE4_ECG_SAMPLES-1)));
            /* All vertices sample the same white texel. Keep the existing
             * two-triangle order, including for descending segments. */
            for (uint32_t j = first; j < T.nverts; ++j) {
                HdQuadVert *v = &T.verts[j];
                unsigned k = j - first;
                float side = (k == 2 || k >= 4) ? 1.0f : -1.0f;
                bool right = (k == 1 || k == 3 || k == 4);
                v->x += side*nx + (right ? ny : -ny)*0.45f;
                v->y = (right ? y : last) + side*ny + (right ? -nx : nx)*0.45f;
            }
        }
        last = y;
    }
    float d = 1.55f*hair;
    draw_solid_rect(x1-d, last-d, x1+d, last+d, 248, 255, 251, 250);
}

/* Measure rendered width of localized string with inline keycaps */
static float measure_ui_string_w(const char *utf8, int font_idx, float px_h) {
    if (!utf8 || !utf8[0] || !T.font_baked || !T.loc) return 0.0f;
    LocSegment segs[48];
    size_t nseg = loc_tokenize(T.loc, utf8, segs, 48);
    const BakedFont *bf = &T.fonts[font_idx];
    float glyph_scale = (bf->px_height > 0.0f) ? (px_h / bf->px_height) : 1.0f;
    float icon_h = px_h * 1.24f;
    float total_w = 0.0f;
    for (size_t k = 0; k < nseg; k++) {
        if (segs[k].kind == LOC_SEG_TEXT && segs[k].text) {
            const char *p = segs[k].text, *pe = segs[k].text + segs[k].len;
            while (p < pe) {
                uint32_t cp = utf8_next(&p);
                if (cp < 0x20) continue;
                const BakedGlyph *gl = find_glyph(bf, cp);
                if (gl) total_w += gl->advance * glyph_scale;
            }
        } else if (segs[k].kind == LOC_SEG_ICON && T.icon_tex &&
                   segs[k].icon_id >= 0 && segs[k].icon_id < UI_ICON_COUNT) {
            const UiIconRect *ir = &g_ui_icon_rects[segs[k].icon_id];
            float iw = icon_h * ((float)ir->w / (float)(ir->h > 0 ? ir->h : 1));
            total_w += iw + px_h * 0.28f;
        }
    }
    return total_w;
}

/* Draw localized string with inline keycaps, optically centered on vertical coordinate cy */
static void draw_ui_string_mid(const char *utf8, int font_idx, float px_h,
                               float x, float cy, int align,
                               uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (!utf8 || !utf8[0] || !T.font_baked || !T.loc) return;
    LocSegment segs[48];
    size_t nseg = loc_tokenize(T.loc, utf8, segs, 48);
    const BakedFont *bf = &T.fonts[font_idx];
    float glyph_scale = (bf->px_height > 0.0f) ? (px_h / bf->px_height) : 1.0f;
    float icon_h = px_h * 1.24f;
    float total_w = 0.0f;
    for (size_t k = 0; k < nseg; k++) {
        if (segs[k].kind == LOC_SEG_TEXT && segs[k].text) {
            const char *p = segs[k].text, *pe = segs[k].text + segs[k].len;
            while (p < pe) {
                uint32_t cp = utf8_next(&p);
                if (cp < 0x20) continue;
                const BakedGlyph *gl = find_glyph(bf, cp);
                if (gl) total_w += gl->advance * glyph_scale;
            }
        } else if (segs[k].kind == LOC_SEG_ICON && T.icon_tex &&
                   segs[k].icon_id >= 0 && segs[k].icon_id < UI_ICON_COUNT) {
            const UiIconRect *ir = &g_ui_icon_rects[segs[k].icon_id];
            float iw = icon_h * ((float)ir->w / (float)(ir->h > 0 ? ir->h : 1));
            total_w += iw + px_h * 0.28f;
        }
    }
    float cur_x = x;
    if (align == 2) cur_x -= total_w * 0.5f;
    else if (align == 1) cur_x -= total_w;
    /* Cap-height optical baseline: uppercase letters, digits, and keycap badges share exact vertical center cy */
    float cap_h = bf->ascent * 0.72f * glyph_scale;
    float base_y = cy + cap_h * 0.5f;
    float sh = fmaxf(1.25f, px_h * 0.065f);

    for (size_t k = 0; k < nseg; k++) {
        if (segs[k].kind == LOC_SEG_TEXT && segs[k].text) {
            const char *p = segs[k].text, *pe = segs[k].text + segs[k].len;
            while (p < pe) {
                uint32_t cp = utf8_next(&p);
                if (cp < 0x20) continue;
                const BakedGlyph *gl = find_glyph(bf, cp);
                if (!gl) continue;
                if (gl->w > 0.0f && gl->h > 0.0f) {
                    float gx0 = cur_x + gl->xoff * glyph_scale;
                    float gy0 = base_y + gl->yoff * glyph_scale;
                    float gx1 = gx0 + gl->w * glyph_scale;
                    float gy1 = gy0 + gl->h * glyph_scale;
                    push_quad(HD_TEX_FONT, gx0 + sh, gy0 + sh, gx1 + sh, gy1 + sh,
                              gl->u0, gl->v0, gl->u1, gl->v1, 0, 0, 0, (uint8_t)(a * 4 / 5));
                    push_quad(HD_TEX_FONT, gx0, gy0, gx1, gy1,
                              gl->u0, gl->v0, gl->u1, gl->v1, r, g, b, a);
                }
                cur_x += gl->advance * glyph_scale;
            }
        } else if (segs[k].kind == LOC_SEG_ICON && T.icon_tex &&
                   segs[k].icon_id >= 0 && segs[k].icon_id < UI_ICON_COUNT) {
            const UiIconRect *ir = &g_ui_icon_rects[segs[k].icon_id];
            float iw = icon_h * ((float)ir->w / (float)(ir->h > 0 ? ir->h : 1));
            float ix0 = cur_x + px_h * 0.10f;
            float iy0 = cy - icon_h * 0.5f;
            /* The PC keycaps in the shared atlas have a fixed green
             * border. Draw these five HUD hints in the actor palette,
             * leaving platform-specific button glyphs in their own colors. */
            int key = segs[k].icon_id;
            if (key >= UI_ICON_BTN_PC_KEY_E && key <= UI_ICON_BTN_PC_KEY_TAB) {
                static const char *const keys[] = {"E", "R", "F", "Q", "Tab"};
                draw_rect_border(ix0, iy0, ix0 + iw, iy0 + icon_h,
                                 fmaxf(1.0f, icon_h/14), 74, 184, 96, a);
                draw_ui_string_mid(keys[key - UI_ICON_BTN_PC_KEY_E], 2, px_h * 0.88f,
                                   ix0 + iw*0.5f, cy, 2, 222, 255, 232, a);
            } else {
                push_quad(HD_TEX_ICON, ix0, iy0, ix0 + iw, iy0 + icon_h,
                          ir->u0, ir->v0, ir->u1, ir->v1, 255, 255, 255, a);
            }
            cur_x += iw + px_h * 0.28f;
        }
    }
}

/* The two long fills and moving ECG occupy more of the panel than the
 * weapon or battery. Match their resting brightness to the battery
 * without fading the bezel, glyphs or warning colors. Green is tinted
 * to the actor at the end of the draw. */
typedef struct {
    uint8_t dark[3], mid[3], light[3], ink[3];
} VitalPalette;

static const VitalPalette health_normal = {
    {  6, 48, 20}, { 12, 144, 50}, { 70, 174, 110}, {182, 218, 198}};
static const VitalPalette stamina_normal = {
    {  8, 48, 38}, { 26, 136, 104}, {110, 169, 150}, {54, 211, 104}};
static const VitalPalette oxygen_normal = {
    { 10, 48, 86}, { 33, 155, 194}, {128, 191, 212}, {98, 205, 235}};
static const VitalPalette caution = {
    {100, 52, 10}, {214, 134, 32}, {245, 204, 124}, {255, 190, 78}};
static const VitalPalette danger = {
    { 84, 12, 10}, {214, 46, 38}, {255, 145, 128}, {255, 90, 74}};

static void draw_vital_bar(float x0, float y0, float x1, float y1, float fraction,
                           float u, int ticks, float pulse, const VitalPalette *c, uint8_t alpha) {
    /* Keep a visible sliver down to the last positive tick at 240p. */
    if (fraction > 0) fraction = fmaxf(fraction, 2.0f / (x1 - x0 - 12*u));
    draw_auriga_gauge(x0, y0, x1, y1, fraction, u, ticks, pulse,
                      c->dark[0], c->dark[1], c->dark[2],
                      c->mid[0], c->mid[1], c->mid[2],
                      c->light[0], c->light[1], c->light[2], alpha);
}

static void draw_survival_gauge(float x0, float x1, float y, float u,
                                Stage4Gauge gauge, bool air, uint8_t alpha) {
    const char *label = air ? "OXYGEN" : "INFECTION";
    if (!strcmp(g_hd_text_lang, "ru")) label = air ? "КИСЛОРОД" : "ЗАРАЖЕНИЕ";
    if (!strcmp(g_hd_text_lang, "de")) label = air ? "SAUERSTOFF" : "INFEKTION";
    if (!strcmp(g_hd_text_lang, "fr")) label = air ? "OXYGÈNE" : "INFECTION";
    if (!strcmp(g_hd_text_lang, "es")) label = air ? "OXÍGENO" : "INFECCIÓN";
    if (!strcmp(g_hd_text_lang, "it")) label = air ? "OSSIGENO" : "INFEZIONE";

    /* Both bars count down. Round once so 26% never shows a 25% alarm. */
    int pct = (100 * gauge.left + gauge.max - 1) / gauge.max;
    const VitalPalette *c = pct <= 25 ? &danger : air ? &oxygen_normal : &caution;
    const uint8_t *ink = c->ink;
    char amount[16];
    snprintf(amount, sizeof amount, "%d%%", pct);
    draw_solid_rect(x0, y - 10*u, x1, y - 9*u, ink[0], ink[1], ink[2], alpha / 2);
    draw_ui_string_mid(label, 0, 14*u, x0, y, 0, ink[0], ink[1], ink[2], alpha);
    draw_ui_string_mid(amount, 2, 14*u, x1, y, 1, ink[0], ink[1], ink[2], alpha);
    draw_vital_bar(x0, y + 10*u, x1, y + 22*u, (float)gauge.left / gauge.max,
                   u, 10, 1.0f, c, alpha);
}

/* HUD artwork uses green phosphor over neutral metal. Transfer only
 * that channel to the character's native RGB. Neutral white text, red
 * warnings, amber infection and blue oxygen keep their own meaning.
 * Scope the fade to this draw, including text, inline icons and fills. */
static void tint_hud(uint32_t first, const Stage4HudState *hud) {
    for (uint32_t i = first; i < T.nverts; ++i) {
        HdQuadVert *v = &T.verts[i];
        if (v->g > v->r && v->g > v->b) {
            float base = v->r < v->b ? v->r : v->b;
            float phosphor = v->g - base;
            v->r = (uint8_t)(base + phosphor * hud->hud_tint_r);
            v->g = (uint8_t)(base + phosphor * hud->hud_tint_g);
            v->b = (uint8_t)(base + phosphor * hud->hud_tint_b);
        }
        v->a = (uint8_t)(v->a * hud->hud_fade + 0.5f);
    }
}

static void hud_frame(float x, float y, float w, float h, float u, uint8_t alpha) {
    draw_panel_9slice(x, y, x + w, y + h, 7*u, 114, 232, 150, alpha);
    draw_solid_rect(x+7*u, y+7*u, x+w-7*u, y+h-7*u, 4, 9, 6, alpha/2);
}

/* The optional square concept sheet has a 740 x 614 frame. Map only
 * those UVs and cut the black corners away with two trapezoids. Keep
 * the central playfield in the guest aspect, independent of this art. */
static void draw_tracker_rim(float x, float y, float w, float h, float u) {
    const float stops[4] = {0, 8*u, h - 8*u, h};
    const float uv[4] = {205, 249, 775, 819};
    for (int row = 0; row < 3; ++row) {
        uint32_t first = T.nverts;
        push_quad(HD_TEX_TRACKER, x, y+stops[row], x+w, y+stops[row+1],
                  142/1024.f, uv[row]/1024, 882/1024.f, uv[row+1]/1024,
                  196, 246, 213, 252);
        for (uint32_t j = first; j < T.nverts; ++j) {
            HdQuadVert *v = &T.verts[j];
            if (v->y == y || v->y == y+h) {
                float side = v->x == x ? 1.0f : -1.0f;
                v->x += side * 8*u;
                v->u += side * 40/1024.f;
            }
        }
    }
}

/* Measure emitted geometry, including bevels, glows and glyph shadows.
 * Frame art isn't content. Coordinates are physical output pixels.
 * A negative clearance means the content crosses the inner edge. */
static void trace_panel(const char *name, uint32_t first, float x, float y,
                        float w, float h, float border) {
    if (!g_trace_hud_layout || first == T.nverts) return;
    float l = w, r = w, t = h, b = h;
    for (uint32_t i = first; i < T.nverts; ++i) {
        const HdQuadVert *v = &T.verts[i];
        l = fminf(l, v->x - x);
        t = fminf(t, v->y - y);
        r = fminf(r, x + w - v->x);
        b = fminf(b, y + h - v->y);
    }
    LOGI("panel", "%s %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f",
         name, x, y, w, h, l-border, t-border, r-border, b-border);
}

static void format_ammo(char *out, size_t size, const Stage4SlotInfo *slot) {
    char mag[16], reserve[16];
    if (slot->magazine < 0) snprintf(mag, sizeof mag, "INF");
    else snprintf(mag, sizeof mag, "%d%s", slot->magazine, slot->mag_pct ? "%" : "");
    if (slot->amount < 0) snprintf(reserve, sizeof reserve, "INF");
    else snprintf(reserve, sizeof reserve, "%d", slot->amount);
    snprintf(out, size, "%s / %s", mag, reserve);
}

static void emit_sight(const Stage4HudState *hud, float vp_w, float vp_h, float dw, float dh) {
    if (hud->sight >= 1 && hud->sight <= 4) {
        /* Sample the same centre as the guest line pixel. Its projection
         * already includes widescreen compensation. Keep a square shape. */
        float x = (hud->aim_x + 0.5f) * vp_w / dw;
        float y = (hud->aim_y + 0.5f) * vp_h / dh;
        float r = fmaxf(10.0f, 16*vp_h/720.0f);
        uint32_t begin = T.nverts;
        push_quad(HD_TEX_FONT, x-r, y-r, x+r, y+r, -16, -16, 16, 16, 113, 244, 179, 255);
        for (uint32_t i = begin; i < T.nverts; i++) T.verts[i].info[0] = hud->sight;
        if (g_trace_hud_layout) LOGI("sight", "%d %d %d %.2f %.2f", hud->sight, hud->aim_x, hud->aim_y, x, y);
    }
}

static void emit_stage4_hud(float vp_w, float vp_h, float dw, float dh) {
    if (!g_modern_controls && !g_modern_hud) return;
    Stage4HudState hud;
    stage4_snapshot_hud(&hud);
    if (!hud.in_gameplay) {
        /* An attract recording may emit just the native sight. */
        emit_sight(&hud, vp_w, vp_h, dw, dh);
        return;
    }

    float u = vp_h / 720.0f; /* resolution-independent UI unit (1.0 at 720p) */
    uint32_t first = T.nverts;
    const float mx = roundf(28*u), my = mx;
    const float panel_w = roundf(248*u), panel_h = roundf(84*u);
    const float pad = roundf(15*u), gap = roundf(8*u), light_h = roundf(48*u);
    uint32_t vb = mem_r32(rg(0x800A86A8u));
    float t_sec = (float)vb / 60.0f;
    bool is_ru = (strcmp(g_hd_text_lang, "ru") == 0);

    /* Vitals and optional status rows share a single inset. */
    if (hud.hud_visible && g_modern_hud) {
        int rows = (hud.infection.max > 0) + (hud.oxygen.max > 0);
        float bh = panel_h + roundf(37*u*rows);
        const float ix0 = mx + pad, iy0 = my + pad, ix1 = mx + panel_w - pad;
        hud_frame(mx, my, panel_w, bh, u, 248);
        uint32_t content = T.nverts;
        draw_scanlines(ix0, iy0, ix1, my + bh - pad, 3*u, 20);

        bool crit = hud.health_pct <= 25;
        bool warn = hud.health_pct <= 50;
        float hit = hud.ecg_impact;
        float pulse = crit ? 0.75f + 0.25f*sinf(t_sec*6.5f) : 0.90f + 0.10f*hit;
        float cy = iy0 + 10*u;
        draw_glow_icon(UI_ICON_ITEM_HUD_HEALTH, ix0 + 8*u, cy, 16*u, 16*u,
                       26, 255, 65, 255,
                       60, 238, 120, 120);

        const VitalPalette *hp = crit ? &danger : warn ? &caution : &health_normal;
        /* A fresh hit warms the normal trace. Once a warning is active
         * its hue matches both the percentage and the fill. */
        draw_ecg_trace(ix0 + 23*u, iy0 - u, ix1 - 49*u, iy0 + 21*u, u, &hud,
                       warn ? hp->ink[0] : (uint8_t)(24 + 211*hit),
                       warn ? hp->ink[1] : (uint8_t)(192 - 88*hit),
                       warn ? hp->ink[2] : 78);
        char hp_txt[16];
        snprintf(hp_txt, sizeof hp_txt, "%d%%", hud.health_pct);
        draw_ui_string_mid(hp_txt, 2, 17*u, ix1, cy, 1, hp->ink[0],
                           crit ? (uint8_t)(hp->ink[1] + 30*pulse) : hp->ink[1], hp->ink[2], 255);
        draw_vital_bar(ix0, iy0 + 27*u, ix1, iy0 + 40*u, hud.health, u, 12, pulse, hp, 255);

        /* Warn before sprint cuts out. The icon stays red during cooldown
         * even when no fill remains. Ease back to idle over the last 15%. */
        const VitalPalette *st = hud.exhausted || hud.stamina <= 0.10f ? &danger :
                                 hud.stamina <= 0.25f ? &caution : &stamina_normal;
        float effort = fminf(1, (1 - hud.stamina) / 0.15f);
        uint8_t st_a = st == &stamina_normal ? (uint8_t)(194 + 36*effort) : 245;
        cy = iy0 + 50*u;
        draw_icon_fit(UI_ICON_ITEM_HUD_STAMINA, ix0 + 7*u, cy, 13*u, 13*u,
                      st->ink[0], st->ink[1], st->ink[2], st_a);
        draw_vital_bar(ix0 + 20*u, cy - 5*u, ix1, cy + 5*u, hud.stamina,
                       u, 10, 0.65f + 0.35f*effort, st, st_a);

        float y = my + panel_h;
        if (hud.infection.max) {
            draw_survival_gauge(ix0, ix1, y, u, hud.infection, false, 248);
            y += 37*u;
        }
        if (hud.oxygen.max)
            draw_survival_gauge(ix0, ix1, y, u, hud.oxygen, true, 248);
        trace_panel("vitals", content, mx, my, panel_w, bh, 7*u);
    } else if (hud.hud_visible && (hud.stamina < 0.995f || hud.sprint_active)) {
        /* Classic health ends near y=76. Allow one native row each for
         * air and infection before placing the PC-only stamina strip. */
        int rows = (hud.infection.max > 0) + (hud.oxygen.max > 0);
        float bx = mx, by = (86 + 34*rows)*u;
        float bw = panel_w, bh = 36*u;
        float cy = by + bh * 0.5f;
        hud_frame(bx, by, bw, bh, u, 242);
        uint32_t content = T.nverts;
        draw_icon_fit(UI_ICON_ITEM_HUD_STAMINA, bx + 16.0f * u, cy, 12.0f * u, 12.0f * u,
                      hud.exhausted ? 255 : 168, hud.exhausted ? 150 : 255, hud.exhausted ? 120 : 228, 255);
        draw_auriga_gauge(bx + 28.0f * u, cy - 4.0f * u,
                          bx + bw - 14.0f * u, cy + 4.0f * u,
                          hud.stamina, u, 10, 1.0f,
                          hud.exhausted ? 76 : 10, hud.exhausted ? 24 : 68, hud.exhausted ? 16 : 54,
                          hud.exhausted ? 204 : 38, hud.exhausted ? 88 : 204, hud.exhausted ? 58 : 156,
                          hud.exhausted ? 255 : 168, hud.exhausted ? 168 : 255, hud.exhausted ? 136 : 228, 250);
        trace_panel("stamina", content, bx, by, bw, bh, 7*u);
    }

    /* 2. Compact Bottom-Right Tactical Weapon, Magazine Clip & Reserve Ammo Monitor */
    if (hud.hud_visible && g_modern_hud && hud.active_weapon >= 48u && hud.wheel_mode == S4_WHEEL_NONE) {
        float wx = vp_w - panel_w - mx, wy = vp_h - panel_h - my;
        hud_frame(wx, wy, panel_w, panel_h, u, 248);
        float ix0 = wx + pad, iy0 = wy + pad, ix1 = wx + panel_w - pad;
        uint32_t content = T.nverts;
        draw_scanlines(ix0, iy0, ix1, wy + panel_h - pad, 3*u, 20);
        float top_cy = iy0 + 14*u;
        draw_weapon_art((int)hud.active_weapon, hud.active_weapon_icon,
                        ix0 + 34*u, top_cy, 68*u, 32*u,
                        108, 255, 162, 255, true);
        if (hud.active_weapon_mag >= 0) {
            char mbuf[24], rbuf[24];
            if (hud.active_weapon_mag_pct)
                snprintf(mbuf, sizeof mbuf, "%d%%", hud.active_weapon_mag);
            else
                snprintf(mbuf, sizeof mbuf, "%02d", hud.active_weapon_mag);
            if (hud.active_weapon_ammo < 0)
                snprintf(rbuf, sizeof rbuf, "/ INF");
            else
                snprintf(rbuf, sizeof rbuf, "/ %03d", hud.active_weapon_ammo);
            bool mag_empty = (hud.active_weapon_mag == 0);
            float rw = measure_ui_string_w(rbuf, 2, 14.0f * u);
            draw_ui_string_mid(rbuf, 2, 14.0f * u, ix1, top_cy + 2.5f * u, 1,
                               146, 206, 168, 230);
            draw_ui_string_mid(mbuf, 2, 22.0f * u, ix1 - rw - 6.0f * u, top_cy, 1,
                               mag_empty ? 242 : 238,
                               mag_empty ? 78  : 255,
                               mag_empty ? 68  : 242, 255);
        } else {
            char abuf[24];
            if (hud.active_weapon_ammo < 0) snprintf(abuf, sizeof abuf, "INF");
            else snprintf(abuf, sizeof abuf, "%03d", hud.active_weapon_ammo);
            draw_ui_string_mid(abuf, 2, 22.0f * u, ix1, top_cy, 1,
                               hud.active_weapon_ammo == 0 ? 242 : 238,
                               hud.active_weapon_ammo == 0 ? 78  : 255,
                               hud.active_weapon_ammo == 0 ? 68  : 242, 255);
        }

        /* Subtle divider + weapon name + compact keycap hints */
        draw_solid_rect(ix0, iy0 + 34*u, ix1, iy0 + 35*u, 52, 82, 62, 130);
        float bot_cy = iy0 + 47*u;
        const char *wname = T.loc ? loc_get_bank_string(T.loc, "TEXTUK.TUK", hud.active_weapon_tuk) : "";
        const char *whints = (hud.active_weapon_mag >= 0) ? "{BTN_RELOAD} {BTN_WEAPON_WHEEL}" : "{BTN_WEAPON_WHEEL}";
        float hw = measure_ui_string_w(whints, 1, 12.0f * u);
        float max_nw = (ix1 - ix0) - hw - 8.0f * u;
        float wfont = 12.0f * u;
        float nw = measure_ui_string_w(wname ? wname : "", 0, wfont);
        if (nw > max_nw && nw > 1.0f) wfont *= (max_nw / nw);
        draw_ui_string_mid(wname ? wname : "", 0, wfont, ix0, bot_cy, 0,
                           132, 224, 158, 240);
        draw_ui_string_mid(whints, 1, 12.0f * u, ix1, bot_cy, 1,
                           185, 212, 194, 220);
        trace_panel("weapon", content, wx, wy, panel_w, panel_h, 7*u);
    }

    /* Active item and keycard count. */
    if (hud.hud_visible && g_modern_hud && hud.active_item >= 64u &&
        hud.active_item != 76u && hud.active_item != 77u && hud.wheel_mode == S4_WHEEL_NONE) {
        bool has_fl = (hud.flashlight_on || hud.flashlight_owned);
        bool is_kc = (hud.active_item >= 67u && hud.active_item <= 73u);
        const char *iname = T.loc ? loc_get_bank_string(T.loc, "TEXTUK.TUK", hud.active_item_tuk) : "";
        if (!iname) iname = "";

        float nf = 12*u;
        float name_w = measure_ui_string_w(iname, 0, nf);
        float qh = roundf(58*u);
        float qx = vp_w - panel_w - mx, qy = my + (has_fl ? light_h + gap : 0);
        uint8_t qa = 248;
        hud_frame(qx, qy, panel_w, qh, u, qa);
        float ix0 = qx + pad, ix1 = qx + panel_w - pad;
        float cy = qy + qh * 0.5f;
        uint32_t content = T.nverts;
        draw_scanlines(ix0, qy + pad, ix1, qy + qh - pad, 3*u, 18);

        float icon_cx = ix0 + 11.0f * u;
        float text_x0 = ix0 + 27.0f * u;
        if (!is_kc) {
            /* Compact inline [G] emerald keycap badge ONLY for usable items */
            float kw = 16.0f * u, kh = 16.0f * u;
            if (g_hd_text_plat != LOC_PLAT_PC) {
                draw_ui_string_mid("{BTN_USE_ITEM}", 1, 13.0f * u, ix0 + kw * 0.5f, cy, 2, 226, 255, 236, qa);
            } else {
                draw_solid_rect(ix0, cy - kh * 0.5f, ix0 + kw, cy + kh * 0.5f, 8, 22, 15, qa);
                draw_rect_border(ix0, cy - kh * 0.5f, ix0 + kw, cy + kh * 0.5f,
                                 fmaxf(1.0f, 1.1f * u), 78, 235, 134, qa);
                draw_ui_string_mid("G", 2, 10.0f * u, ix0 + kw * 0.5f, cy, 2, 226, 255, 236, qa);
            }
            icon_cx = ix0 + kw + 14.0f * u;
            text_x0 = ix0 + kw + 28.0f * u;
        }

        draw_glow_icon(hud.active_item_icon, icon_cx, cy,
                       19.0f * u, 19.0f * u, 232, 252, 240, qa,
                       64, 240, 122, 82);

        float max_tw = (ix1 - text_x0);
        if (name_w > max_tw && name_w > 1.0f) nf *= (max_tw / name_w);
        draw_ui_string_mid(iname, 0, nf, text_x0, cy - 8.0f * u, 0, 156, 228, 178, qa);

        if (is_kc) {
            char ksub[32];
            if (hud.keycard_count > 1)
                snprintf(ksub, sizeof ksub, "%s (%d)", is_ru ? "ДОПУСК" : "PASS", hud.keycard_count);
            else
                snprintf(ksub, sizeof ksub, "%s", is_ru ? "ДОПУСК" : "PASS");
            draw_ui_string_mid(ksub, 2, 10.0f * u, text_x0, cy + 8.0f * u, 0, 212, 244, 220, qa);
        } else {
            char qbuf[24];
            if (hud.active_item_pct) snprintf(qbuf, sizeof qbuf, "%d%%", hud.active_item_amt);
            else snprintf(qbuf, sizeof qbuf, "x%d", hud.active_item_amt);
            draw_ui_string_mid(qbuf, 2, 11.5f * u, text_x0, cy + 8.0f * u, 0, 236, 255, 242, qa);
            /* Compact inline keycard count badge when carrying keycards alongside a consumable */
            if (hud.keycard_count > 0) {
                float tab_w = measure_ui_string_w("{BTN_ITEM_WHEEL}", 1, 12*u);
                float kx = ix1 - tab_w - 10.0f * u;
                char kcnt[16];
                snprintf(kcnt, sizeof kcnt, "%d", hud.keycard_count);
                draw_ui_string_mid(kcnt, 2, 10.0f * u, kx, cy + 8.0f * u, 1, 150, 246, 176, qa);
                draw_icon_fit(UI_ICON_ITEM_KEYCARD, kx - 15.0f * u, cy + 8.0f * u,
                              12.0f * u, 12.0f * u, 150, 246, 176, qa);
            }
        }
        draw_ui_string_mid("{BTN_ITEM_WHEEL}", 1, 12*u, ix1, cy + 8.0f * u, 1,
                           185, 212, 194, 210);
        trace_panel("item", content, qx, qy, panel_w, qh, 7*u);
    }

    /* Original tracker (343FC). Two mirrored 27 x 43 halves, displayed
     * with the same pixel aspect as the 368 x 240 NTSC image at 4:3.
     * Keep the full rectangular contact field, including the corners. */
    if (hud.hud_visible && g_modern_hud && hud.tracker_active &&
        hud.wheel_mode == S4_WHEEL_NONE && hud.tracker_slide < 1.0f) {
        const float ry = 60*u, rx = ry * (54.0f / 43.0f) * (320.0f / 368.0f);
        const float h = 2*ry + 16*u, w = 2*rx + 16*u;
        const float tx = mx - (w + mx) * hud.tracker_slide, ty = vp_h - h - my;
        const float cx = tx + w * 0.5f, cy = ty + h * 0.5f;
        const float x0 = cx - rx, x1 = cx + rx, y0 = cy - ry, y1 = cy + ry;
        const uint8_t ta = 250, tr = 54, tg = 255, tb = 124;
        if (T.slim_tracker) {
            draw_tracker_rim(tx, ty, w, h, u);
            draw_solid_rect(x0, y0, x1, y1, 3, 10, 5, 135);
        } else {
            /* Older asset packs provide a broad bezel. Reuse only the
             * glass and build a slim surround with the shared panel. */
            hud_frame(tx, ty, w, h, u, ta);
            draw_solid_rect(x0, y0, x1, y1, 2, 10, 5, 245);
            if (T.tracker_tex)
                push_quad(HD_TEX_TRACKER, x0, y0, x1, y1, .20f, .20f, .80f, .80f, tr, tg, tb, ta);
        }
        draw_rect_border(x0-u, y0-u, x1+u, y1+u, u, tr, tg, tb, 78);
        for (int i = 1; i < 10; ++i) {
            float x = x0 + (x1-x0)*i/10.0f;
            float y = y0 + (y1-y0)*i/10.0f;
            float tick = (i == 5 ? 6 : 3)*u;
            draw_solid_rect(x, y0, x+u, y0+tick, tr, tg, tb, 130);
            draw_solid_rect(x, y1-tick, x+u, y1, tr, tg, tb, 130);
            draw_solid_rect(x0, y, x0+tick, y+u, tr, tg, tb, 130);
            draw_solid_rect(x1-tick, y, x1, y+u, tr, tg, tb, 130);
        }

        uint32_t content = T.nverts;
        /* The guest uses eight texture pairs, selected by its ping clock.
         * The bands separate vertically from the centre, then the whole
         * display brightens. Sample the guest phase, never the host FPS. */
        const unsigned phase = hud.tracker_phase;
        draw_solid_rect(x0, y0, x1, y1, tr, tg, tb, phase == 6 ? 55 : 9);
        if (phase >= 1 && phase <= 5) {
            static const float band[] = {0, 0.05f, 0.14f, 0.34f, 0.62f, 0.91f};
            for (int dir = -1; dir <= 1; dir += 2) {
                float y = cy + dir * band[phase] * ry;
                float lo = fmaxf(y0, y - 10*u), hi = fminf(y1, y + 10*u);
                draw_grad_rect_v(x0, lo, x1, y, tr, tg, tb, 0, tr, tg, tb, 62);
                draw_grad_rect_v(x0, y, x1, hi, tr, tg, tb, 62, tr, tg, tb, 0);
                draw_solid_rect(x0, y-u, x1, y+u, tr, tg, tb, 90);
            }
        }
        draw_scanlines(x0, y0, x1, y1, 3*u, 40);
        draw_solid_rect(cx-u, y0, cx+u, y1, tr, tg, tb, 38);
        draw_solid_rect(x0, cy-u, x1, cy+u, tr, tg, tb, 38);
        draw_solid_rect(cx-2*u, cy-2*u, cx+2*u, cy+2*u, 225, 255, 242, ta);

        /* 2x2 player marker and 7x7 contacts share the same coordinate
         * system. The game accepts offsets of +/-26 and +/-20. */
        for (int b = 0; b < hud.tracker_blip_count; b++) {
            float x = cx + hud.tracker_blips[b].nx * (26.0f/27.0f) * rx;
            float y = cy + hud.tracker_blips[b].ny * (20.0f/21.5f) * ry;
            float r = (phase == 6 ? 8.0f : 7.0f) * u;
            draw_solid_rect(fmaxf(x0,x-r), fmaxf(y0,y-r), fminf(x1,x+r), fminf(y1,y+r), tr, tg, tb, 70);
            draw_solid_rect(fmaxf(x0,x-4*u), fmaxf(y0,y-4*u), fminf(x1,x+4*u), fminf(y1,y+4*u), tr, tg, tb, ta);
            draw_solid_rect(x-2*u, y-2*u, x+2*u, y+2*u, 255, 255, 245, ta);
        }
        trace_panel("tracker", content, x0, y0, x1-x0, y1-y0, 0);
        float led_x = tx + w - 19*u, led_y = ty + 3.5f*u;
        draw_solid_rect(led_x - 6*u, led_y - u, led_x + 6*u, led_y + u, tr, tg, tb,
                        hud.tracker_blip_count ? ta : 100);
    }

    /* Flashlight and selected item share the same right column. */
    if (g_modern_hud && hud.hud_visible && (hud.flashlight_on || hud.flashlight_owned)) {
        float bx = vp_w - panel_w - mx, by = my;
        uint8_t fa = hud.flashlight_on ? 248 : 226;
        hud_frame(bx, by, panel_w, light_h, u, fa);
        float ix0 = bx + pad, ix1 = bx + panel_w - pad;
        float cy = by + light_h * 0.5f;
        uint32_t content = T.nverts;
        draw_scanlines(ix0, by + pad, ix1, by + light_h - pad, 3*u, 16);

        float key_w = measure_ui_string_w("{BTN_FLASHLIGHT}", 1, 12*u);
        float icon_x = ix0 + key_w + 14*u;
        draw_ui_string_mid("{BTN_FLASHLIGHT}", 1, 12*u, ix0, cy, 0, 225, 240, 230, fa);
        draw_glow_icon(UI_ICON_ITEM_FLASHLIGHT, icon_x, cy, 18*u, 18*u,
                       hud.flashlight_on ? 155 : 156,
                       hud.flashlight_on ? 255 : 182,
                       hud.flashlight_on ? 186 : 164, fa,
                       60, 240, 120, hud.flashlight_on ? 125 : 0);
        bool fl_low = (hud.flashlight_pct <= 20);
        draw_auriga_gauge(icon_x + 17*u, cy - 6*u, ix1 - 44*u, cy + 6*u,
                          (float)hud.flashlight_pct / 100.0f, u, 6,
                          hud.flashlight_on ? 1.0f : 0.62f,
                          fl_low ? 82  : (hud.flashlight_on ? 12 : 16),
                          fl_low ? 14  : (hud.flashlight_on ? 72 : 48),
                          fl_low ? 12  : (hud.flashlight_on ? 36 : 30),
                          fl_low ? 210 : (hud.flashlight_on ? 44 : 62),
                          fl_low ? 48  : (hud.flashlight_on ? 218 : 140),
                          fl_low ? 40  : (hud.flashlight_on ? 106 : 92),
                          fl_low ? 255 : (hud.flashlight_on ? 178 : 148),
                          fl_low ? 150 : (hud.flashlight_on ? 255 : 204),
                          fl_low ? 136 : (hud.flashlight_on ? 208 : 168),
                          hud.flashlight_on ? 250 : 205);
        char fltxt[24];
        snprintf(fltxt, sizeof fltxt, "%d%%", hud.flashlight_pct);
        draw_ui_string_mid(fltxt, 2, 15*u, ix1, cy, 1,
                           fl_low ? 255 : 214,
                           fl_low ? 98 : 255,
                           fl_low ? 84 : 230, fa);
        trace_panel("battery", content, bx, by, panel_w, light_h, 7*u);
    }

    /* 4. Sleek Contextual Interact Prompt (compact titanium strip safely above subtitle zone) */
    if (hud.hud_visible && hud.interact_available && hud.wheel_mode == S4_WHEEL_NONE) {
        const char *prompt = T.loc ? loc_ui(T.loc, "prompt_interact") : "{BTN_INTERACT}  INTERACT";
        float pw = 252.0f * u, ph = 42.0f * u;
        float px = vp_w * 0.5f - pw * 0.5f, py = vp_h * 0.695f;
        float glow_p = 0.75f + 0.25f * sinf(t_sec * 4.5f);
        draw_panel_9slice(px, py, px + pw, py + ph, 7.0f * u, 224, 252, 232, 242);
        draw_grad_rect_v(px + 12.0f * u, py + 8.0f * u, px + pw - 12.0f * u, py + ph - 8.0f * u,
                         75, 245, 122, (uint8_t)(24.0f * glow_p), 75, 245, 122, 4);
        uint32_t content = T.nverts;
        float size = 13*u, width = measure_ui_string_w(prompt, 1, size);
        if (width > pw - 30*u) size *= (pw - 30*u)/width;
        draw_ui_string_mid(prompt, 1, size, vp_w * 0.5f, py + ph * 0.5f, 2, 236, 252, 240, 255);
        trace_panel("prompt", content, px, py, pw, ph, 7*u);
    }

    /* 5. Alien USM Auriga // FATHER Industrial Radial Weapon & Item Wheel */
    if (hud.wheel_mode != S4_WHEEL_NONE) {
        float anim = hud.wheel_anim;
        if (anim < 0.05f) anim = 0.05f;
        float wscale = 0.90f + 0.10f * anim;
        uint8_t wa = (uint8_t)(255.0f * anim);

        /* Soft full-screen tactical vignette dimming */
        draw_solid_rect(0.0f, 0.0f, vp_w, vp_h, 3, 7, 5, (uint8_t)(172.0f * anim));
        float cx = vp_w * 0.5f, cy = vp_h * 0.46f;

        /* Dead-centered mechanical ring & octagonal FATHER CRT hub (2K Google Flow chrome) */
        float ring_d = 568.0f * u * wscale;
        if (T.wheel_tex) {
            push_quad(HD_TEX_WHEEL,
                      cx - ring_d * 0.5f, cy - ring_d * 0.5f,
                      cx + ring_d * 0.5f, cy + ring_d * 0.5f,
                      0.0f, 0.0f, 1.0f, 1.0f, 242, 250, 244, wa);
        }

        /* Animated CRT scan-sweep strictly inside the central octagonal FATHER glass */
        float hub_r = 76.0f * u * wscale;
        draw_scanlines(cx - hub_r * 0.80f, cy - hub_r * 0.78f,
                       cx + hub_r * 0.80f, cy + hub_r * 0.78f, 3.0f * u, (uint8_t)(26.0f * anim));
        float sweep_y = (cy - hub_r * 0.74f) + fmodf(t_sec * 42.0f * u, hub_r * 1.42f);
        draw_grad_rect_v(cx - hub_r * 0.72f, sweep_y - 10.0f * u,
                         cx + hub_r * 0.72f, sweep_y + 2.0f * u,
                         75, 245, 122, 0, 75, 245, 122, (uint8_t)(34.0f * anim));

        const Stage4SlotInfo *sel = (hud.wheel_selected >= 0 && hud.wheel_selected < 8 &&
                                     hud.slots[hud.wheel_selected].owned)
                                        ? &hud.slots[hud.wheel_selected]
                                        : NULL;

        /* Central FATHER Hub Telemetry — symmetrical 3-row stack optically centered on (cx, cy) */
        const char *title = (hud.wheel_mode == S4_WHEEL_WEAPON)
            ? (T.loc ? loc_ui(T.loc, "hud_weapon_wheel") : "WEAPONS")
            : (T.loc ? loc_ui(T.loc, "hud_item_wheel") : "ITEMS");
        char hub_hdr[64];
        if (sel)
            snprintf(hub_hdr, sizeof hub_hdr, "%s // 0%d", title, (hud.wheel_selected & 7) + 1);
        else
            snprintf(hub_hdr, sizeof hub_hdr, "FATHER // %s", title);
        draw_ui_string_mid(hub_hdr, 2, 11.5f * u * wscale, cx, cy - 30.0f * u * wscale, 2,
                           96, 248, 142, wa);

        const char *sel_name = NULL;
        if (sel) {
            sel_name = T.loc ? loc_get_bank_string(T.loc, "TEXTUK.TUK", sel->tuk_idx) : NULL;
            if (!sel_name) sel_name = "---";
        } else {
            sel_name = T.loc ? loc_ui(T.loc, "hud_slot_empty") : "EMPTY";
            if (!sel_name || strcmp(sel_name, "hud_slot_empty") == 0) sel_name = "EMPTY";
        }
        float sel_f = 15.5f * u * wscale;
        float max_hub_w = hub_r * 1.62f;
        float sel_w = measure_ui_string_w(sel_name, 0, sel_f);
        if (sel_w > max_hub_w && sel_w > 1.0f) sel_f *= (max_hub_w / sel_w);
        draw_ui_string_mid(sel_name, 0, sel_f, cx, cy, 2,
                           sel ? 244 : 130, sel ? 255 : 154, sel ? 246 : 138, wa);

        char stat_buf[48];
        if (sel && hud.wheel_mode == S4_WHEEL_WEAPON) {
            format_ammo(stat_buf, sizeof stat_buf, sel);
        } else if (sel && hud.wheel_mode == S4_WHEEL_ITEM && sel->item_code >= 67u && sel->item_code <= 73u) {
            snprintf(stat_buf, sizeof stat_buf, "%s", is_ru ? "ДОПУСК" : "PASS");
        } else if (sel) {
            snprintf(stat_buf, sizeof stat_buf, "%d", sel->amount < 0 ? 999 : sel->amount);
        } else {
            snprintf(stat_buf, sizeof stat_buf, "---");
        }
        draw_ui_string_mid(stat_buf, 2, 14.5f * u * wscale, cx, cy + 28.0f * u * wscale, 2,
                           sel ? 246 : 104, sel ? 200 : 124, sel ? 94 : 112, wa);

        /* 8 Radial Slot Modules nested dead-center along the mechanical channel (zero spoilers!) */
        float rad = 162.0f * u * wscale;
        float card_w = ((hud.wheel_mode == S4_WHEEL_WEAPON) ? 108.0f : 100.0f) * u * wscale;
        float card_h = 66.0f * u * wscale;
        float cb = 7.0f * u * wscale;

        for (int i = 0; i < 8; i++) {
            float ang = -1.5707963f + (float)i * 0.7853982f;
            float sx = cx + cosf(ang) * rad;
            float sy = cy + sinf(ang) * rad;
            const Stage4SlotInfo *sl = &hud.slots[i];
            bool is_sel = (sl->owned && i == hud.wheel_selected);
            float c0x = sx - card_w * 0.5f, c0y = sy - card_h * 0.5f;
            float c1x = sx + card_w * 0.5f, c1y = sy + card_h * 0.5f;

            if (sl->owned) {
                /* Chamfered titanium mini-CRT card: luminous emerald bezel tint + inner CRT glow */
                draw_panel_9slice(c0x, c0y, c1x, c1y, cb,
                                  is_sel ? 186 : 212,
                                  is_sel ? 255 : 226,
                                  is_sel ? 208 : 218, wa);
                if (is_sel) {
                    draw_grad_rect_v(c0x + 14.0f * u * wscale, c0y + 11.0f * u * wscale,
                                     c1x - 14.0f * u * wscale, c1y - 11.0f * u * wscale,
                                     75, 245, 122, (uint8_t)(66.0f * anim),
                                     75, 245, 122, (uint8_t)(18.0f * anim));
                }

                uint32_t content = T.nverts;
                /* Slot number badge (1..8) safely inside inner CRT corner */
                char num[4];
                snprintf(num, sizeof num, "%d", i + 1);
                draw_ui_string_mid(num, 2, 11.0f * u * wscale,
                                   c0x + 16.0f * u * wscale, c0y + 19.0f * u * wscale, 0,
                                   is_sel ? 165 : 146, is_sel ? 255 : 184, is_sel ? 192 : 160, wa);

                /* Active/equipped phosphor LED pip in top-right inner corner */
                if (sl->active) {
                    float pip = 5.0f * u * wscale;
                    draw_solid_rect(c1x - 16.0f * u * wscale - pip, c0y + 15.0f * u * wscale,
                                    c1x - 16.0f * u * wscale, c0y + 15.0f * u * wscale + pip,
                                    96, 255, 146, wa);
                }

                /* Weapon counts need a full line below the art. */
                if (hud.wheel_mode == S4_WHEEL_WEAPON) {
                    draw_weapon_art((int)sl->item_code, sl->icon_id, sx, sy - 7*u*wscale,
                                    card_w - 54*u*wscale, 24*u*wscale,
                                    is_sel ? 255 : 228, is_sel ? 255 : 244, is_sel ? 255 : 234,
                                    wa, is_sel);
                } else {
                    draw_glow_icon(sl->icon_id, sx, sy,
                                   card_w - 36.0f * u * wscale, card_h - 28.0f * u * wscale,
                                   is_sel ? 248 : 224, is_sel ? 255 : 238, is_sel ? 250 : 228, wa,
                                   75, 245, 122, is_sel ? (uint8_t)(125.0f * anim) : (uint8_t)(45.0f * anim));
                }

                char qty[36];
                if (hud.wheel_mode == S4_WHEEL_WEAPON) {
                    format_ammo(qty, sizeof qty, sl);
                    float font = 13*u*wscale;
                    float width = measure_ui_string_w(qty, 2, font);
                    if (width > card_w - 28*u*wscale)
                        font *= (card_w - 28*u*wscale) / width;
                    float inset = fmaxf(19*u*wscale, 6.4f);
                    draw_ui_string_mid(qty, 2, font, sx, c1y - inset, 2,
                                       sl->magazine ? 218 : 255, sl->magazine ? 255 : 114,
                                       sl->magazine ? 230 : 84, wa);
                    if (g_trace_hud_layout) LOGI("ammo", "%d %s", sl->item_code, qty);
                } else {
                    if (sl->item_code >= 67u && sl->item_code <= 73u)
                        snprintf(qty, sizeof qty, "ID");
                    else
                        snprintf(qty, sizeof qty, "%d", sl->amount < 0 ? 999 : sl->amount);
                    draw_ui_string_mid(qty, 2, 11.5f * u * wscale,
                                       c1x - 16.0f * u * wscale, c1y - 19.0f * u * wscale, 1,
                                       is_sel ? 160 : 240, is_sel ? 255 : 200, is_sel ? 188 : 112, wa);
                }
                trace_panel("slot", content, c0x, c0y, card_w, card_h, cb);
            } else {
                /* Unowned bay: dim recessed empty slot — ZERO silhouettes, ZERO spoilers */
                draw_panel_9slice(c0x, c0y, c1x, c1y, cb,
                                  134, 148, 140, (uint8_t)(152.0f * anim));
                uint32_t content = T.nverts;
                char num[4];
                snprintf(num, sizeof num, "%d", i + 1);
                draw_ui_string_mid(num, 2, 11.0f * u * wscale,
                                   c0x + 16.0f * u * wscale, c0y + 19.0f * u * wscale, 0,
                                   108, 136, 118, (uint8_t)(180.0f * anim));
                float dw = 18.0f * u * wscale, dh = fmaxf(1.5f, 2.0f * u);
                draw_solid_rect(sx - dw * 0.5f, sy - dh * 0.5f,
                                sx + dw * 0.5f, sy + dh * 0.5f, 70, 98, 80, (uint8_t)(160.0f * anim));
                trace_panel("empty", content, c0x, c0y, card_w, card_h, cb);
            }
        }

        /* Bottom Tactical Keycap Legend Strip — clear confirmation hint for Item Wheel */
        const char *lbl_wpn = T.loc ? loc_ui(T.loc, "hud_weapon_wheel") : "WEAPONS";
        const char *lbl_itm = T.loc ? loc_ui(T.loc, "hud_item_wheel") : "ITEMS";
        const char *lbl_fl  = T.loc ? loc_ui(T.loc, "hud_flashlight") : "FLASHLIGHT";
        bool is_ru_leg = (strcmp(g_hd_text_lang, "ru") == 0);
        char legend[192];
        if (hud.wheel_mode == S4_WHEEL_ITEM) {
            snprintf(legend, sizeof legend, "{BTN_INTERACT} / {BTN_FIRE} %s     {BTN_ITEM_WHEEL} %s",
                     is_ru_leg ? "ПРИМЕНИТЬ" : "USE",
                     is_ru_leg ? "ВЫБРАТЬ" : "SELECT");
        } else {
            snprintf(legend, sizeof legend, "{BTN_WEAPON_WHEEL} %s     {BTN_ITEM_WHEEL} %s     {BTN_FLASHLIGHT} %s",
                     lbl_wpn, lbl_itm, lbl_fl);
        }
        float lw = 510.0f * u, lh = 46.0f * u;
        float ly = cy + ring_d * 0.5f + 16.0f * u;
        if (ly + lh > vp_h - 24.0f * u) ly = vp_h - lh - 24.0f * u;
        draw_panel_9slice(cx - lw * 0.5f, ly, cx + lw * 0.5f, ly + lh, 8.0f * u,
                          218, 232, 224, (uint8_t)(235.0f * anim));
        uint32_t content = T.nverts;
        draw_ui_string_mid(legend, 1, 13.5f * u, cx, ly + lh * 0.5f, 2, 212, 236, 220, wa);
        trace_panel("legend", content, cx-lw*0.5f, ly, lw, lh, 8*u);
    }
    if (hud.hud_visible && hud.wheel_mode == S4_WHEEL_NONE) emit_sight(&hud, vp_w, vp_h, dw, dh);
    tint_hud(first, &hud);
}

/* Menu geometry is expressed in 720-line units. Keep the game's row
 * centres so the animated selection stripe follows the native focus. */
static const char *menu_copy(const char *key, const char *fallback) {
    const char *s = loc_ui(T.loc, key);
    return s && *s && strcmp(s, key) ? s : fallback;
}

static void menu_line(const char *s, float x, float y, float height, float width, bool accent) {
    float w = measure_ui_string_w(s, 1, height);
    if (w > width) height *= width / w;
    draw_ui_string_mid(s, 1, height, x, y, 2, accent ? 145 : 212, accent ? 240 : 227,
                       accent ? 201 : 220, 255);
}

static void menu_meter(float x, float y, float u, int value, bool dim) {
    float w = u*175, end = x + w, marker = x + w*value/8;
    uint8_t a = dim ? 95 : 246;
    draw_solid_rect(x-u, y-5*u, end+u, y+5*u, 2, 10, 10, 234);
    draw_solid_rect(x, y-3*u, end, y+3*u, 51, 82, 75, a);
    if (value) draw_grad_rect_h(x, y-3*u, marker, y+3*u, 38, 156, 125, a, 139, 255, 192, a);
    for (int n = 0; n <= 8; n++) {
        float t = x + w*n/8;
        draw_solid_rect(t-u*0.6f, y+6*u, t+u*0.6f, y+(n%4 ? 9 : 11)*u,
                        156, 194, 179, a);
    }
    draw_solid_rect(marker-3*u, y-8*u, marker+3*u, y+6*u, 10, 30, 26, 245);
    draw_solid_rect(marker-2*u, y-7*u, marker+2*u, y+5*u, 197, 255, 223, a);
    char digits[16];
    snprintf(digits, sizeof digits, "%d/8", value);
    draw_ui_string_mid(digits, 2, 24*u, end+13*u, y, 0, 204, 248, 224, a);
}

/* Consistent keycaps even on subpages where the original only prints
 * Back. Only advertise Enter for rows that actually offer Accept. */
static void menu_footer(float cx, float y, float u, float room, bool adjust,
                        bool accept, bool back, bool resume) {
    const char *key[3], *text[3];
    int n = 0;
    if (adjust) {
        key[n] = "A / D";
        text[n++] = menu_copy("menu_adjust_value", "Adjust");
    }
    if (accept) {
        key[n] = "ENTER";
        text[n++] = menu_copy("menu_choose_action", "Select");
    }
    if (resume || back) {
        key[n] = "ESC";
        text[n++] = resume ? menu_copy("menu_continue_action", "Resume") :
                             menu_copy("menu_go_back", "Back");
    }
    if (!n) return;
    float total = (n-1)*32.0f, cap[3], label[3];
    for (int i = 0; i < n; ++i) {
        cap[i] = measure_ui_string_w(key[i], 2, 18) + 22;
        label[i] = measure_ui_string_w(text[i], 1, 23);
        total += cap[i] + label[i] + 11;
    }
    u = fminf(u, room / total);
    float x = cx - u*total*0.5f;
    for (int i = 0; i < n; ++i) {
        float right = x + u*cap[i];
        draw_solid_rect(x, y-15*u, right, y+15*u, 4, 20, 17, 246);
        draw_rect_border(x, y-15*u, right, y+15*u, fmaxf(1,1.35f*u), 94, 187, 153, 245);
        draw_solid_rect(x+4*u, y+11*u, right-4*u, y+12*u, 63, 135, 106, 192);
        draw_ui_string_mid(key[i], 2, 18*u, (x+right)/2, y-u, 2, 183, 255, 216, 255);
        draw_ui_string_mid(text[i], 1, 23*u, right+11*u, y, 0, 222, 235, 226, 255);
        x = right + (43+label[i])*u;
    }
}

// The 2000x500 title belongs to ELOAD screens only.
static void loading_title(float cx, float y, float width, float u) {
    if (!T.logo_tex) {
        draw_ui_string_mid("A L I E N", 0, width*.13f, cx, y+width*.08f, 2, 209, 236, 221, 255);
        draw_ui_string_mid("R E S U R R E C T I O N", 0, width*.048f, cx, y+width*.19f,
                           2, 135, 220, 158, 255);
        return;
    }
    float x = cx - width * 0.5f, h = width * 0.25f;
    push_quad(HD_TEX_LOGO, x + 2*u, y + 4*u, x + width + 2*u, y + h + 4*u,
              0, 0, 1, 1, 0, 0, 0, 215);
    push_quad(HD_TEX_LOGO, x, y, x + width, y + h, 0, 0, 1, 1, 255, 255, 255, 255);
}

static void emit_2k_screen(float vp_w, float vp_h) {
    if (!hd_screen_is_active()) return;
    float u = vp_h / 720.0f;
    HdScreenId id = T.active_screen;

    if (id == HD_SCR_CALIB) {
        /* Full 16:9 native HD brightness calibration screen with 2K Facehugger silhouettes */
        draw_solid_rect(0.0f, 0.0f, vp_w, vp_h, 0, 0, 0, 255);
        float m = 28.0f * u, brk = 42.0f * u, t = 3.0f * u;
        /* Crisp 16:9 safe-area corner brackets */
        draw_solid_rect(m, m, m + brk, m + t, 185, 210, 192, 220);
        draw_solid_rect(m, m, m + t, m + brk, 185, 210, 192, 220);
        draw_solid_rect(vp_w - m - brk, m, vp_w - m, m + t, 185, 210, 192, 220);
        draw_solid_rect(vp_w - m - t, m, vp_w - m, m + brk, 185, 210, 192, 220);
        draw_solid_rect(m, vp_h - m - t, m + brk, vp_h - m, 185, 210, 192, 220);
        draw_solid_rect(m, vp_h - m - brk, m + t, vp_h - m, 185, 210, 192, 220);
        draw_solid_rect(vp_w - m - brk, vp_h - m - t, vp_w - m, vp_h - m, 185, 210, 192, 220);
        draw_solid_rect(vp_w - m - t, vp_h - m - brk, vp_w - m, vp_h - m, 185, 210, 192, 220);

        float box = 180.0f * u, gap = 28.0f * u;
        float cy = vp_h * 0.50f;
        float lx = vp_w * 0.5f - gap * 0.5f - box, rx = vp_w * 0.5f + gap * 0.5f;
        draw_rect_border(lx, cy - box * 0.5f, lx + box, cy + box * 0.5f, 1.5f * u, 64, 78, 68, 220);
        draw_rect_border(rx, cy - box * 0.5f, rx + box, cy + box * 0.5f, 1.5f * u, 64, 78, 68, 220);
        /* Left Facehugger barely visible (~14%), Right Facehugger clearly visible (~46%) */
        push_quad(HD_TEX_SCREEN, lx + 12.0f * u, cy - box * 0.5f + 12.0f * u,
                  lx + box - 12.0f * u, cy + box * 0.5f - 12.0f * u,
                  0.0f, 0.0f, 1.0f, 1.0f, 44, 48, 45, 255);
        push_quad(HD_TEX_SCREEN, rx + 12.0f * u, cy - box * 0.5f + 12.0f * u,
                  rx + box - 12.0f * u, cy + box * 0.5f - 12.0f * u,
                  0.0f, 0.0f, 1.0f, 1.0f, 132, 144, 136, 255);

        float cx = vp_w * 0.5f, room = vp_w - 130*u;
        menu_line(menu_copy("calib_title", "Display calibration"), cx, 86*u, 38*u, room, true);
        menu_line(menu_copy("calib_dark", "For best results, play in a dark room."),
                  cx, 134*u, 23*u, room, false);
        menu_line(menu_copy("calib_dim", "Set display brightness to minimum, then slowly raise it"),
                  cx, 199*u, 25*u, room, false);
        menu_line(menu_copy("calib_left", "until the left silhouette is just visible."),
                  cx, 231*u, 25*u, room, false);
        menu_line(menu_copy("calib_edges", "Use the direction buttons to keep all four corners visible."),
                  cx, 509*u, 23*u, room, false);
        if (g_hd_text_plat == LOC_PLAT_PC)
            menu_footer(cx, 613*u, u, room, false, false, true, false);
        else {
            char back[96];
            snprintf(back, sizeof back, "{BTN_BACK}  %s", menu_copy("menu_back", "Back"));
            menu_line(back, cx, 613*u, 23*u, room, true);
        }
        return;
    }

    /* Full 16:9 2K background artwork */
    push_quad(HD_TEX_SCREEN, 0.0f, 0.0f, vp_w, vp_h, 0.0f, 0.0f, 1.0f, 1.0f, 255, 255, 255, 255);

    if (id == HD_SCR_SPLASH_DARK) {
        /* Subtle dark cinematic footer bar + crisp localized warning */
        draw_grad_rect_v(0.0f, vp_h * 0.78f, vp_w, vp_h, 0, 0, 0, 0, 0, 0, 0, 242);
        const char *hint = T.loc ? loc_ui(T.loc, "splash_dark_hint") : "This game is best played in the dark.";
        if (!hint || strcmp(hint, "splash_dark_hint") == 0)
            hint = "This game is best played in the dark.";
        draw_ui_string_mid(hint, 1, 23.0f * u, vp_w * 0.5f, vp_h * 0.905f, 2, 232, 242, 236, 255);
        return;
    }

    /* Level Loading Screens (ELOAD01/02/04/06/09): deep cinematic contrast band + shadowed HD logo + FATHER bar */
    draw_grad_rect_v(0.0f, 0.0f,         vp_w, vp_h * 0.22f, 3, 8, 6, 36,  3, 8, 6, 150);
    draw_grad_rect_v(0.0f, vp_h * 0.22f, vp_w, vp_h * 0.52f, 3, 8, 6, 150, 3, 8, 6, 224);
    draw_grad_rect_v(0.0f, vp_h * 0.52f, vp_w, vp_h * 0.74f, 3, 8, 6, 224, 3, 8, 6, 185);
    draw_grad_rect_v(0.0f, vp_h * 0.74f, vp_w, vp_h,         3, 8, 6, 185, 2, 6, 4, 232);

    loading_title(vp_w * 0.5f, vp_h * 0.285f, fminf(620*u, vp_w*0.70f), u);

    /* High-contrast localized "UPLOADING DATA" / "ЗАГРУЗКА ДАННЫХ" */
    const char *up = T.loc ? loc_ui(T.loc, "hud_uploading_data") : "UPLOADING DATA";
    if (!up || strcmp(up, "hud_uploading_data") == 0) up = "UPLOADING DATA";
    draw_ui_string_mid(up, 0, 19.5f * u, vp_w * 0.5f, vp_h * 0.56f, 2, 232, 255, 240, 255);

    /* FATHER OS Titanium Loading Bar: strictly monotonic real progress (0..100%), zero frantic bouncing */
    float bw = 436.0f * u, bh = 40.0f * u;
    float bx = vp_w * 0.5f - bw * 0.5f, by = vp_h * 0.605f;
    draw_panel_9slice(bx, by, bx + bw, by + bh, 11.0f * u, 228, 246, 236, 250);
    float fx0 = bx + 18.0f * u, fy0 = by + 12.0f * u;
    float fx1 = bx + bw - 18.0f * u, fy1 = by + bh - 12.0f * u;
    float load_pulse = 0.85f + 0.15f * sinf((float)(SDL_GetTicks() - T.screen_enter_tick) * 0.003f);
    draw_auriga_gauge(fx0, fy0, fx1, fy1, T.load_bar_pct, u, 16, load_pulse,
                      12, 72, 34, 44, 218, 104, 178, 255, 208, 255);

    /* Localized playable character name plate in bottom-right corner */
    bool is_ru = (strcmp(g_hd_text_lang, "ru") == 0);
    const char *cname = NULL;
    if (id == HD_SCR_LOAD_RIPLEY)          cname = is_ru ? "РИПЛИ" : "RIPLEY";
    else if (id == HD_SCR_LOAD_CALL)       cname = is_ru ? "КОЛЛ" : "CALL";
    else if (id == HD_SCR_LOAD_DISTEPHANO) cname = is_ru ? "ДИСТЕФАНО" : "DISTEPHANO";
    else if (id == HD_SCR_LOAD_CHRISTIE)   cname = is_ru ? "КРИСТИ" : "CHRISTIE";
    if (cname) {
        float pw = 228.0f * u, ph = 50.0f * u;
        float px = vp_w - pw - 44.0f * u, py = vp_h - ph - 36.0f * u;
        draw_panel_9slice(px, py, px + pw, py + ph, 13.0f * u, 228, 244, 236, 245);
        draw_ui_string_mid(cname, 0, 19.0f * u, px + pw * 0.5f, py + ph * 0.5f, 2, 236, 255, 242, 255);
    }
}

static void upload_text(SDL_GPUDevice *dev, SDL_GPUCommandBuffer *cmd) {
    if (T.nverts == 0) return;
    uint32_t bytes = T.nverts * (uint32_t)sizeof(HdQuadVert);
    void *dst = SDL_MapGPUTransferBuffer(dev, T.vtb, true);
    if (!dst) return;
    memcpy(dst, T.verts, bytes);
    SDL_UnmapGPUTransferBuffer(dev, T.vtb);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTransferBufferLocation src = {T.vtb, 0};
    SDL_GPUBufferRegion region = {T.vbuf, 0, bytes};
    SDL_UploadToGPUBuffer(cp, &src, &region, true);
    SDL_EndGPUCopyPass(cp);
}

// Interstitial only. Draw into a cleared swapchain target so the last
// gameplay HUD, menu and loading graphics can never flash between shots.
void hd_text_chapter(SDL_GPUDevice *dev, SDL_GPUCommandBuffer *cmd, float w, float h,
                     float progress) {
    T.nverts=T.nbatches=0;
    if(!T.pipe_win || !T.font_tex || !T.vtb || !T.loc_ready)return;
    float x=w*.5f, y=h*.5f, u=fminf(h/720.f,w/960.f);
    unsigned section=auriga_section();
    char code[48];
    snprintf(code,sizeof code,"%02u  /  %02u      +      %02u.%02u",
             auriga_chapter+1,AURIGA_DIVE+1,section&255,section>>8);
    draw_ui_string_mid("U S M    A U R I G A",1,28*u,x,y-22*u,2,196,224,217,250);
    draw_ui_string_mid(code,1,15*u,x,y+32*u,2,108,161,153,235);
    draw_solid_rect(x-125*u,y+6*u,x+125*u,y+7*u,38,66,59,255);
    draw_solid_rect(x-125*u,y+6*u,x+(-125+250*progress)*u,y+7*u,131,218,190,255);
    upload_text(dev,cmd);
}

bool hd_text_prepare(SDL_GPUDevice *dev, SDL_GPUCommandBuffer *cmd,
                     float vp_w, float vp_h, int disp_w, int disp_h,
                     bool widescreen_43_safe) {
    T.nverts = 0;
    T.nbatches = 0;
    if (auriga_shot || !hd_text_has_frame_draws()) return false;

    if (hd_screen_is_active()) {
        emit_2k_screen(vp_w, vp_h);
        upload_text(dev, cmd);
        return T.nverts && T.nbatches;
    }

    float dw = (float)(disp_w > 0 ? disp_w : 320);
    float dh = (float)(disp_h > 0 ? disp_h : 240);
    float scale_y = vp_h / dh;
    float safe_w = widescreen_43_safe ? (vp_h * (4.0f / 3.0f)) : vp_w;
    if (safe_w > vp_w) safe_w = vp_w;
    float scale_x = safe_w / dw;
    float ox = (vp_w - safe_w) * 0.5f;

    uint32_t now_vb = T.anim_frame;
    int text_count = (g_hd_text_enabled && T.have_front) ? T.front.count : 0;

    bool is_pause_screen = false, is_objectives_screen = false;
    bool settings = false, layout = false;
    for (int ci = 0; ci < text_count; ++ci) {
        const HdTextCmd *c = &T.front.cmds[ci];
        if (c->align != 2 || c->y > 56) continue;
        is_pause_screen |= menu_label(c, 18);
        is_objectives_screen |= menu_label(c, 151);
        settings |= menu_settings_title(c);
        layout |= menu_label(c, 145);
    }
    bool actions = false, go_back = false;
    bool pc = g_hd_text_plat == LOC_PLAT_PC && g_modern_controls;
    float unit = vp_h / 720.0f;
    if (settings || layout) {
        /* A muted glass backing keeps the lettering legible when the
         * attract camera flies past a lamp. The HD focus row is drawn below. */
        float edge = 0.12f*vp_w;
        float y0 = 59*scale_y, y1 = 183*scale_y;
        draw_grad_rect_h(0, y0, edge, y1, 1, 9, 8, 0, 1, 9, 8, 118);
        draw_solid_rect(edge, y0, vp_w-edge, y1, 1, 9, 8, 118);
        draw_grad_rect_h(vp_w-edge, y0, vp_w, y1, 1, 9, 8, 118, 1, 9, 8, 0);
    }
    if (is_pause_screen || is_objectives_screen) {
        /* Frame Pause / Mission Objectives terminal cleanly with our 2K riveted USM Auriga titanium bezel */
        float u_m = vp_h / 720.0f;
        float mx0 = ox + 14.0f * scale_x;
        float mx1 = ox + (dw - 14.0f) * scale_x;
        float my0 = is_pause_screen ? (16.0f * scale_y) : (26.0f * scale_y);
        float my1 = is_pause_screen ? (228.0f * scale_y) : (204.0f * scale_y);
        draw_panel_9slice(mx0, my0, mx1, my1, 18.0f * u_m, 224, 244, 232, 238);
        draw_scanlines(mx0 + 20.0f * u_m, my0 + 18.0f * u_m,
                       mx1 - 20.0f * u_m, my1 - 18.0f * u_m, 3.0f * u_m, 22);
        /* Crisp glowing header divider cleanly underneath title (above Ripley portrait on Objectives!) */
        float div_y = is_pause_screen ? (52.0f * scale_y) : (55.5f * scale_y);
        draw_solid_rect(mx0 + 28.0f * u_m, div_y, mx1 - 28.0f * u_m, div_y + 1.5f * u_m,
                        68, 165, 102, 165);
    }

    /* Keep a visible focus even against the brightest menu scenery.
     * Only value rows respond to Left/Right. A submenu uses Select. */
    bool adjust = false;
    if ((settings || layout || is_pause_screen) && T.front.cursor_y > 0) {
        for (int i = 0; i < text_count; i++) {
            const HdTextCmd *c = &T.front.cmds[i];
            if (c->y != T.front.cursor_y || !c->align) continue;
            adjust = c->align == 1;
            float y = (c->y+4.5f)*scale_y;
            float l = ox + 32*scale_x, r = vp_w-l;
            float top = y-5.3f*scale_y, bottom = y+5.3f*scale_y;
            draw_grad_rect_h(l, top, vp_w/2, bottom, 33, 155, 109, 50, 37, 171, 106, 92);
            draw_grad_rect_h(vp_w/2, top, r, bottom, 37, 171, 106, 92, 33, 155, 109, 50);
            draw_solid_rect(l, top, l+3*unit, bottom, 132, 255, 195, 244);
            draw_solid_rect(r-3*unit, top, r, bottom, 132, 255, 195, 244);
            break;
        }
    }

    for (int ci = 0; ci < text_count; ci++) {
        const HdTextCmd *c = &T.front.cmds[ci];
        if (g_hd_text_trace && c->align == 2)
            LOGI("label", "%llu %d %d %d %d %06x %s", (unsigned long long)g_gpu_frame_counter,
                 c->x,c->y,c->align,c->font_id,c->psx_rgb,c->utf8);
        /* PS1 GPU color is 0x00BBGGRR with 0x80 = full 1.0 brightness */
        int pr = (int)(c->psx_rgb & 0xFFu);
        int pg = (int)((c->psx_rgb >> 8) & 0xFFu);
        int pb = (int)((c->psx_rgb >> 16) & 0xFFu);
        uint8_t cr = (uint8_t)(pr * 2 > 255 ? 255 : pr * 2);
        uint8_t cg = (uint8_t)(pg * 2 > 255 ? 255 : pg * 2);
        uint8_t cb = (uint8_t)(pb * 2 > 255 ? 255 : pb * 2);
        /* Avoid completely invisible dark colors if brightness is tiny */
        if (cr == 0 && cg == 0 && cb == 0) continue;

        if (pc && c->align == 2 && c->y >= 179) {
            if (is_pause_screen && menu_label(c, 320)) continue;
            if (menu_label(c, 130) || menu_label(c, 131) || menu_label(c, 132)) {
                actions |= strstr(c->utf8, "{BTN_ACCEPT}") != NULL;
                go_back |= strstr(c->utf8, "{BTN_BACK}") != NULL;
                continue;
            }
        }
        /* The guest emits no glyph at volume zero. Use the label as the
         * row anchor and look up its adjacent 0x1B string, even if absent. */
        if ((settings || is_pause_screen) && c->align == 1 &&
            (menu_label(c,119) || menu_label(c,120) || menu_label(c,141) || menu_label(c,142) ||
             menu_label(c,143) || menu_label(c,144) || menu_label(c,149) || menu_label(c,150))) {
            int value = 0;
            for (int k = 0; k < text_count; k++) {
                const HdTextCmd *ticks = &T.front.cmds[k];
                if (ticks->y == c->y && ticks->x == 240)
                    value = (int)strspn(ticks->utf8, "\x1b");
            }
            menu_meter(ox + 240*scale_x, (c->y + 4.5f)*scale_y, unit, SDL_min(value,8), cr < 96);
        }
        if ((settings || is_pause_screen) && c->x == 240 && c->utf8[0] == '\x1b') continue;
        if (settings && c->align == 0 && (menu_label(c, 107) || menu_label(c, 108))) {
            float x = ox + (c->x == 240 ? 240 : 287)*scale_x;
            float y = (c->y + 4.5f)*scale_y, w = 43*scale_x;
            bool on = cr > 100;
            draw_solid_rect(x, y-13*unit, x+w, y+13*unit, 7, on ? 56 : 23, on ? 42 : 22, 216);
            if (on) draw_solid_rect(x, y+12*unit, x+w, y+14*unit, 95, 233, 167, 224);
            float h = 25*unit;
            float tw = measure_ui_string_w(c->utf8, 1, h);
            if (tw > w - 8*unit) h *= (w - 8*unit)/tw;
            draw_ui_string_mid(c->utf8, 1, h, x+w/2, y, 2, on ? 165 : 129, on ? 255 : 153, on ? 209 : 146, 255);
            continue;
        }
        TextAnimSlot *aslot = text_anim_find(c->x, c->y, c->font_id);

        LocSegment segs[64];
        size_t nseg = loc_tokenize(T.loc, c->utf8, segs, 64);
        int fi = choose_font_index(c->utf8, c->font_id);
        const BakedFont *bf = &T.fonts[fi];
        float vpx = virtual_font_px(c->font_id);
        if ((settings || is_pause_screen) && c->y > 56 && !c->font_id) vpx = 11.0f;
        float px_h = vpx * scale_y;
        float glyph_scale = (bf->px_height > 0.0f) ? (px_h / bf->px_height) : 1.0f;
        float line_h = virtual_line_height(c->font_id) * scale_y;
        float shadow_off = fmaxf(1.0f, scale_y * 0.55f);

        int line_start = 0;
        int line_idx = 0;
        int anim_char_idx = 0;
        for (int s = 0; s <= (int)nseg; s++) {
            if (s < (int)nseg && segs[s].kind != LOC_SEG_NEWLINE) continue;

            float line_w_virt = measure_line_virtual(segs, line_start, s, fi, vpx);
            float line_w_px = line_w_virt * scale_y; /* preserve 1:1 glyph aspect */
            float anchor_x = ox + (float)c->x * scale_x;
            if (c->align == 2 && c->x == 192 && (is_pause_screen || settings || layout))
                anchor_x = vp_w * 0.5f;
            float cur_x = anchor_x;
            if (c->align == 2) cur_x = anchor_x - line_w_px * 0.5f;
            else if (c->align == 1) cur_x = anchor_x - line_w_px;

            float top_y = ((float)c->y + (c->font_id == 0 ? -2.4f : 0.0f)) * scale_y + (float)line_idx * line_h;
            float base_y = top_y + bf->ascent * glyph_scale;

            for (int k = line_start; k < s; k++) {
                if (segs[k].kind == LOC_SEG_TEXT && segs[k].text) {
                    const char *p = segs[k].text;
                    const char *pe = segs[k].text + segs[k].len;
                    while (p < pe) {
                        uint32_t cp = utf8_next(&p);
                        if (cp < 0x20) continue;
                        int ci_idx = anim_char_idx++;
                        const BakedGlyph *g = find_glyph(bf, cp);
                        if (!g) continue;
                        float rev_a = 1.0f, flash = 0.0f;
                        if (aslot && ci_idx < aslot->cp_count) {
                            int32_t dt_vb = (int32_t)(now_vb - aslot->born_vb[ci_idx]);
                            if (dt_vb < 0) dt_vb = 0;
                            rev_a = fminf(1.0f, 0.38f + (float)dt_vb * 0.22f);
                            float f0 = fmaxf(0.0f, 1.0f - (float)dt_vb / 14.0f);
                            flash = f0 * f0; /* smooth phosphor-emerald/white color settle */
                        }
                        if (g->w > 0.0f && g->h > 0.0f) {
                            float gx0 = cur_x + g->xoff * glyph_scale;
                            float gy0 = base_y + g->yoff * glyph_scale;
                            float gx1 = gx0 + g->w * glyph_scale;
                            float gy1 = gy0 + g->h * glyph_scale;
                            uint8_t ga = (uint8_t)(255.0f * rev_a);
                            uint8_t rr = (uint8_t)((float)cr + (215.0f - (float)cr) * flash);
                            uint8_t gg = (uint8_t)((float)cg + (255.0f - (float)cg) * flash);
                            uint8_t bb = (uint8_t)((float)cb + (232.0f - (float)cb) * flash);
                            /* Crisp drop shadow */
                            push_quad(HD_TEX_FONT, gx0 + shadow_off, gy0 + shadow_off,
                                      gx1 + shadow_off, gy1 + shadow_off,
                                      g->u0, g->v0, g->u1, g->v1, 0, 0, 0, (uint8_t)(210.0f * rev_a));
                            /* Soft emerald phosphor halo during character birth transition */
                            if (flash > 0.10f) {
                                float pad = fmaxf(1.0f, px_h * 0.06f);
                                push_quad(HD_TEX_FONT, gx0 - pad, gy0 - pad, gx1 + pad, gy1 + pad,
                                          g->u0, g->v0, g->u1, g->v1,
                                          86, 255, 148, (uint8_t)(125.0f * flash * rev_a));
                            }
                            /* Main phosphor-crisp glyph */
                            push_quad(HD_TEX_FONT, gx0, gy0, gx1, gy1,
                                      g->u0, g->v0, g->u1, g->v1, rr, gg, bb, ga);
                        }
                        cur_x += g->advance * glyph_scale;
                    }
                } else if (segs[k].kind == LOC_SEG_ICON) {
                    int id = segs[k].icon_id;
                    float mid_y = top_y + px_h * 0.50f;
                    if (id == -2) {
                        int count = 1;
                        while (k+1 < s && segs[k+1].kind == LOC_SEG_ICON && segs[k+1].icon_id == -2) {
                            k++;
                            count++;
                        }
                        menu_meter(cur_x, mid_y, unit, SDL_min(count,8), cr < 96);
                        cur_x += px_h * 0.80f * count;
                    } else if (id == -3 || id == -4) {
                        /* Crisp inline PC keycap badge: [ENTER] (-3) or [G] (-4) */
                        const char *lbl = (id == -3) ? "ENTER" : "G";
                        float bw = (id == -3) ? (px_h * 2.48f) : (px_h * 1.12f);
                        float bh = px_h * 0.98f;
                        float bx0 = cur_x + px_h * 0.14f;
                        float by0 = mid_y - bh * 0.5f;
                        float bdr = fmaxf(1.3f, scale_y * 0.45f);
                        draw_solid_rect(bx0, by0, bx0 + bw, by0 + bh, 7, 20, 14, 242);
                        draw_rect_border(bx0, by0, bx0 + bw, by0 + bh, bdr, 82, 238, 138, 245);
                        draw_ui_string_mid(lbl, 2, px_h * 0.58f, bx0 + bw * 0.5f, mid_y, 2,
                                           232, 255, 240, 255);
                        cur_x += bw + px_h * 0.30f;
                    } else if (T.icon_tex && id >= 0 && id < UI_ICON_COUNT) {
                        const UiIconRect *ir = &g_ui_icon_rects[id];
                        float ih = px_h * 1.24f;
                        float iw = ih * ((float)ir->w / (float)(ir->h > 0 ? ir->h : 1));
                        float ix0 = cur_x + px_h * 0.14f;
                        float iy0 = mid_y - ih * 0.5f;
                        push_quad(HD_TEX_ICON, ix0, iy0, ix0 + iw, iy0 + ih,
                                  ir->u0, ir->v0, ir->u1, ir->v1, 255, 255, 255, 255);
                        cur_x += iw + px_h * 0.28f;
                    }
                }
            }
            line_start = s + 1;
            line_idx++;
        }
    }

    if (pc && (actions || go_back || is_pause_screen)) {
        menu_footer(vp_w/2, (is_pause_screen ? 195 : 209)*scale_y, unit, safe_w*0.88f,
                    adjust, actions && !adjust, go_back, is_pause_screen);
    }
    if (is_pause_screen) {
        float u_p = vp_h / 720.0f;
        char hint[128];
        snprintf(hint, sizeof hint, "F2  —  %s", menu_copy("SETTINGS", "Settings"));
        draw_ui_string_mid(hint, 1, 13.0f * u_p, vp_w - 36.0f * u_p, vp_h - 26.0f * u_p, 1,
                           136, 214, 162, 225);
    }

    emit_stage4_hud(vp_w, vp_h, dw, dh);

    upload_text(dev, cmd);
    return T.nverts && T.nbatches;
}

void hd_text_draw(SDL_GPURenderPass *rp, SDL_GPUCommandBuffer *cmd,
                  float vp_w, float vp_h, bool is_offscreen) {
    if (T.nverts == 0 || T.nbatches == 0) return;
    SDL_GPUGraphicsPipeline *pipe = is_offscreen ? T.pipe_off : T.pipe_win;
    if (!pipe) return;
    SDL_BindGPUGraphicsPipeline(rp, pipe);
    SDL_GPUBufferBinding vb = {T.vbuf, 0};
    SDL_BindGPUVertexBuffers(rp, 0, &vb, 1);
    float vuni[4] = {vp_w, vp_h, 0.0f, 0.0f};
    SDL_PushGPUVertexUniformData(cmd, 0, vuni, sizeof vuni);
    for (uint32_t i = 0; i < T.nbatches; i++) {
        SDL_GPUTexture *tex = T.font_tex;
        switch (T.batches[i].tex_id) {
            case HD_TEX_ICON:    if (T.icon_tex)    tex = T.icon_tex;    break;
            case HD_TEX_PANEL:   if (T.panel_tex)   tex = T.panel_tex;   break;
            case HD_TEX_WHEEL:   if (T.wheel_tex)   tex = T.wheel_tex;   break;
            case HD_TEX_WEAPONS: if (T.weapons_tex) tex = T.weapons_tex; break;
            case HD_TEX_LOGO:    if (T.logo_tex)    tex = T.logo_tex;    break;
            case HD_TEX_TRACKER: if (T.tracker_tex) tex = T.tracker_tex; break;
            case HD_TEX_SCREEN:
                if (T.active_screen != HD_SCR_NONE && T.screen_tex[T.active_screen])
                    tex = T.screen_tex[T.active_screen];
                break;
            default: break;
        }
        SDL_GPUTextureSamplerBinding ts = {tex, T.sampler};
        SDL_BindGPUFragmentSamplers(rp, 0, &ts, 1);
        SDL_DrawGPUPrimitives(rp, T.batches[i].count, 1, T.batches[i].first, 0);
    }
}
