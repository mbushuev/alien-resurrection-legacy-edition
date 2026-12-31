/*
 * Start-up launcher (Dear ImGui, SDL GPU backend).
 *
 * Host menu over the bundled launcher artwork, plus Settings and Controls pages styled after the
 * game's own option screens: "OFF  ON" toggles, left/right choices and
 * segmented sliders. Works with mouse, keyboard and controller.
 *
 * The same pages also form the in-game overlay (F2 / Select+Start): a pause
 * menu drawn over the frozen game image with the game renderer's GPU
 * device, where settings apply while playing.
 */
#include "launcher.h"
#include "save_slots.h"

#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "../../third_party/imgui/imgui.h"
#include "../../third_party/imgui/imgui_internal.h"
#include "../../third_party/imgui/backends/imgui_impl_sdl3.h"
#include "../../third_party/imgui/backends/imgui_impl_sdlgpu3.h"
#include "../render/render.h"
#include "discinfo.h"
#include "graphics_runner.h"
#include "../runtime/region.h"
#include "launcher_ru.h"
#include "../runtime/loc_engine.h"

extern "C" int png_write_rgb(const char *path, const uint8_t *rgb, int w, int h);
extern "C" void disc_close(void);

namespace {

/* ---- palette (the game's front end: grey text, green glow) ---- */
const ImU32 C_BG = IM_COL32(6, 8, 8, 255);
const ImU32 C_TEXT = IM_COL32(205, 214, 208, 255);
const ImU32 C_DIM = IM_COL32(110, 122, 115, 255);
const ImU32 C_FAINT = IM_COL32(62, 70, 66, 255);
const ImU32 C_HOT = IM_COL32(236, 255, 240, 255);
const ImU32 C_ACCENT = IM_COL32(104, 230, 120, 255);
const ImU32 C_WARN = IM_COL32(232, 176, 70, 255);
const ImU32 C_PANEL = IM_COL32(4, 7, 6, 222);

enum Page { PAGE_MAIN, PAGE_MODES, PAGE_SLOTS, PAGE_SETTINGS, PAGE_CONTROLS, PAGE_TUNE, PAGE_QUIT };

/* Keyboard/controller navigation of the Settings and Controls pages: the
 * items registered last frame form rows (and columns in the bindings
 * table); Up/Down move between rows, Left/Right between columns or change
 * the value of a single-item row. */
struct NavItem {
    int row, col;
    bool disabled;
};

struct Capture {
    int action = -1;
    int column = 0;     /* 0,1 = keyboard slots, 2 = controller */
    Uint64 started = 0;
};

struct Launcher {
    SDL_Window *win = nullptr;
    SDL_GPUDevice *dev = nullptr;
    Settings *cfg = nullptr, *saved = nullptr;
    const char *path = nullptr;
    bool dirty = false;

    ImFont *f_title = nullptr, *f_label = nullptr, *f_body = nullptr;
    float U = 1.0f;     /* UI unit: window height / 720 */
    ImVec2 S;           /* window size (points) */

    Page page = PAGE_MAIN;
    int menu_sel = 0, mode_sel = 0;
    bool first_run = false, offer_after_disc = false;
    int slot = 0, preview_slot = -1;
    bool loading = false, previous = false, confirm = false, refresh_preview = false;
    std::vector<SlotInfo> slots;
    SDL_GPUTexture *preview = nullptr;
    const char *desc = nullptr;

    std::vector<NavItem> nav_items, nav_prev;
    int nav_sel = 0, nav_row = 0;
    bool nav_kb = false, nav_scroll = false;
    bool in_accept = false, in_left = false, in_right = false;

    /* disc */
    DiscStatus disc = DISC_NONE;
    char disc_msg[256] = "";
    SDL_GPUTexture *art = nullptr;
    int art_w = 0, art_h = 0;
    std::mutex pick_mu;
    std::string picked;
    bool pick_ready = false, pick_open = false;

    Capture cap;
    int result = -1;    /* 1 = start, 0 = quit */

    /* --launcher-shot: render a page offscreen to a PNG, then quit */
    const char *shot_path = nullptr;
    int shot_frames = 0;
    bool auto_start = false;  /* --launcher-page start: press START GAME */
    std::vector<SDL_Scancode> script;  /* --launcher-keys: synthetic key presses */
    size_t script_pos = 0;
    int script_tick = 0;

    /* in-game overlay */
    bool calibrating = false;
    int colour_row = 0;
    bool ingame = false;
    bool imgui_ready = false;   /* the overlay's ImGui context exists */
    OverlayInfo info = {};
    int overlay_result = OVERLAY_OPEN;
    int quit_sel = 0;
    /* controller buttons held when the overlay opened (e.g. Select+Start)
     * are ignored until every button has been released */
    bool pad_blocked = false;
    const char *tag = nullptr;  /* note drawn at the right of the next row */
    bool tag_warn = false;
};

Launcher L;

/* ---- settings persistence: every edit goes to both copies ---- */
template <class T> void mark(T *field) {
    size_t off = (size_t)((char *)field - (char *)L.cfg);
    memcpy((char *)L.saved + off, field, sizeof(T));
    L.dirty = true;
}

void save_if_dirty() {
    if (!L.dirty || (L.first_run && L.page == PAGE_MODES))
        return;
    if (!settings_save(L.saved, L.path))
        SDL_Log("launcher: cannot write %s", L.path);
    L.dirty = false;
}

/* ---- GPU helpers ---- */
SDL_GPUTexture *upload_rgba(const uint8_t *px, int w, int h) {
    SDL_GPUTextureCreateInfo ti = {};
    ti.type = SDL_GPU_TEXTURETYPE_2D;
    ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ti.width = (Uint32)w;
    ti.height = (Uint32)h;
    ti.layer_count_or_depth = 1;
    ti.num_levels = 1;
    SDL_GPUTexture *t = SDL_CreateGPUTexture(L.dev, &ti);
    if (!t)
        return nullptr;
    SDL_GPUTransferBufferCreateInfo bi = {};
    bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    bi.size = (Uint32)(w * h * 4);
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(L.dev, &bi);
    void *dst = tb ? SDL_MapGPUTransferBuffer(L.dev, tb, false) : nullptr;
    if (!dst) {
        if (tb) SDL_ReleaseGPUTransferBuffer(L.dev, tb);
        SDL_ReleaseGPUTexture(L.dev, t);
        return nullptr;
    }
    memcpy(dst, px, (size_t)w * (size_t)h * 4);
    SDL_UnmapGPUTransferBuffer(L.dev, tb);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(L.dev);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureTransferInfo src = {};
    src.transfer_buffer = tb;
    SDL_GPUTextureRegion reg = {};
    reg.texture = t;
    reg.w = (Uint32)w;
    reg.h = (Uint32)h;
    reg.d = 1;
    SDL_UploadToGPUTexture(cp, &src, &reg, false);
    SDL_EndGPUCopyPass(cp);
    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(L.dev, tb);
    return t;
}

void load_art() {
    const char *base = SDL_GetBasePath();
    std::string path = std::string(base ? base : "") + "textures/launcher_art.png";
    SDL_Surface *png = SDL_LoadPNG(path.c_str());
    if (!png) {
        SDL_Log("launcher: %s: %s", path.c_str(), SDL_GetError());
        return;
    }
    SDL_Surface *rgba = SDL_ConvertSurface(png, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(png);
    if (!rgba)
        return;
    L.art = upload_rgba((const uint8_t *)rgba->pixels, rgba->w, rgba->h);
    L.art_w = rgba->w, L.art_h = rgba->h;
    SDL_DestroySurface(rgba);
}

/* Only translate display strings. ImGui IDs and saved values stay stable. */
/* Reload at a frame boundary. ImGui and the file dialog may still
 * reference the strings for the current frame when a language changes. */
struct HostLanguage {
    LocEngine *loc = nullptr;
    std::string lang;
    ~HostLanguage() { loc_destroy(loc); }
    void update(const char *code) {
        if (!code || lang == code || L.pick_open) return;
        lang = code;
        loc_destroy(loc);
        loc = nullptr;
        const char *base = SDL_GetBasePath();
        if (!base || lang.size() != 2 || lang.find_first_not_of("abcdefghijklmnopqrstuvwxyz") != std::string::npos) return;
        // A carried-over game translation may contain an older host menu.
        for (auto sub : {"localization/host_ui/", "localization/locales/"}) {
            std::string path = std::string(base) + sub + lang + ".json";
            size_t bytes = 0;
            char *data = (char *)SDL_LoadFile(path.c_str(), &bytes);
            if (!data) continue;
            LocEngine *next = loc_create();
            bool ok = next && loc_load_memory(next, data, bytes) &&
                      loc_ui_count(next) >= 300;
            SDL_free(data);
            if (ok) { loc = next; break; }
            loc_destroy(next);
        }
    }
};
static HostLanguage host;
static const char *tr(const char *text) {
    if (!text) return nullptr;
    if (host.loc) {
        const char *value = loc_ui(host.loc, text);
        if (value == text && host.lang == "ru") return launcher_ru(text);
        // Translation files are editable. A string used as a format may
        // change its prose, but never its argument list or width.
        const char *a = text, *b = value;
        for (;;) {
            a = strchr(a, '%'); b = strchr(b, '%');
            if (!a || !b) return a == b ? value : text;
            // A literal percentage in help text may move next to punctuation.
            if (a > text && a[-1] >= '0' && a[-1] <= '9' && a[1] == ' ' &&
                (b[1] == ' ' || b[1] == '.' || b[1] == ',' || !b[1])) {
                ++a; ++b;
                continue;
            }
            size_t n = strspn(a+1, "0123456789.") + 1;
            if (strncmp(a, b, n+1)) return text;
            if (!a[n]) return value;
            a += n+1; b += n+1;
        }
    }
    return host.lang == "ru" ? launcher_ru(text) : text;
}

static const char *state_error(const char *reason) {
    if (!reason) return tr("Error");
    if (!strncmp(reason, "made with version ", 18)) return tr("Different game version");
    return tr(reason);
}

/* ---- disc ---- */
void check_disc() {
    char cue[1024] = "";
    L.disc = disc_check(L.cfg->disc, cue, sizeof cue, L.disc_msg, sizeof L.disc_msg);
    if (L.disc != DISC_OK)
        return;
    if (strcmp(cue, L.cfg->disc) || strcmp(cue, L.saved->disc)) {
        snprintf(L.cfg->disc, sizeof L.cfg->disc, "%s", cue);
        mark(&L.cfg->disc);
    }
    disc_close();
}

void SDLCALL on_pick(void *, const char *const *files, int) {
    std::lock_guard<std::mutex> lk(L.pick_mu);
    L.pick_open = false;
    if (files && files[0]) {
        L.picked = files[0];
        L.pick_ready = true;
    }
}

void open_disc_dialog() {
    if (L.pick_open)
        return;
    static SDL_DialogFileFilter filters[2];
    filters[0] = {tr("PlayStation disc image (.cue, .bin)"), "cue;bin"};
    filters[1] = {tr("All files"), "*"};
    std::string dir;
    const char *slash = path_last_sep(L.cfg->disc);
    if (slash)
        dir.assign(L.cfg->disc, (size_t)(slash - L.cfg->disc));
    L.pick_open = true;
    SDL_ShowOpenFileDialog(on_pick, nullptr, L.win, filters, 2,
                           dir.empty() ? nullptr : dir.c_str(), false);
}

void poll_picked() {
    std::string p;
    {
        std::lock_guard<std::mutex> lk(L.pick_mu);
        if (!L.pick_ready)
            return;
        p = L.picked;
        L.pick_ready = false;
    }
    snprintf(L.cfg->disc, sizeof L.cfg->disc, "%s", p.c_str());
    mark(&L.cfg->disc);
    check_disc();
    save_if_dirty();
}

/* ---- drawing helpers ---- */
ImVec2 text_size(ImFont *f, float size, const char *s) {
    return f->CalcTextSizeA(size, FLT_MAX, 0.0f, s);
}

/* letter-spaced text centred on cx */
void text_spaced(ImDrawList *dl, ImFont *f, float size, float cx, float y, ImU32 col,
                 const char *s, float spacing) {
    if (!s || !*s) return;
    auto width = [&](const char *a, const char *b) {
        return f->CalcTextSizeA(size, FLT_MAX, 0.0f, a, b).x;
    };
    float total = text_size(f, size, s).x + spacing * (float)(SDL_utf8strlen(s) - 1);
    float x = cx - total * 0.5f;
    for (const char *p = s; *p; ) {
        const char *end = p+1;
        while ((*end & 0xc0) == 0x80) ++end;
        dl->AddText(f, size, ImVec2(x, y), col, p, end);
        x += width(p, end) + spacing;
        p = end;
    }
}

/* horizontal glow bar (the game's selection highlight) */
void glow_bar(ImDrawList *dl, float cx, float y, float half_w, float h, ImU32 col, float alpha) {
    ImU32 c = (col & 0x00FFFFFF) | ((ImU32)(alpha * 255.0f) << 24);
    ImU32 z = col & 0x00FFFFFF;
    dl->AddRectFilledMultiColor(ImVec2(cx - half_w, y), ImVec2(cx, y + h), z, c, c, z);
    dl->AddRectFilledMultiColor(ImVec2(cx, y), ImVec2(cx + half_w, y + h), c, z, z, c);
}

void header(ImDrawList *dl, const char *title, float cx, float y) {
    float s = 30 * L.U;
    glow_bar(dl, cx, y + s * 0.30f, 170 * L.U, s * 0.42f, C_ACCENT, 0.55f);
    glow_bar(dl, cx, y + s * 0.47f, 240 * L.U, 1.5f * L.U, C_ACCENT, 0.9f);
    text_spaced(dl, L.f_title, s, cx, y, C_HOT, title, 3 * L.U);
}

enum { M_START, M_DISC, M_MODE, M_SETTINGS, M_CONTROLS, M_ABOUT,
       M_AURIGA, M_QUIT, M_COUNT };
constexpr float main_item_size = 25;
float main_top() {
    float step = main_item_size * L.U * 1.38f;
    return fminf(L.S.y * 0.61f, L.S.y * 0.90f - step * M_COUNT);
}

// Thin, wide lettering drawn in the artwork's coordinate system.
// Kept out of the menu row layout and its selectable glow bars.
void edition_mark(ImDrawList *dl, float cx, float bottom, float u) {
    const ImU32 ink = IM_COL32(172, 218, 189, 255);
    const ImU32 edge = IM_COL32(123, 188, 145, 160), clear = edge & 0xffffff;
    const float weight = fmaxf(1.0f, 1.8f*u);
    auto p = [&](float x, float y) { return ImVec2(cx+x*u, bottom+(y-21)*u); };
    dl->AddRectFilledMultiColor(p(-300,-.5f), p(-136,.5f), clear, edge, edge, clear);
    dl->AddRectFilledMultiColor(p(136,-.5f), p(300,.5f), edge, clear, clear, edge);
    for (int i=0;i<6;i++) {
        const char letter = "REBORN"[i];
        const float left = (i-2.5f)*42-10;
        auto at = [&](float x,float y) { return p(left+x, y-7); };
        if (letter=='O') {
            dl->AddRect(at(0,0),at(20,14),ink,5*u,weight);
        } else if (letter=='N') {
            dl->PathLineTo(at(0,14)); dl->PathLineTo(at(0,0));
            dl->PathLineTo(at(20,14)); dl->PathLineTo(at(20,0));
            dl->PathStroke(ink,weight);
        } else if (letter=='E') {
            dl->PathLineTo(at(20,14)); dl->PathLineTo(at(0,14));
            dl->PathLineTo(at(0,0)); dl->PathLineTo(at(20,0));
            dl->PathStroke(ink,weight);
            dl->AddLine(at(0,7),at(16,7),ink,weight);
        } else {
            dl->PathLineTo(at(0,14)); dl->PathLineTo(at(0,0));
            dl->PathLineTo(at(16,0));
            dl->PathBezierCubicCurveTo(at(21,0),at(21,7),at(16,7));
            dl->PathLineTo(at(0,7));
            dl->PathStroke(ink,weight);
            if (letter=='R') dl->AddLine(at(11,7),at(20,14),ink,weight);
            else {
                dl->PathLineTo(at(16,7));
                dl->PathBezierCubicCurveTo(at(21,7),at(21,14),at(16,14));
                dl->PathLineTo(at(0,14));
                dl->PathStroke(ink,weight);
            }
        }
    }
}

void background(ImDrawList *dl) {
    const ImVec2 S = L.S;
    dl->AddRectFilled(ImVec2(0, 0), S, C_BG);
    if (!L.art)
        return;
    /* The art is the top of a 16:9 picture and its edges are the background colour.
     * It covers the window, but always shows the logo, which is under 80% of its width. */
    float full_h = L.art_w * 9.0f / 16.0f;
    float sc = fminf(fmaxf(S.x / L.art_w, S.y / full_h), S.x / (0.8f * L.art_w));
    // The title is part of the artwork. Anchor its lower edge above
    // REBORN, using exactly the same row budget as keyboard navigation.
    // Keep about one text line of breathing room between the mark and Start.
    float bottom = main_top() - 15.0f * L.U;
    if (L.page == PAGE_MAIN) {
        // Lettering starts 45% down the crop. Preserve it on ultrawide.
        sc = fminf(sc, (bottom - 24.0f * L.U) / (0.58f * L.art_h));
    }
    float w = L.art_w * sc, h = L.art_h * sc;
    ImVec2 p0((S.x - w) * 0.5f, (S.y - full_h * sc) * 0.5f);
    if (L.page == PAGE_MAIN) p0.y = bottom - h;
    dl->AddImage(ImTextureRef((ImTextureID)(intptr_t)L.art), p0, ImVec2(p0.x + w, p0.y + h));
    if (L.page == PAGE_MAIN)
        edition_mark(dl, S.x * 0.5f, bottom, w / 1280.0f);
}

/* ---- main menu ---- */
/* Key press for navigation; controller buttons are ignored while blocked. */
bool pressed(ImGuiKey k, bool repeat = true) {
    if (L.pad_blocked && ImGui::IsGamepadKey(k))
        return false;
    return ImGui::IsKeyPressed(k, repeat);
}

bool nav_up() {
    return pressed(ImGuiKey_UpArrow) || pressed(ImGuiKey_GamepadDpadUp) ||
           pressed(ImGuiKey_GamepadLStickUp);
}
bool nav_down() {
    return pressed(ImGuiKey_DownArrow) || pressed(ImGuiKey_GamepadDpadDown) ||
           pressed(ImGuiKey_GamepadLStickDown);
}
bool nav_accept() {
    return pressed(ImGuiKey_Enter, false) || pressed(ImGuiKey_KeypadEnter, false) ||
           pressed(ImGuiKey_Space, false) || pressed(ImGuiKey_GamepadFaceDown, false);
}
bool nav_back() {
    return pressed(ImGuiKey_Escape, false) || pressed(ImGuiKey_GamepadFaceRight, false);
}

void open_page(Page p) {
    save_if_dirty();
    L.page = p;
    L.nav_sel = 0;
    L.nav_kb = false;
    L.nav_items.clear();
    L.nav_prev.clear();
}

bool key_left() {
    return pressed(ImGuiKey_LeftArrow) || pressed(ImGuiKey_GamepadDpadLeft) ||
           pressed(ImGuiKey_GamepadLStickLeft);
}
bool key_right() {
    return pressed(ImGuiKey_RightArrow) || pressed(ImGuiKey_GamepadDpadRight) ||
           pressed(ImGuiKey_GamepadLStickRight);
}

void nav_begin() {
    L.nav_prev.swap(L.nav_items);
    L.nav_items.clear();
    L.nav_row = 0;
    L.in_left = L.in_right = L.in_accept = false;
    const ImGuiIO &io = ImGui::GetIO();
    if (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)
        L.nav_kb = false;
    if (L.cap.action >= 0)
        return;
    const std::vector<NavItem> &P = L.nav_prev;
    if (P.empty())
        return;
    bool up = nav_up(), down = nav_down(), left = key_left(), right = key_right();
    bool accept = nav_accept();
    if (!(up || down || left || right || accept))
        return;
    L.nav_kb = true;
    int cur = L.nav_sel < (int)P.size() ? L.nav_sel : 0;
    if (P[cur].disabled) {
        for (int i = 0; i < (int)P.size(); i++)
            if (!P[i].disabled) {
                cur = i;
                break;
            }
    }
    auto row_items = [&](int row) {
        int n = 0;
        for (const NavItem &it : P)
            n += it.row == row;
        return n;
    };
    if (up || down) {
        int dir = down ? 1 : -1;
        /* rows are registered in increasing order */
        int best = -1;
        for (int i = cur + dir; i >= 0 && i < (int)P.size(); i += dir) {
            if (P[i].row == P[cur].row || P[i].disabled)
                continue;
            int row = P[i].row, bd = 1 << 30;
            for (int j = 0; j < (int)P.size(); j++)
                if (P[j].row == row && !P[j].disabled && abs(P[j].col - P[cur].col) < bd)
                    bd = abs(P[j].col - P[cur].col), best = j;
            break;
        }
        if (best >= 0) {
            cur = best;
            L.nav_scroll = true;
        }
    } else if ((left || right) && row_items(P[cur].row) > 1) {
        int dir = right ? 1 : -1;
        for (int i = cur + dir; i >= 0 && i < (int)P.size() && P[i].row == P[cur].row; i += dir)
            if (!P[i].disabled) {
                cur = i;
                break;
            }
    } else {
        L.in_left = left;
        L.in_right = right;
    }
    L.in_accept = accept;
    L.nav_sel = cur;
}

/* Register a navigable item; returns its index for this frame. */
int nav_add(int row, int col, bool disabled) {
    L.nav_items.push_back(NavItem{row, col, disabled});
    return (int)L.nav_items.size() - 1;
}

bool nav_is(int idx) { return L.nav_kb && idx == L.nav_sel; }

/* after the item's InvisibleButton: hover tracking and scrolling */
void nav_item_post(int idx, unsigned depth = 0) {
    const ImGuiIO &io = ImGui::GetIO();
    if (ImGui::IsItemHovered() && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0))
        L.nav_sel = idx;
    if (nav_is(idx) && L.nav_scroll) {
        // Leave the active branch and its parent in view on a keyboard move.
        ImGui::SetScrollHereY(0.50f + 0.06f * depth);
        L.nav_scroll = false;
    }
}

/* Vertical menu in the style of the game's front end, starting at y0.
 * Returns the item activated this frame (keyboard, controller or click),
 * or -1. Items flagged in `dim` are drawn faint but can still be chosen. */
int menu(ImDrawList *dl, const char *const *items, int n, int *sel, float y0,
         const bool *dim, float font_size = 34) {
    float size = font_size * L.U, step = size * 1.38f, cx = L.S.x * 0.5f;
    if (nav_up()) *sel = (*sel + n - 1) % n;
    if (nav_down()) *sel = (*sel + 1) % n;
    int activate = nav_accept() ? *sel : -1;

    const ImGuiIO &io = ImGui::GetIO();
    for (int i = 0; i < n; i++) {
        float y = y0 + i * step;
        ImVec2 ts = text_size(L.f_title, size, items[i]);
        float spacing = 4 * L.U, w = ts.x + spacing * (float)SDL_utf8strlen(items[i]);
        ImRect r(ImVec2(cx - w * 0.5f - 30 * L.U, y - 4 * L.U),
                 ImVec2(cx + w * 0.5f + 30 * L.U, y + size));
        if (r.Contains(io.MousePos) && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0))
            *sel = i;
        if (r.Contains(io.MousePos) && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            activate = i;
        bool s = *sel == i;
        bool faint = dim && dim[i];
        if (s) {
            glow_bar(dl, cx, y + size * 0.20f, w * 0.75f + 60 * L.U, size * 0.55f, C_ACCENT, 0.50f);
            glow_bar(dl, cx, y + size * 0.46f, w * 0.85f + 80 * L.U, 1.5f * L.U, C_ACCENT, 0.9f);
        }
        text_spaced(dl, L.f_title, size, cx, y, faint ? C_FAINT : s ? C_HOT : C_TEXT, items[i],
                    spacing);
    }
    return activate;
}

/* The launcher runs before the game loads its localization banks. */


static void label(ImDrawList *dl, float x, float y, float size, ImU32 color, const char *s,
                  float wrap = 0) {
    dl->AddText(L.f_body, size * L.U, ImVec2(x,y), color, s, nullptr, wrap);
}

static bool hot_rect(ImDrawList *dl, ImRect r, bool selected, const char *text, bool enabled = true) {
    bool hover = enabled && r.Contains(ImGui::GetIO().MousePos);
    dl->AddRectFilled(r.Min, r.Max, selected ? C_ACCENT : IM_COL32(19,35,27,255), 3 * L.U);
    dl->AddRect(r.Min, r.Max, hover ? C_HOT : selected ? C_ACCENT : C_FAINT, 3 * L.U);
    float fs = 18 * L.U;
    ImVec2 t = text_size(L.f_label, fs, text);
    dl->AddText(L.f_label, fs, ImVec2(r.GetCenter().x-t.x/2, r.GetCenter().y-fs/2),
                enabled ? selected ? C_BG : C_HOT : C_FAINT, text);
    return hover && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
}

static constexpr const char *tune_target = "AURIGA   /   60 FPS";
static GraphicsRun tuning;
static Page return_page;
static bool back_selected;

static bool tune_available() {
    return L.disc == DISC_OK && g_region == REGION_USA && L.cfg->legacy_60 && L.cfg->pgxp;
}

static void offer_tuning(Page from) {
    tuning = GraphicsRun{};
    back_selected = false;
    return_page = from;
    open_page(PAGE_TUNE);
}

static void draw_tuning(ImDrawList *dl) {
    const float u = L.U, x = (L.S.x - 916*u)/2, y = (L.S.y - 480*u)/2;
    const bool busy = tuning.phase == GraphicsRun::Busy;
    const bool done = tuning.phase == GraphicsRun::Done;
    const bool failed = tuning.phase == GraphicsRun::Error;
    const GraphicsResult &r = tuning.search.choice;
    const bool passed = done && graphics_fits(r);
    const ImU32 accent = failed || (done && !passed) ? C_WARN : C_ACCENT;
    auto line = [&](float offset,float fs,ImU32 colour,const char *text) {
        label(dl,x+32*u,y+offset*u,fs,colour,text,850*u);
    };
    dl->AddRectFilled({x,y},{x+916*u,y+480*u},IM_COL32(6,15,12,250),6*u);
    dl->AddRect({x,y},{x+916*u,y+480*u},C_FAINT,6*u);
    dl->AddLine({x+32*u,y+80*u},{x+884*u,y+80*u},C_FAINT);
    line(26,30,C_HOT,tr("Auto-tune graphics"));
    label(dl,x+700*u,y+35*u,18,accent,tune_target);
    if (busy || done) {
        int index = busy ? graphics_next(&tuning.search) : r.tier;
        const GraphicsTier &t = graphics_tiers[index];
        char title[192], screen[256], quality[224], lights[192], timing[160];
        if (busy) {
            const char *stage = tuning.scene < 0 ? tr("Loading") :
                                tuning.scene == 0 ? tr("Pursuit") : tr("Explosion");
            snprintf(title,sizeof title,tr("Test %d   /   %s"),tuning.trials,stage);
        } else {
            SDL_strlcpy(title,passed ? tr("Recommended settings") : tr("60 FPS target missed"),sizeof title);
        }
        line(103,25,accent,title);
        snprintf(screen,sizeof screen,"%d x %d   /   %s%s%s",tuning.width,tuning.height,
                 tuning.wide ? "HDR" : "SDR",tuning.device.empty() ? "" : "   /   ",tuning.device.c_str());
        const int msaa = busy ? t.msaa : r.msaa;
        snprintf(quality,sizeof quality,"%s %dx     MSAA %s     %s     AF %dx",tr("Internal resolution"),t.scale,
                 msaa == 4 ? "4x" : msaa == 2 ? "2x" : tr("Off"),
                 t.filter == TEX_MMPX4 ? "MMPX 4x" : t.filter == TEX_MMPX2 ? "MMPX 2x" : tr("Bilinear"),t.af);
        snprintf(lights,sizeof lights,"%s%s   /   %s",t.pt ? "Path Tracing" : t.rt ? "Ray Tracing" : tr("Dynamic lighting"),
            done && t.pt ? (r.hardware ? " (Ray Query)" : " (Software)") : "",
            tr(t.traced_shadows ? "Traced shadows" : "Shadow Maps"));
        float screen_width = text_size(L.f_body,20*u,screen).x;
        line(154,screen_width > 846*u ? 20*846*u/screen_width : 20,C_TEXT,screen);
        float quality_width = text_size(L.f_body,23*u,quality).x;
        line(190,quality_width > 846*u ? 23*846*u/quality_width : 23,C_HOT,quality);
        line(222,20,C_TEXT,lights);
        const RebornEffects fx = graphics_effects(index);
        auto setting = [](bool enabled) { return enabled ? "+" : "-"; };
        auto details = [&](float offset, const char *text) {
            const float width = text_size(L.f_body,18*u,text).x;
            line(offset,width > 846*u ? 18*846*u/width : 18,C_TEXT,text);
        };
        char effects[512];
        snprintf(effects,sizeof effects,"%s %s   /   %s %s   /   %s %s",
                 tr("Volumetric lighting"),tr(fx.volumetric_lighting == 2 ? "High" :
                     fx.volumetric_lighting == 1 ? "Low" : "Off"),
                 setting(fx.volumetric_fog),tr("Volumetric fog"),
                 setting(fx.particle_lighting),tr("Particle lighting"));
        details(250,effects);
        snprintf(effects,sizeof effects,"%s %s   /   %s %s   /   %s %s   /   %s %s",
                 setting(fx.contact_shadows),tr("Contact shadows"),
                 setting(fx.water_effects),tr("Water effects"),
                 setting(fx.enhanced_materials),tr("Enhanced materials"),
                 setting(fx.recessed_grilles),tr("Lights behind grilles"));
        details(275,effects);
        if (busy) {
            float end = tuning.fraction;
            dl->AddRectFilled({x+32*u,y+313*u},{x+884*u,y+319*u},C_FAINT);
            if (end>0) dl->AddRectFilled({x+32*u,y+313*u},{x+(32+852*end)*u,y+319*u},C_ACCENT);
            line(344,19,C_TEXT,tr("Testing the current settings. Leave other games closed until the test finishes."));
        } else {
            snprintf(timing,sizeof timing,tr("Slower scene   /   %.1f ms per frame   /   p95 %.1f ms"),
                     r.mean_us/1000.0,r.p95_us/1000.0);
            line(309,20,C_HOT,timing);
            line(344,19,C_TEXT,passed ? tr("Apply to save a custom profile. You can adjust graphics later in F2.") :
                 tr("Even the lowest preset missed the target. You can try it or keep your settings."));
        }
    } else if (failed) {
        line(121,24,C_WARN,tr("The test could not finish. Your settings are unchanged."));
        line(192,21,C_TEXT,tr("Check the disc and graphics driver, then retry."));
    } else {
        line(117,25,C_ACCENT,tr("Find the best quality for 60 FPS"));
        line(180,22,C_HOT,tr("AURIGA runs the pursuit and explosion in the background at your display resolution. Allow a few minutes."));
        line(272,20,C_TEXT,tr("Compare resolution, MSAA, textures, lighting, reflections and shadows. The result is saved only if you apply it."));
    }

    if (!busy && (nav_up() || nav_down() || key_left() || key_right())) back_selected = !back_selected;
    bool cancel = hot_rect(dl,{{x+32*u,y+401*u},{x+333*u,y+450*u}},
                           !busy && back_selected,busy ? tr("Stop test") : tr("BACK"));
    bool action = !busy && hot_rect(dl,{{x+490*u,y+401*u},{x+884*u,y+450*u}},
                         !back_selected,done ? tr("Apply settings") : tr("Start test"));
    if (cancel || nav_back() || (!busy && nav_accept() && back_selected)) {
        tuning.stop();
        open_page(return_page);
    } else if (action || (!busy && nav_accept())) {
        if (done) {
            graphics_apply(L.cfg,r.tier,r.msaa);
            graphics_apply(L.saved,r.tier,r.msaa);
            L.dirty = true;
            open_page(return_page);
        } else {
            tuning = GraphicsRun{};
            back_selected = false;
            tuning.begin(L.win,*L.cfg,L.path);
        }
    }
}

void draw_modes(ImDrawList *dl) {
    const float u = L.U, x = (L.S.x - 960*u)/2, y = (L.S.y - 530*u)/2;
    const int current = settings_profile(L.cfg);
    header(dl, tr("CHOOSE HOW TO PLAY"), L.S.x/2, y);
    const char *tip = L.first_run ? tr("Choose a starting point. You can switch later in Play mode.")
        : current == PRESET_CUSTOM ? tr("Custom settings are active. Back keeps them. Choosing a mode replaces them.")
        : tr("Changing mode keeps your disc, language, bindings and saves.");
    label(dl, x, y+64*u, 20, C_HOT, tip);
    if (L.first_run && nav_back()) { L.result = 0; return; }
    if (key_left() || key_right() || nav_down() || nav_up()) L.mode_sel ^= 1;
    int chosen = nav_accept() ? L.mode_sel : -1;
    for (int i = 0; i < 2; ++i) {
        const float left = x + 492*i*u;
        ImRect card({left,y+112*u}, {left+468*u,y+409*u});
        const ImGuiIO &io = ImGui::GetIO();
        if (card.Contains(io.MousePos)) {
            if (io.MouseDelta.x || io.MouseDelta.y) L.mode_sel = i;
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) chosen = i;
        }
        bool active = i == L.mode_sel;
        dl->AddRectFilled(card.Min, card.Max, IM_COL32(6,15,12,249), 5*u);
        dl->AddRect(card.Min, card.Max, active ? C_ACCENT : C_FAINT, 5*u, 0, active ? 2*u : u);
        float tx = left+24*u;
        label(dl, tx, y+135*u, 16, i ? C_TEXT : C_ACCENT, i ? tr("ORIGINAL PRESENTATION") : tr("RECOMMENDED FOR PC"));
        dl->AddText(L.f_title, 32*u, {tx,y+170*u}, C_HOT, i ? "VANILLA" : "REBORN");
        dl->AddLine({tx,y+222*u}, {left+444*u,y+222*u}, C_FAINT);
        const char *legacy[] = {tr("16:9   /   2x   /   Stabilized geometry"), tr("60 FPS target in USA gameplay"),
                                tr("Mouse look and modern controls"), tr("Dynamic lighting and optional HD HUD")};
        const char *vanilla[] = {tr("4:3   /   1x resolution"), tr("Original timing and geometry"),
                                 tr("Original control scheme"), tr("Classic HUD, textures and lighting")};
        for (int j = 0; j < 4; ++j)
            label(dl, tx, y+(244+36*j)*u, 20, active ? C_HOT : C_TEXT, i ? vanilla[j] : legacy[j]);
    }
    label(dl, x, y+435*u, 19, C_TEXT, tr("Both modes start with original damage and ammo settings. Change them in Settings."));
    if (!L.first_run && (nav_back() || hot_rect(dl, {{x,y+482*u},{x+170*u,y+527*u}}, false, tr("BACK"))))
        open_page(PAGE_MAIN);
    if (hot_rect(dl, {{x+605*u,y+482*u},{x+960*u,y+527*u}}, true,
                 L.mode_sel ? tr("CHOOSE VANILLA") : tr("CHOOSE REBORN"))) chosen = L.mode_sel;
    if (chosen >= 0) {
        int mode = chosen ? PRESET_VANILLA : PRESET_LEGACY;
        settings_preset(L.cfg, mode);
        settings_preset(L.saved, mode);
        L.dirty = true;
        bool offer = L.first_run && mode == PRESET_LEGACY;
        L.first_run = false;
        L.menu_sel = L.disc == DISC_OK ? 0 : 1;
        L.offer_after_disc = offer && L.disc != DISC_OK;
        if (offer && tune_available()) offer_tuning(PAGE_MAIN);
        else open_page(PAGE_MAIN);
    }
}

void draw_main(ImDrawList *dl) {
    const int preset = settings_profile(L.cfg);
    const char *mode = preset == PRESET_LEGACY ? tr("PLAY MODE   /   REBORN") :
                       preset == PRESET_VANILLA ? tr("PLAY MODE   /   VANILLA") : tr("PLAY MODE   /   CUSTOM");
    const char *const items[M_COUNT] = {tr("START GAME"), tr("SELECT DISC IMAGE"), mode, tr("SETTINGS"),
                                               tr("CONTROLS"), tr("ABOUT"),
                                               tr("LIVE SCENE   /   AURIGA"),
                                               tr("QUIT")};
    const bool ok = L.disc == DISC_OK;
    const float size = main_item_size;
    float y0 = main_top();
    if (!L.art)
        text_spaced(dl, L.f_title, 21 * L.U, L.S.x * 0.5f, y0 - 64 * L.U,
                    C_ACCENT, ARLE_TITLE, 5 * L.U);
    const bool dim[M_COUNT] = {!ok};
    int activate = menu(dl, items, M_COUNT, &L.menu_sel, y0, dim, size);
    switch (activate) {
    case M_START:
        if (ok) {
            save_if_dirty();
            L.result = 1;
        } else {
            open_disc_dialog();
        }
        break;
    case M_DISC: open_disc_dialog(); break;
    case M_MODE:
        L.mode_sel = preset == PRESET_VANILLA;
        open_page(PAGE_MODES);
        break;
    case M_SETTINGS: open_page(PAGE_SETTINGS); break;
    case M_CONTROLS: open_page(PAGE_CONTROLS); break;
    case M_ABOUT: {
        std::string body = std::string(ARLE_TITLE "\n" ARLE_BUILD "  /  ") + tr("Independent fan edition");
        for (auto line : {"Original vision. Modern hardware.",
             "Reborn created and maintained by @mbushuev.",
             "Original PlayStation game by Argonaut Games (2000).",
             "Recompilation and runtime by Diego de Dios and the AlienReRecomp contributors.",
             "Reborn adds modern graphics, lighting, controls and localization alongside a separate Vanilla reference.",
             "Unofficial fan project with no affiliation or endorsement.",
             "Game content and trademarks belong to their respective owners."})
            body += std::string("\n\n") + tr(line);
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, tr("About " ARLE_TITLE), body.c_str(), L.win);
        break;
    }
    case M_AURIGA:
        if (ok) L.result = 2;
        else open_disc_dialog();
        break;
    case M_QUIT: L.result = 0; break;
    default: break;
    }

    /* footer: disc status, controller, version */
    float fs = 17 * L.U, fy = L.S.y - fs - 18 * L.U, mx = 28 * L.U;
    ImU32 dc = ok ? C_ACCENT : (L.disc == DISC_NONE ? C_DIM : C_WARN);
    dl->AddCircleFilled(ImVec2(mx + 5 * L.U, fy + fs * 0.5f), 4.5f * L.U, dc);
    char line[400];
    const char *status = L.disc == DISC_NONE
        ? "No disc image selected - choose your Alien Resurrection .cue file (USA or Europe)."
        : L.disc_msg;
    if (!strncmp(status, "Unsupported disc", 16))
        status = "Unsupported disc. Choose Alien Resurrection (USA SLUS-00633 or Europe SLES-02913).";
    SDL_strlcpy(line, tr(status), sizeof line);
    dl->AddText(L.f_body, fs, ImVec2(mx + 18 * L.U, fy), ok ? C_TEXT : dc, line);
    if (ok) {
        const char *base = path_last_sep(L.cfg->disc);
        dl->AddText(L.f_body, fs * 0.85f, ImVec2(mx + 18 * L.U, fy - fs * 1.1f), C_DIM,
                    base ? base + 1 : L.cfg->disc);
    }
    int n = 0;
    SDL_JoystickID *pads = SDL_GetGamepads(&n);
    char ctl[160];
    if (n > 0) {
        const char *name = SDL_GetGamepadNameForID(pads[0]);
        snprintf(ctl, sizeof ctl, tr("Controller: %s"), name ? name : tr("connected"));
    } else {
        SDL_strlcpy(ctl, tr("Keyboard & mouse"), sizeof ctl);
    }
    SDL_free(pads);
    const char *ver = ARLE_BUILD;
    float vw = text_size(L.f_body, fs, ver).x;
    dl->AddText(L.f_body, fs, ImVec2(L.S.x - mx - vw, fy), C_DIM, ver);
    float cw = text_size(L.f_body, fs, ctl).x;
    dl->AddText(L.f_body, fs, ImVec2(L.S.x - mx - cw, fy - fs * 1.25f), C_DIM, ctl);
}

/* ---- in-game overlay: pause menu ---- */
/* dark framed panel (as on the Settings page) behind a centred menu, so the
 * game image underneath cannot compete with the text */
void menu_panel(ImDrawList *dl, float y0, float y1, float w) {
    ImVec2 p0(L.S.x * 0.5f - w * 0.5f, y0), p1(L.S.x * 0.5f + w * 0.5f, y1);
    dl->AddRectFilled(p0, p1, IM_COL32(4, 7, 6, 240), 6 * L.U);
    dl->AddRect(p0, p1, IM_COL32(104, 230, 120, 60), 6 * L.U, 0, 1.0f * L.U);
}

static void release_preview() {
    if (L.preview) SDL_ReleaseGPUTexture(L.dev, L.preview);
    L.preview = nullptr;
    L.preview_slot = -1;
}

static void open_slots(bool load) {
    release_preview();
    L.loading = load;
    L.confirm = L.previous = false;
    L.slot = load ? 0 : 1;
    L.slots.resize(SLOT_COUNT+1);
    for (int i = 0; i < SLOT_COUNT; i++) slot_read(i, false, &L.slots[i]);
    if (!load) {
        for (int i = 1; i < SLOT_COUNT; i++)
            if (!L.slots[i].occupied) { L.slot = i; break; }
    }
    open_page(PAGE_SLOTS);
}

void draw_slots(ImDrawList *dl) {
    const float u = L.U, x = (L.S.x - 960*u)/2, y = (L.S.y - 606*u)/2;
    const bool load = L.loading;
    header(dl, load ? tr("LOAD GAME") : tr("SAVE GAME"), L.S.x/2, y);
    ImRect body({x-20*u,y+64*u},{x+980*u,y+605*u});
    dl->AddRectFilled(body.Min, body.Max, IM_COL32(4,10,8,248), 6*u);
    dl->AddRect(body.Min, body.Max, C_FAINT, 6*u);
    if (!L.confirm) {
        if (nav_up()) L.slot = (L.slot+SLOT_COUNT-1)%SLOT_COUNT;
        if (nav_down()) L.slot = (L.slot+1)%SLOT_COUNT;
    }
    bool activate = nav_accept();
    for (int i = 0; i < SLOT_COUNT; i++) {
        const auto &s = L.slots[i];
        float top = y+(84+44*i)*u;
        ImRect row({x,top}, {x+402*u,top+40*u});
        const ImGuiIO &io = ImGui::GetIO();
        if (!L.confirm && row.Contains(io.MousePos) && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            L.slot = i;
            activate = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
        }
        bool active = i == L.slot;
        dl->AddRectFilled(row.Min, row.Max, active ? IM_COL32(21,62,38,255) : IM_COL32(13,23,19,255), 3*u);
        if (active) dl->AddRect(row.Min, row.Max, C_ACCENT, 3*u);
        char name[40];
        SDL_strlcpy(name, tr("QUICKSAVE"), sizeof name);
        if (i) snprintf(name, sizeof name, tr("SLOT  %02d"), i);
        label(dl, x+14*u, top+10*u, 18, active ? C_ACCENT : C_HOT, name);
        label(dl, x+166*u, top+10*u, 17, !s.occupied ? C_DIM : s.valid ? C_TEXT : C_WARN,
              !s.occupied ? tr("Empty") : !s.valid ? tr("Unavailable") : s.date);
    }
    if (L.preview_slot != L.slot) {
        release_preview();
        L.previous = false;
        L.preview_slot = L.slot;
        if (load) slot_read(L.slot, true, &L.slots.back());
        L.refresh_preview = true;
    }
    const float px = x+438*u;
    const auto &primary = L.slots[L.slot];
    const bool has_backup = load && L.slots.back().occupied;
    if (has_backup && !L.confirm) {
        if (hot_rect(dl, {{px,y+476*u},{px+522*u,y+518*u}}, false,
              L.previous ? tr("<   SHOW CURRENT   >") : tr("<   SHOW BACKUP   >")) || key_left() || key_right()) {
            L.previous = !L.previous;
            L.refresh_preview = true;
        }
    }
    const auto &s = L.previous ? L.slots.back() : primary;
    if (L.refresh_preview) {
        if (L.preview) SDL_ReleaseGPUTexture(L.dev, L.preview);
        L.preview = s.preview ? upload_rgba(s.rgba, SLOT_WIDTH, SLOT_HEIGHT) : nullptr;
        L.refresh_preview = false;
    }
    ImRect frame({px,y+84*u},{px+522*u,y+378*u});
    dl->AddRectFilled(frame.Min, frame.Max, C_BG);
    if (L.preview)
        dl->AddImage(ImTextureRef((ImTextureID)(intptr_t)L.preview), frame.Min, frame.Max);
    else {
        const char *status = !s.occupied ? tr("EMPTY SLOT") : tr("NO PREVIEW");
        text_spaced(dl, L.f_label, 19*u, frame.GetCenter().x, y+222*u, C_DIM, status, 2*u);
    }
    dl->AddRect(frame.Min, frame.Max, C_FAINT);
    char detail[112];
    SDL_strlcpy(detail, state_error(s.detail), sizeof detail);
    if (s.valid) {
        if (s.level > 0) snprintf(detail, sizeof detail, tr("Level %02u   /   Section %02u"), s.level, s.section);
        else SDL_strlcpy(detail, tr("Saved game"), sizeof detail);
    }
    label(dl, px, y+394*u, 21, s.occupied && !s.valid ? C_WARN : C_HOT,
          !s.occupied ? (load ? tr("No saved game") : tr("Create a new save")) : detail, 520*u);
    if (s.occupied) {
        label(dl, px, y+435*u, 18, L.previous ? C_WARN : C_TEXT, L.previous ? tr("BACKUP") : tr("CURRENT"));
        label(dl, px+145*u, y+435*u, 18, C_TEXT, s.date);
    }
    dl->AddLine({x,y+534*u}, {x+960*u,y+534*u}, C_FAINT);
    if (nav_back() || hot_rect(dl, {{x,y+548*u},{x+141*u,y+590*u}}, false, L.confirm ? tr("CANCEL") : tr("BACK"))) {
        if (L.confirm) L.confirm = false;
        else open_page(PAGE_MAIN);
        return;
    }
    const bool enabled = load ? s.valid : !s.occupied || s.valid;
    const char *action = load ? L.previous ? tr("LOAD BACKUP") : tr("LOAD") : s.occupied ? tr("OVERWRITE") : tr("SAVE");
    const char *tip = L.confirm ? load ? tr("Load and discard unsaved progress?") : tr("Replace this save? A backup will be kept.")
                     : load ? tr("Select a slot to load.") : tr("Memory card saves are separate.");
    label(dl, x+167*u, y+560*u, 18, L.confirm ? C_WARN : C_TEXT, tip);
    bool clicked = hot_rect(dl, {{x+724*u,y+548*u},{x+960*u,y+590*u}}, enabled,
                            L.confirm ? tr("CONFIRM") : action, enabled);
    if (enabled && (activate || clicked)) {
        if (!L.confirm && (load || s.occupied)) L.confirm = true;
        else L.overlay_result = load ? OVERLAY_QUICK_LOAD : OVERLAY_QUICK_SAVE;
    }
}

void draw_pause(ImDrawList *dl) {
    enum { P_RESUME, P_SAVE, P_LOAD, P_SETTINGS, P_CONTROLS, P_QUIT, P_COUNT };
    const char *const names[P_COUNT] = {tr("RESUME"), tr("SAVE GAME"), tr("LOAD GAME"),
                                               tr("SETTINGS"), tr("CONTROLS"), tr("QUIT TO DESKTOP")};
    float step = 34 * L.U * 1.38f;
    float y0 = L.S.y * 0.5f - step * P_COUNT * 0.5f + 30 * L.U;
    menu_panel(dl, y0 - 128 * L.U, y0 + step * P_COUNT + 14 * L.U, 560 * L.U);
    header(dl, tr("Pause"), L.S.x * 0.5f, y0 - 92 * L.U);
    int activate = menu(dl, names, P_COUNT, &L.menu_sel, y0, nullptr);
    if (nav_back()) activate = P_RESUME;
    switch (activate) {
    case P_RESUME: L.overlay_result = OVERLAY_RESUME; break;
    case P_SAVE: open_slots(false); break;
    case P_LOAD: open_slots(true); break;
    case P_SETTINGS: open_page(PAGE_SETTINGS); break;
    case P_CONTROLS: open_page(PAGE_CONTROLS); break;
    case P_QUIT:
        L.quit_sel = 0;
        L.page = PAGE_QUIT;
        break;
    default: break;
    }

    float fs = 17 * L.U, fy = L.S.y - fs - 18 * L.U, mx = 28 * L.U;
    dl->AddText(L.f_body, fs, ImVec2(mx, fy), C_DIM,
                tr("F2 or Select + Start on a controller: resume"));
    const char *ver = ARLE_BUILD;
    float vw = text_size(L.f_body, fs, ver).x;
    dl->AddText(L.f_body, fs, ImVec2(L.S.x - mx - vw, fy), C_DIM, ver);
}

void draw_quit(ImDrawList *dl) {
    const char *const items[2] = {tr("CANCEL"), tr("QUIT TO DESKTOP")};
    float y = L.S.y * 0.5f - 120 * L.U;
    menu_panel(dl, y - 36 * L.U, y + 120 * L.U + 34 * L.U * 1.38f * 2 + 14 * L.U, 640 * L.U);
    header(dl, tr("QUIT TO DESKTOP?"), L.S.x * 0.5f, y);
    const char *m = tr("Progress since your last save will be lost.");
    float fs = 20 * L.U;
    float mw = text_size(L.f_body, fs, m).x;
    dl->AddText(L.f_body, fs, ImVec2(L.S.x * 0.5f - mw * 0.5f, y + 58 * L.U), C_TEXT, m);
    int activate = menu(dl, items, 2, &L.quit_sel, y + 120 * L.U, nullptr);
    if (nav_back())
        activate = 0;
    if (activate == 0)
        L.page = PAGE_MAIN;
    else if (activate == 1)
        L.overlay_result = OVERLAY_QUIT;
}

/* ---- option rows ---- */
struct Row {
    float tag_width = 0;
    bool hot = false, pressed = false, left = false, right = false;
    ImRect r;
};

// Keep a fixed value column, even several levels deep. A disabled
// branch stays visible but is skipped by keyboard/controller navigation.
static unsigned row_depth;
void begin_children(bool enabled) {
    ++row_depth;
    ImGui::BeginDisabled(!enabled);
}
void end_children() {
    ImGui::EndDisabled();
    --row_depth;
}

Row row(const char *label, const char *desc, float h = 0) {
    Row o;
    if (h <= 0)
        h = 34 * L.U;
    ImGuiWindow *w = ImGui::GetCurrentWindow();
    ImVec2 p = ImGui::GetCursorScreenPos();
    float width = ImGui::GetContentRegionAvail().x;
    bool disabled = (GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;
    int idx = nav_add(L.nav_row++, 0, disabled);
    ImGui::PushID(label);
    o.pressed = ImGui::InvisibleButton("row", ImVec2(width, h));
    nav_item_post(idx, row_depth);
    o.hot = (ImGui::IsItemHovered() && !L.nav_kb) || nav_is(idx);
    if (nav_is(idx)) {
        o.pressed |= L.in_accept;
        o.left = L.in_left;
        o.right = L.in_right;
    }
    ImGui::PopID();
    o.r = ImRect(p, ImVec2(p.x + width, p.y + h));
    if (disabled)
        o.hot = o.pressed = o.left = o.right = false;
    ImDrawList *dl = w->DrawList;
    if (o.hot) {
        dl->AddRectFilledMultiColor(o.r.Min, o.r.Max, IM_COL32(104, 230, 120, 34),
                                    IM_COL32(104, 230, 120, 6), IM_COL32(104, 230, 120, 6),
                                    IM_COL32(104, 230, 120, 34));
        dl->AddRectFilled(o.r.Min, ImVec2(o.r.Min.x + 3 * L.U, o.r.Max.y), C_ACCENT);
        L.desc = desc;
    }
    const char *caption = tr(label);
    float fs = 21 * L.U;
    float x = o.r.Min.x + (16 + 24 * row_depth) * L.U;
    float room = o.r.Min.x + width * 0.60f - x - 10 * L.U;
    float tw = text_size(L.f_label, fs, caption).x;
    if (tw > room && room > 0) fs *= room / tw;
    if (row_depth) {
        float mid = o.r.GetCenter().y;
        ImU32 line = disabled ? IM_COL32(105,135,118,90) : IM_COL32(121,208,156,135);
        for (unsigned i = 1; i <= row_depth; ++i) {
            float rail = o.r.Min.x + (24 * i) * L.U;
            dl->AddLine({rail,o.r.Min.y-4*L.U}, {rail,o.r.Max.y}, line);
        }
        dl->AddLine({x-16*L.U,mid}, {x-6*L.U,mid}, o.hot ? C_ACCENT : line);
    }
    dl->AddText(L.f_label, fs, ImVec2(x, o.r.Min.y + (h - fs) * 0.5f),
                disabled ? C_FAINT : o.hot ? C_HOT : C_TEXT, caption);
    if (L.tag) {
        L.tag = tr(L.tag);
        float ts = 14 * L.U;
        float tw = text_size(L.f_label, ts, L.tag).x;
        o.tag_width = tw + 16 * L.U;
        dl->AddText(L.f_label, ts, ImVec2(o.r.Max.x - 16 * L.U - tw, o.r.Min.y + (h - ts) * 0.5f),
                    L.tag_warn ? C_WARN : C_DIM, L.tag);
        L.tag = nullptr;
    }
    return o;
}

/* In game: the next row only takes effect when the game is started again
 * (highlighted once its value differs from the running one). */
void restart_tag(bool pending) {
    if (L.ingame) {
        L.tag = "APPLIES ON NEXT START";
        L.tag_warn = pending;
    }
}

/* In game with the software renderer: the next row has no effect. */
void hw_only_tag() {
    if (L.ingame && L.info.software) {
        L.tag = "NEEDS HARDWARE RENDERER";
        L.tag_warn = false;
    }
}

float value_x(const Row &r) { return r.r.Min.x + r.r.GetWidth() * 0.60f; }

bool toggle(const char *label, bool *v, const char *desc) {
    Row r = row(label, desc);
    bool nv = *v;
    if (r.pressed) nv = !nv;
    if (r.left) nv = false;
    if (r.right) nv = true;
    bool disabled = (GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    float fs = 21 * L.U, y = r.r.Min.y + (r.r.GetHeight() - fs) * 0.5f, x = value_x(r);
    ImU32 on = disabled ? C_FAINT : r.hot ? C_ACCENT : C_HOT;
    ImU32 off = disabled ? IM_COL32(40, 46, 43, 255) : C_FAINT;
    dl->AddText(L.f_label, fs, ImVec2(x, y), !nv ? on : off, tr("OFF"));
    dl->AddText(L.f_label, fs, ImVec2(x + 94 * L.U, y), nv ? on : off, tr("ON"));
    if (nv != *v) {
        *v = nv;
        return true;
    }
    return false;
}

bool choice(const char *label, int *idx, const char *const *opts, int n, const char *desc) {
    Row r = row(label, desc);
    int ni = *idx;
    if (r.pressed) {
        bool prev = !L.in_accept && ImGui::GetIO().MousePos.x < value_x(r) + 30 * L.U;
        ni = prev ? ni - 1 : ni + 1;
    }
    if (r.left) ni--;
    if (r.right) ni++;
    ni = (ni % n + n) % n;
    bool disabled = (GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    float fs = 21 * L.U, y = r.r.Min.y + (r.r.GetHeight() - fs) * 0.5f, x = value_x(r);
    ImU32 c = disabled ? C_FAINT : r.hot ? C_ACCENT : C_HOT;
    ImU32 a = disabled ? IM_COL32(40, 46, 43, 255) : r.hot ? C_ACCENT : C_DIM;
    dl->AddText(L.f_label, fs, ImVec2(x, y), a, "<");
    const char *value = tr(opts[ni]);
    float tw = text_size(L.f_label, fs, value).x;
    float available = r.r.Max.x - x - 72 * L.U - r.tag_width;
    if (tw > available && available > 0) {
        fs *= available / tw;
        tw = text_size(L.f_label, fs, value).x;
        y = r.r.Min.y + (r.r.GetHeight() - fs) * 0.5f;
    }
    dl->AddText(L.f_label, fs, ImVec2(x + 30 * L.U, y), c, value);
    dl->AddText(L.f_label, fs, ImVec2(x + 44 * L.U + tw, y), a, ">");
    if (ni != *idx) {
        *idx = ni;
        return true;
    }
    return false;
}

bool slider(const char *label, float *v, float lo, float hi, float step, const char *fmt,
            const char *desc) {
    Row r = row(label, desc);
    float nv = *v;
    if (r.left) nv -= step;
    if (r.right) nv += step;
    bool disabled = (GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;
    const int segs = 20;
    float x0 = value_x(r), gap = 3 * L.U;
    // Leave room for "Original (53 degrees)" at 4:3 and for larger UI fonts.
    float reserve = text_size(L.f_label, 19 * L.U,
                              tr("Original (100%)")).x + 36 * L.U;
    float bw = fmaxf(90 * L.U, fminf(280 * L.U, r.r.Max.x - x0 - reserve));
    float seg_w = bw / segs - gap;
    float h = r.r.GetHeight() * 0.42f, y = r.r.Min.y + (r.r.GetHeight() - h) * 0.5f;
    if (!disabled && ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        float mx = ImGui::GetIO().MousePos.x;
        if (mx >= x0 - 8 * L.U && mx <= x0 + bw + 8 * L.U) {
            float t = (mx - x0) / bw;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            nv = lo + roundf(t * (hi - lo) / step) * step;
        }
    }
    nv = nv < lo ? lo : nv > hi ? hi : nv;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    int lit = (int)lroundf((nv - lo) / (hi - lo) * segs);
    for (int i = 0; i < segs; i++) {
        float sx = x0 + i * (seg_w + gap);
        ImU32 c = i < lit ? (disabled ? C_FAINT : r.hot ? C_ACCENT : C_TEXT)
                          : IM_COL32(36, 42, 39, 255);
        dl->AddRectFilled(ImVec2(sx, y), ImVec2(sx + seg_w, y + h), c);
    }
    char buf[32];
    snprintf(buf, sizeof buf, tr(fmt), (double)nv);
    float fs = 19 * L.U;
    dl->AddText(L.f_label, fs, ImVec2(x0 + bw + 14 * L.U, r.r.Min.y + (r.r.GetHeight() - fs) * 0.5f),
                disabled ? C_FAINT : r.hot ? C_ACCENT : C_TEXT, buf);
    if (nv != *v) {
        *v = nv;
        return true;
    }
    return false;
}

void section(const char *title) {
    title = tr(title);
    ImGui::Dummy(ImVec2(0, 10 * L.U));
    ImVec2 p = ImGui::GetCursorScreenPos();
    float fs = 18 * L.U;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    dl->AddText(L.f_label, fs, ImVec2(p.x + 16 * L.U, p.y), C_ACCENT, title);
    float tw = text_size(L.f_label, fs, title).x;
    float ly = p.y + fs * 0.55f;
    dl->AddLine(ImVec2(p.x + 28 * L.U + tw, ly), ImVec2(p.x + ImGui::GetContentRegionAvail().x, ly),
                IM_COL32(104, 230, 120, 70), 1.0f * L.U);
    ImGui::Dummy(ImVec2(0, fs + 6 * L.U));
}

/* text button in the footer of a page */
bool footer_button(const char *label, int col, float cx, float y) {
    float fs = 24 * L.U;
    const char *id = label;
    label = tr(label);
    ImVec2 ts = text_size(L.f_title, fs, label);
    ImVec2 p(cx - ts.x * 0.5f - 16 * L.U, y);
    int idx = nav_add(1 << 20, col, false);
    ImGui::SetCursorScreenPos(p);
    bool pressed = ImGui::InvisibleButton(id, ImVec2(ts.x + 32 * L.U, fs + 8 * L.U));
    nav_item_post(idx);
    bool hot = (ImGui::IsItemHovered() && !L.nav_kb) || nav_is(idx);
    pressed |= nav_is(idx) && L.in_accept;
    ImDrawList *dl = ImGui::GetWindowDrawList();
    if (hot)
        glow_bar(dl, cx, y + fs * 0.25f, ts.x * 0.8f + 30 * L.U, fs * 0.5f, C_ACCENT, 0.5f);
    dl->AddText(L.f_title, fs, ImVec2(cx - ts.x * 0.5f, y + 2 * L.U), hot ? C_HOT : C_TEXT, label);
    return pressed;
}

/* panel frame shared by the Settings and Controls pages; returns content rect */
ImRect panel(ImDrawList *dl, const char *title) {
    title = tr(title);
    float w = fminf(L.S.x - 60 * L.U, 1000 * L.U);
    ImVec2 p0((L.S.x - w) * 0.5f, 92 * L.U), p1(p0.x + w, L.S.y - 76 * L.U);
    header(dl, title, L.S.x * 0.5f, 30 * L.U);
    dl->AddRectFilled(p0, p1, C_PANEL, 6 * L.U);
    dl->AddRect(p0, p1, IM_COL32(104, 230, 120, 60), 6 * L.U, 0, 1.0f * L.U);
    return ImRect(ImVec2(p0.x + 18 * L.U, p0.y + 10 * L.U), ImVec2(p1.x - 18 * L.U, p1.y - 10 * L.U));
}

void description(ImDrawList *dl, const ImRect &r) {
    if (!L.desc)
        return;
    const char *text = tr(L.desc);
    float fs = 18 * L.U, wrap = r.GetWidth() - 32 * L.U;
    while (fs > 14 * L.U && L.f_body->CalcTextSizeA(fs, FLT_MAX, wrap, text).y > r.GetHeight() - 12 * L.U)
        fs -= L.U;
    dl->AddText(L.f_body, fs, ImVec2(r.Min.x + 16 * L.U, r.Min.y + 9 * L.U), C_TEXT, text,
                nullptr, wrap);
}

/* ---- settings page ---- */
struct ColourControl {
    const char *name;
    int DisplayColor::*value;
    int lo, hi, step;
    const char *units, *description;
};
static const ColourControl controls[] = {
    {"Peak luminance", &DisplayColor::peak, 300,4000,50,"%.0f nit",
     "Match the brightest small highlights your HDR panel can show."},
    {"Paper white", &DisplayColor::paper, 80,300,5,"%.0f nit",
     "Sets ordinary white in HDR. Lower this if the whole scene is bright."},
    {"HUD luminance", &DisplayColor::hud, 40,300,5,"%.0f nit",
     "White level of HD text, HUD and menus, independent of the scene."},
    {"Highlight roll-off", &DisplayColor::knee, 20,90,5,"%.0f",
     "Higher values delay compression of bright highlights."},
    {"Near black", &DisplayColor::black, -20,20,1,"%.0f",
     "Adjust the first shadow steps. Absolute black stays black."},
    {"Exposure", &DisplayColor::exposure, -20,20,1,"%.1f EV",
     "Manual scene exposure in stops. Does not affect the interface."}
};
static float colour_scale(int i) { return i==5 ? 0.1f : 1.f; }

void draw_colour_settings(Settings *c) {
    section("HDR / OLED");
    static const char *const names[]={"Auto","SDR","scRGB","HDR10 PQ"};
    if (choice("Output mode",&c->color.mode,names,4,
               "Auto uses HDR only when the system and display support it. Otherwise the game uses SDR."))
        mark(&c->color.mode);
    if (L.ingame) {
        section(render_output_status());
        if (row("Calibration chart","Compare black, grey, white, HUD and highlight steps. Use arrows to adjust.").pressed) {
            L.calibrating=true;
            L.colour_row=0;
        }
    }
    for (int i=0;i<6;i++) {
        if (i==0) begin_children(c->color.mode!=COLOR_SDR);
        auto &ctl=controls[i];
        int *field=&(c->color.*ctl.value);
        float k=colour_scale(i), v=k*(*field);
        if (slider(ctl.name,&v,k*ctl.lo,k*ctl.hi,k*ctl.step,ctl.units,ctl.description)) {
            *field=(int)lroundf(v/k);
            mark(field);
        }
        if (i==3) end_children();
    }
    if(row("Reset display settings","Restore only HDR, OLED and exposure defaults.").pressed) {
        c->color=display_defaults();
        mark(&c->color);
    }
}

void draw_calibration(ImDrawList *dl) {
    DisplayColor &color=L.cfg->color;
    int &idx=L.colour_row;
    if(nav_up()) idx=(idx+5)%6;
    if(nav_down()) idx=(idx+1)%6;
    auto &ctl=controls[idx];
    int &v=color.*ctl.value;
    int step=int(key_right())-int(key_left());
    if(step) {
        v=SDL_clamp(v+step*ctl.step,ctl.lo,ctl.hi);
        mark(&v);
    }
    float unit=L.U;
    auto text=[&](const char *s,float y,ImU32 col,float sz){
        float fs=sz*unit;
        dl->AddText(L.f_label,fs,ImVec2((L.S.x-text_size(L.f_label,fs,s).x)*.5f,L.S.y*y),col,s);
    };
    text(render_output_status(),.028f,C_ACCENT,18);
    text(tr("Black steps     /     Grey     /     White and HUD     /     Peak     /     RGB"),.069f,C_TEXT,16);
    char number[50],caption[180];
    snprintf(number,sizeof number,tr(ctl.units),double(v*colour_scale(idx)));
    snprintf(caption,sizeof caption,"%d / 6     %s     <  %s  >",idx+1,tr(ctl.name),number);
    text(caption,.866f,C_ACCENT,22);
    text(tr("Up / Down to select     Left / Right to change     Esc to return"),.929f,C_TEXT,16);
    if (nav_back() || nav_accept()) { L.calibrating=false; save_if_dirty(); }
}

void draw_settings(ImDrawList *dl) {
    Settings *c = L.cfg;
    nav_begin();
    ImRect cr = panel(dl, "SETTINGS");
    float desc_h = 76 * L.U;
    ImGui::SetCursorScreenPos(cr.Min);
    ImGui::BeginChild("rows", ImVec2(cr.GetWidth(), cr.GetHeight() - desc_h), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoBackground);
    L.desc = nullptr;
    const bool ig = L.ingame;
    const bool hw_only = ig && L.info.software;
    bool request_tune = false;

    if (!ig) {
        section("PLAY PROFILE");
        static const char *const modes[] = {"Vanilla", "Reborn", "Custom"};
        int mode = settings_profile(c);
        if (choice("Preset", &mode, modes, mode == PRESET_CUSTOM ? 3 : 2,
                   "Vanilla restores the original PS1 experience. Reborn targets 60 FPS with "
                   "modern controls, HD HUD, HD text, and per-pixel lighting.")) {
            settings_preset(c, mode);
            settings_preset(L.saved, mode);
            L.dirty = true;
        }
        bool can_test = tune_available();
        Row test = row("Auto-tune graphics",can_test ?
                       "Test graphics on this computer and review a recommendation for 60 FPS." :
                       "Select the USA disc and enable Reborn with PGXP and 60 FPS first.");
        request_tune = test.pressed && can_test;
        label(ImGui::GetWindowDrawList(),test.r.Min.x+test.r.GetWidth()*0.62f,test.r.Min.y+6*L.U,
              20,can_test ? C_ACCENT : C_DIM,can_test ? tune_target : tr("Unavailable"));
    }
    section("REBORN FEATURES");
    ImGui::BeginDisabled(hw_only);
    hw_only_tag();
    if (toggle("HD text & localization", &c->hd_text,
               "Render crisp TrueType menus, subtitles, 2K 16:9 loading screens, and translated "
               "text. Off shows the original PS1 bitmap font."))
        mark(&c->hd_text);
    {
        static const char *const langs[] = {"English", "Russian (RU)", "German (DE)",
                                            "French (FR)", "Spanish (ES)", "Italian (IT)"};
        static const char *const lcodes[] = {"en", "ru", "de", "fr", "es", "it"};
        int li = 0;
        for (int i = 0; i < 6; i++)
            if (!strcmp(c->loc_lang, lcodes[i]))
                li = i;
        ImGui::EndDisabled(); /* host language works without any HD features */
        if (choice("Text language", &li, langs, 6,
                   "Language for menus, F2 settings, objectives, HUD labels, and in-game subtitles. "
                   "Applies immediately.")) {
            snprintf(c->loc_lang, sizeof c->loc_lang, "%s", lcodes[li]);
            mark(&c->loc_lang);
        }
        ImGui::BeginDisabled(hw_only);
        ImGui::BeginDisabled(!c->hd_text && !c->modern_hud && !c->modern_controls);
        static const char *const pstyles[] = {"PC (KB + Mouse)", "Xbox", "PlayStation", "Switch"};
        int pi = (c->prompt_style >= 0 && c->prompt_style < 4) ? c->prompt_style : 0;
        if (choice("Button prompts", &pi, pstyles, 4,
                   "Button icons shown in menus, prompts, and the HUD. Applies immediately.")) {
            c->prompt_style = pi;
            mark(&c->prompt_style);
        }
        ImGui::EndDisabled();
    }
    if (toggle("Modern controls", &c->modern_controls,
               "Split Interact (E) and Reload (R), dedicated Flashlight (F), Weapon/Item radial "
               "wheels (Q / Tab), quick-use item (G), mouse wheel weapon switch, and stamina sprint."))
        mark(&c->modern_controls);
    if (toggle("Modern HD HUD", &c->modern_hud,
               "Compact USM Auriga HD HUD with live ECG vitals, stamina bar, flashlight gauge, "
               "infection and oxygen gauges, Motion Tracker and quick item. Off restores the original PS1 HUD."))
        mark(&c->modern_hud);
    begin_children(c->modern_hud);
    static const char *const sights[] = {"PS1", "Aperture", "Dot", "Broken ring", "Fine cross", "Hidden"};
    if (choice("Crosshair", &c->crosshair, sights, 6,
               "Follows the game's aim point. Choose the original crosshair, an HD design, or hide it."))
        mark(&c->crosshair);
    end_children();
    section("LIGHTING AND SHADOWS");
    ImGui::BeginDisabled(!c->pgxp);
    if (!c->pgxp) {
        L.tag = "Requires PGXP";
        L.tag_warn = true;
    }
    if (toggle("Modern lighting", &c->modern_lighting,
               "Per-pixel lighting requires PGXP. Switch off to use the original vertex lighting."))
        mark(&c->modern_lighting);
    begin_children(c->modern_lighting);
    if (toggle("Dynamic shadows", &c->dynamic_shadows,
               "Cast shadows from the flashlight and room lights. Shadow Maps work without tracing."))
        mark(&c->dynamic_shadows);
    if (toggle("Blue lens flares", &c->lens_flares,
               "Horizontal blue streaks from bright lights. Independent of high-contrast lighting."))
        mark(&c->lens_flares);
    if (toggle("High-contrast lighting", &c->contrast_lighting,
               "Enables indirect lighting options, reflections and color grading. Blue lens flares can be switched independently."))
        mark(&c->contrast_lighting);
    begin_children(c->contrast_lighting);
    static const char *const volume_quality[] = {"Off", "Low", "High"};
    if (choice("Volumetric lighting", &c->effects.volumetric_lighting, volume_quality, 3,
               "Light scattered in the flashlight beam. High samples the beam more densely."))
        mark(&c->effects.volumetric_lighting);
    if (toggle("Volumetric fog", &c->effects.volumetric_fog,
               "Draw local volumes of mist where the scene defines them."))
        mark(&c->effects.volumetric_fog);
    if (toggle("Contact shadows", &c->effects.contact_shadows,
               "Ground objects with short shadows. Tracing uses its own visibility to avoid double shading."))
        mark(&c->effects.contact_shadows);
    if (toggle("Particle lighting", &c->effects.particle_lighting,
               "Light smoke and steam. With dynamic shadows, sparks and explosions also illuminate nearby surfaces."))
        mark(&c->effects.particle_lighting);
    if (toggle("Water effects", &c->effects.water_effects,
               "Waves, wakes, impacts, refraction, underwater caustics and bubbles."))
        mark(&c->effects.water_effects);
    if (toggle("Enhanced materials", &c->effects.enhanced_materials,
               "Wet surfaces on creatures, droplets and highlights on weapon edges."))
        mark(&c->effects.enhanced_materials);
    ImGui::BeginDisabled(!c->dynamic_shadows);
    if (toggle("Lights behind grilles", &c->effects.recessed_grilles,
               "Project light through openings in front of recessed lamps. Requires dynamic shadows."))
        mark(&c->effects.recessed_grilles);
    ImGui::EndDisabled();
    if (toggle("Color grading and contrast", &c->color_grading,
               "Apply the OLED tone curve, shadow tint, grain and vignette without changing room lighting."))
        mark(&c->color_grading);
    if (toggle("Light source reflections", &c->reflections,
               "Reflect lamps and local light sources on surfaces. Works without ray tracing."))
        mark(&c->reflections);
    static const char *const methods[] = {"Off", "Ray Tracing", "Path Tracing"};
    int method = c->path_tracing ? 2 : c->ray_tracing ? 1 : 0;
    if (choice("Tracing method", &method, methods, 3,
               "Ray Tracing uses nearby surfaces for indirect lighting. Path Tracing covers the loaded section and also supports traced shadows.")) {
        c->path_tracing = method == 2;
        c->ray_tracing = method != 0;
        mark(&c->path_tracing);
        mark(&c->ray_tracing);
    }
#if defined(_WIN32) || defined(__linux__)
    begin_children(method == 2);
    const char *backends[] = {ig && !g_rt_software ?
        (g_rt_hardware ? "Auto · RT" : "Auto · Software") : "Auto (RT)", "Software"};
    int backend = c->rt_software;
    restart_tag(ig && c->rt_software != g_rt_software);
    if (choice("Path Tracing backend", &backend, backends, 2,
               "Auto prefers Vulkan Ray Query. Software works without RT hardware and keeps the same effects. Restart the game to change the backend.")) {
        c->rt_software = backend != 0;
        mark(&c->rt_software);
    }
    end_children();
#endif
    begin_children(method != 0);
    if (toggle("Environment reflections", &c->traced_reflections,
               "Reflect nearby geometry with Ray Tracing or the loaded section, objects and particles with Path Tracing."))
        mark(&c->traced_reflections);
    end_children();
    // Keep the PT preference while showing the effective state outside PT.
    bool selectable = method == 2 && c->dynamic_shadows && c->pgxp &&
                      c->modern_lighting && c->contrast_lighting && !hw_only;
    begin_children(selectable);
    bool traced = selectable && c->path_shadows;
    if (toggle("Traced shadows", &traced,
               "Requires Dynamic shadows and Path Tracing. Off uses Shadow Maps and keeps indirect light and reflections.")) {
        c->path_shadows = traced;
        mark(&c->path_shadows);
    }
    end_children();
    end_children();
    end_children();
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    section("AUDIO");
    {
        static const char *const modes[] = {"Classic PS1", "Enhanced", "3D Binaural (HRTF)"};
        bool vanilla = settings_profile(c) == PRESET_VANILLA;
        int selected = vanilla ? 0 : c->audio_mode;
        ImGui::BeginDisabled(vanilla);
        if (choice("Audio mode", &selected, modes, 3,
                   "Enhanced and 3D model reflections from the walls, floor and ceiling. For 3D use stereo headphones with other surround effects disabled. Vanilla keeps the PS1 mixer.")) {
            c->audio_mode = selected;
            mark(&c->audio_mode);
        }
        ImGui::EndDisabled();
    }
    draw_colour_settings(c);
    section("GRAPHICS");
    ImGui::BeginDisabled(hw_only);
    hw_only_tag();
    if (toggle("Widescreen", &c->widescreen,
               "Wider field of view in 3D. Wide movies fill the available width while preserving their aspect ratio."))
        mark(&c->widescreen);
    static const char *const aspects[] = {"16:9", "16:10", "21:9", "32:9"};
    static const int aw[] = {16, 16, 21, 32}, ah[] = {9, 10, 9, 9};
    int ai = 0;
    for (int i = 0; i < 4; i++)
        if (c->aspect_w == aw[i] && c->aspect_h == ah[i])
            ai = i;
    begin_children(c->widescreen);
    hw_only_tag();
    if (choice("Aspect ratio", &ai, aspects, 4, "Match your display's shape.")) {
        c->aspect_w = aw[ai], c->aspect_h = ah[ai];
        mark(&c->aspect_w);
        mark(&c->aspect_h);
    }
    end_children();
    ImGui::EndDisabled();
    {
        /* from the game's own field of view at this aspect ratio up to 100 degrees
         * (stored as 0 = original, so it follows aspect changes) */
        float lo = roundf((float)settings_fov_original(c, hw_only));
        float hi = fmaxf(lo, (float)SETTINGS_FOV_MAX);
        float v = (float)c->fov > lo ? (float)c->fov : lo;
        char fmt[64];
        static char desc[384]; /* shown after this row is drawn (L.desc) */
        snprintf(fmt, sizeof fmt, v <= lo ? tr("Original (%%.0f\xc2\xb0)") : "%%.0f\xc2\xb0");
        snprintf(desc, sizeof desc,
                 tr("How much of the scene you see across the screen. The game's own is %.0f\xc2\xb0 "
                 "at this aspect ratio. The weapon keeps its original framing. Added by this port."),
                 (double)lo);
        ImGui::BeginDisabled(hi <= lo);
        if (slider("Field of view", &v, lo, hi, 1.0f, fmt, desc)) {
            c->fov = v <= lo ? 0 : (int)v;
            mark(&c->fov);
        }
        ImGui::EndDisabled();
    }
    {
        float vd = (float)c->view_distance;
        if (slider("View distance", &vd, 100, SETTINGS_VIEW_DISTANCE_MAX, 25,
                   vd <= 100 ? "Original" : "%.0f%%",
                   "How far away the scene fades to black. The game darkens the scene with "
                   "distance, so enemies can shoot from the dark; this pushes the fade further "
                   "away, up to 3 times (most of a long corridor). Added by this port.")) {
            c->view_distance = (int)vd;
            mark(&c->view_distance);
        }
    }
    static const char *const scales[] = {"1x (240p)", "2x (480p)", "3x (720p)", "4x (960p)",
                                         "5x (1200p)", "6x (1440p)", "7x (1680p)", "8x (1920p)"};
    int si = c->internal_scale - 1;
    if (choice("Internal resolution", &si, scales, 8,
               "Resolution the 3D scenes are rendered at. Higher is sharper and needs more GPU "
                    "memory; 4x suits most displays.")) {
        c->internal_scale = si + 1;
        mark(&c->internal_scale);
    }
    ImGui::BeginDisabled(hw_only);
    hw_only_tag();
    if (toggle("Precision geometry (PGXP)", &c->pgxp,
               "Removes the PlayStation's wobbling polygons and warping textures by keeping "
               "vertices at full precision and correcting texture perspective."))
        mark(&c->pgxp);
    begin_children(c->pgxp);
    if (toggle("Precise culling", &c->pgxp_cull, "Test projected triangle winding before rounding."))
        mark(&c->pgxp_cull);
    if (toggle("CPU tracking", &c->pgxp_cpu, "Keep precision through integer and halfword operations."))
        mark(&c->pgxp_cpu);
    begin_children(c->pgxp_cpu);
    if (toggle("Vertex cache", &c->pgxp_cache, "Reuse only unambiguous screen projections from this frame."))
        mark(&c->pgxp_cache);
    ImGui::BeginDisabled(c->pgxp_depth);
    if (toggle("World occlusion", &c->pgxp_world,
               "Depth test verified world surfaces, including transparent ones. Requires CPU tracking."))
        mark(&c->pgxp_world);
    ImGui::EndDisabled();
    if (slider("Tolerance", &c->pgxp_tolerance, 0, 16, 0.5f, "%.1f px",
               "Reject divergent coordinates. Zero disables the check."))
        mark(&c->pgxp_tolerance);
    end_children();
    if (toggle("Extended depth", &c->pgxp_depth, "Include estimated geometry and tracked sprites. Overrides World occlusion. Experimental."))
        mark(&c->pgxp_depth);
    end_children();

    VideoOptions *v = &c->video;
    auto samples = [](const char *name, int *field, bool aniso, const char *help) {
        static const char *const names[] = {"Off","2x","4x","8x","16x"};
        static const int values[] = {0,2,4,8,16};
        int index = 0;
        for (int i = 1; i < 5; i++)
            if (*field == values[i]) index = i;
        if (choice(name, &index, names, aniso ? 5 : 4, help)) {
            *field = values[index];
            mark(field);
        }
    };
    section("3D TEXTURES");
    bool forced_cache = v->texture_filter || v->mipmaps || v->anisotropy;
    bool cache = forced_cache || v->texture_cache;
    ImGui::BeginDisabled(forced_cache);
    if (toggle("Cache nearest textures", &cache, "Filters and mipmaps also enable the decoded cache.")) {
        v->texture_cache = cache;
        mark(&v->texture_cache);
    }
    ImGui::EndDisabled();
    static const char *const filters[] = {"Nearest","Bilinear","MMPX 2x","MMPX 4x","JINC2"};
    if (choice("Texture filter", &v->texture_filter, filters, 5,
               "Only 3D surfaces. MMPX magnifies once per cached region. JINC2 is experimental."))
        mark(&v->texture_filter);
    bool mipmaps = v->anisotropy || v->mipmaps;
    ImGui::BeginDisabled(v->anisotropy != 0);
    if (toggle("Mipmaps", &mipmaps, "Use lower resolution copies of distant textures.")) {
        v->mipmaps = mipmaps;
        mark(&v->mipmaps);
    }
    ImGui::EndDisabled();
    samples("Anisotropy", &v->anisotropy, true, "Filter surfaces at steep angles. Includes mipmaps.");
    section("COLOUR AND ANTIALIASING");
    samples("MSAA", &v->msaa, false, "Smooth polygon edges. High settings require more GPU memory.");
    if (toggle("True colour", &v->true_color, "Keep eight bits per output channel for primitive shading."))
        mark(&v->true_color);
    ImGui::BeginDisabled(v->true_color);
    if (toggle("PS1 dithering", &v->dithering, "Use the console dither matrix on eligible 15-bit draws."))
        mark(&v->dithering);
    ImGui::EndDisabled();
    hw_only_tag();
    if (toggle("HD textures", &c->hd_textures,
               "Draws new high resolution artwork in place of the game's own, such as the "
               "title logo. Off shows the original textures."))
        mark(&c->hd_textures);
    ImGui::EndDisabled();
    section("OUTPUT");
    static const char *const kernels[] = {"Nearest","Bilinear","Bicubic","Lanczos"};
    static const char *const down[] = {"Off","Box","Adaptive Lanczos"};
    if (choice("Downsampling", &v->downsample, down, 3, "Reduce a higher internal resolution to the window size."))
        mark(&v->downsample);
    int display = c->smooth && !v->scaler ? SCALE_LINEAR : v->scaler;
    if (choice("Display filter", &display, kernels, 4, "Scale the finished frame to the window.")) {
        v->scaler = display;
        c->smooth = false;
        mark(&c->smooth);
        mark(&v->scaler);
    }
    if (choice("Movie filter", &v->fmv_scaler, kernels, 4, "Filter 24-bit FMV after unpacking the pixels."))
        mark(&v->fmv_scaler);
    if (toggle("VSync", &c->vsync,
               "Synchronise with the display to avoid tearing."))
        mark(&c->vsync);
#ifdef _WIN32
    {
        static const char *const apis[] = {"Automatic", "Vulkan", "Direct3D 12"};
        static const char *const ids[] = {"auto", "vulkan", "direct3d12"};
        int gi = 0;
        for (int i = 0; i < 3; i++)
            if (!strcmp(c->gpu_driver, ids[i]))
                gi = i;
        restart_tag(ig && strcmp(c->gpu_driver, g_render_driver) != 0);
        if (choice("Graphics API", &gi, apis, 3,
                   "Automatic uses Vulkan and falls back to Direct3D 12. Try the other one if "
                   "the game does not start or looks wrong. Takes effect the next time the "
                   "game starts.")) {
            snprintf(c->gpu_driver, sizeof c->gpu_driver, "%s", ids[gi]);
            mark(&c->gpu_driver);
        }
    }
#endif
#ifdef __APPLE__
    if (toggle("Fullscreen", &c->fullscreen, "Also toggled in game with Alt+Enter, F11 or Cmd+Ctrl+F.")) {
#else
    if (toggle("Fullscreen", &c->fullscreen, "Also toggled in game with Alt+Enter or F11.")) {
#endif
        mark(&c->fullscreen);
        SDL_SetWindowFullscreen(L.win, c->fullscreen);
    }
    if (toggle("Show frame rate", &c->show_fps, "Show the game's frame rate in the window title."))
        mark(&c->show_fps);

    section("GAMEPLAY");
    if (toggle("Reborn 60 FPS", &c->legacy_60,
               "Target 60 FPS in USA gameplay and menus. With PGXP, the hardware renderer smooths demo camera motion between recorded updates.")) {
        if (c->legacy_60) c->cpu_pct = 100;
        mark(&c->legacy_60);
    }
    if (toggle("Reborn balance", &c->legacy_balance,
               "Optional USA changes to pistol damage, late ammo pickups and selected enemy waves. "
               "Off keeps original values. Completed waves and collected ammo persist in saves."))
        mark(&c->legacy_balance);
    if (toggle("Quicksave hotkeys", &c->quick_save,
               "Use F5 to save and F9 to load the dedicated quicksave. Rebind in Controls. "
               "F2 always offers nine manual slots and the quicksave. Memory cards stay separate."))
        mark(&c->quick_save);
    restart_tag(c->skip_intro != L.info.running_skip_intro);
    if (toggle("Skip intro movies", &c->skip_intro,
               ig ? "Start at the title menu, skipping the logos and the opening movie. Takes "
                    "effect the next time the game starts."
                  : "Start at the title menu, skipping the logos and the opening movie."))
        mark(&c->skip_intro);
    section("EXTRAS / EXPERIMENTAL");
    if (toggle("Enable experimental modifiers", &c->extras,
               "Outside the Reborn preset. These upstream options can affect balance and stability."))
        mark(&c->extras);
    ImGui::PushFont(L.f_body, 17 * L.U);
    ImGui::TextColored(ImVec4(1.0f,0.73f,0.35f,1.0f),
                       "%s", tr("Noncanonical options can affect balance and stability."));
    ImGui::PopFont();
    begin_children(c->extras);
    if (toggle("Limit flashing lights", &c->limit_flashes,
               "Reduce flashes from level lights. Movies and demo playback are unchanged."))
        mark(&c->limit_flashes);
    if (toggle("Extra ammunition", &c->extra_ammo,
               "Increase ammo from five pickup types using the AlienReRecomp amounts."))
        mark(&c->extra_ammo);
    if (toggle("Map", &c->automap,
               "Show visited rooms with M or Select + D-pad down."))
        mark(&c->automap);
    if (toggle("Sprint", &c->sprint,
               "Hold Shift to move faster. Assign a controller button in Controls. "
               "Experimental upstream modifier."))
        mark(&c->sprint);
    begin_children(c->sprint);
    float sp = (float)c->sprint_pct;
    if (slider("Sprint speed", &sp, 110, 250, 5, "%.0f%%",
               "Player movement speed while sprinting, relative to running.")) {
        c->sprint_pct = (int)sp;
        mark(&c->sprint_pct);
    }
    end_children();
    if (toggle("Infinite flashlight", &c->infinite_flashlight,
               "The flashlight's battery never runs down. In the original it lasts about 20 "
               "seconds and recharges while switched off. Added by this port."))
        mark(&c->infinite_flashlight);
    static const char *const cpus[] = {"Original (100%)", "150%", "200%", "300%",
                                       "400%"};
    static const int cpv[] = {100, 150, 200, 300, 400};
    int ci = 0;
    for (int i = 0; i < 5; i++)
        if (c->cpu_pct == cpv[i])
            ci = i;
    ImGui::BeginDisabled(c->legacy_60);
    if (choice("Frame rate boost", &ci, cpus, 5,
               "100% uses a fixed CPU budget. Higher settings enable adaptive boost and "
               "change timing, including the frame cap during section loads.")) {
        c->cpu_pct = cpv[ci];
        mark(&c->cpu_pct);
    }
    ImGui::EndDisabled();

    end_children();
    section("ENEMY DAMAGE");
    begin_children(c->extras);
    float ed = (float)c->enemy_damage_pct;
    if (slider("All enemies", &ed, 0, ENEMY_DAMAGE_MAX, 10, "%.0f%%",
               "Damage you take from enemy attacks, relative to the original game; the "
               "difficulty setting still applies on top. Falls, drowning and your own "
               "explosions are not affected. Added by this port.")) {
        c->enemy_damage_pct = (int)ed;
        mark(&c->enemy_damage_pct);
    }
    for (int g = 0; g < DMG_GROUP_COUNT; g++) {
        static char desc[DMG_GROUP_COUNT][320];
        snprintf(desc[g], sizeof desc[g], tr("%s Applied on top of \"All enemies\"."),
                 tr(g_enemy_groups[g].desc));
        float gv = (float)c->enemy_damage_group_pct[g];
        if (slider(g_enemy_groups[g].label, &gv, 0, ENEMY_DAMAGE_MAX, 10, "%.0f%%", desc[g])) {
            c->enemy_damage_group_pct[g] = (int)gv;
            mark(&c->enemy_damage_group_pct[g]);
        }
    }
    end_children();
    ImGui::Dummy(ImVec2(0, 8 * L.U));
    ImGui::EndChild();

    ImRect dr(ImVec2(cr.Min.x, cr.Max.y - desc_h), cr.Max);
    dl->AddLine(ImVec2(dr.Min.x, dr.Min.y), ImVec2(dr.Max.x, dr.Min.y), IM_COL32(104, 230, 120, 40));
    if (!L.desc)
        L.desc = ig ? "Left/right or click to change a setting. Changes apply right away and are "
                      "saved; settings marked \"applies on next start\" need a restart."
                    : "Left/right or click to change a setting. Changes are saved automatically "
                      "and apply when the game starts.";
    description(dl, dr);

    float by = L.S.y - 60 * L.U;
    if (footer_button("RESET TO DEFAULTS", 0, L.S.x * 0.5f - 150 * L.U, by)) {
        Settings d;
        settings_defaults(&d);
        snprintf(d.disc, sizeof d.disc, "%s", c->disc);
        SDL_strlcpy(d.loc_lang, c->loc_lang, sizeof d.loc_lang);
        memcpy(d.key, c->key, sizeof d.key);
        memcpy(d.pad, c->pad, sizeof d.pad);
        memcpy(d.modern_pad, c->modern_pad, sizeof d.modern_pad);
        d.use_modern_pad = c->use_modern_pad;
        d.invert_stick_y = c->invert_stick_y;
        d.mouse_look = c->mouse_look, d.mouse_sens = c->mouse_sens;
        d.stick_direct = c->stick_direct, d.stick_speed = c->stick_speed;
        d.stick_dead_zone = c->stick_dead_zone, d.stick_curve = c->stick_curve;
        bool fs_changed = d.fullscreen != c->fullscreen;
        *c = d;
        *L.saved = d;
        L.dirty = true;
        if (fs_changed)
            SDL_SetWindowFullscreen(L.win, c->fullscreen);
    }
    if (footer_button("BACK", 1, L.S.x * 0.5f + 150 * L.U, by) || nav_back())
        open_page(PAGE_MAIN);
    else if (request_tune) offer_tuning(PAGE_SETTINGS);
}

/* ---- controls page ---- */
SDL_GamepadType pad_type() {
    int n = 0;
    SDL_JoystickID *pads = SDL_GetGamepads(&n);
    SDL_GamepadType t = n > 0 ? SDL_GetGamepadTypeForID(pads[0]) : SDL_GAMEPAD_TYPE_UNKNOWN;
    SDL_free(pads);
    return t;
}

/* one binding cell; returns true when clicked (start capture) */
bool bind_cell(const char *id, const char *text, int row, int col, float x, float w, float y,
               float h, bool capturing, bool fixed, bool *clear) {
    int idx = nav_add(row, col, fixed);
    ImGui::SetCursorScreenPos(ImVec2(x, y));
    ImGui::PushID(id);
    ImGui::BeginDisabled(fixed);
    bool clicked = ImGui::InvisibleButton("cell", ImVec2(w, h));
    ImGui::EndDisabled();
    nav_item_post(idx);
    bool hover = ImGui::IsItemHovered();
    bool hot = !fixed && ((hover && !L.nav_kb) || nav_is(idx));
    clicked |= nav_is(idx) && L.in_accept;
    if (!fixed && hover && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
        *clear = true;
    if (!fixed && nav_is(idx) && L.cap.action < 0 &&
        (pressed(ImGuiKey_Delete, false) || pressed(ImGuiKey_GamepadFaceLeft, false)))
        *clear = true;
    ImGui::PopID();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    ImVec2 a(x, y), b(x + w, y + h);
    ImU32 border = capturing ? C_ACCENT : hot ? IM_COL32(104, 230, 120, 190) : IM_COL32(70, 80, 75, 120);
    dl->AddRectFilled(a, b, capturing ? IM_COL32(104, 230, 120, 40) : hot ? IM_COL32(104, 230, 120, 22) : IM_COL32(12, 16, 14, 200), 4 * L.U);
    dl->AddRect(a, b, border, 4 * L.U, 0, (hot ? 1.5f : 1.0f) * L.U);
    const char *t = tr(capturing ? "press..." : (text && *text ? text : "-"));
    float fs = 17 * L.U;
    ImVec2 ts = text_size(L.f_body, fs, t);
    if (ts.x > w - 8 * L.U) {
        fs *= (w - 8 * L.U) / ts.x;
        ts = text_size(L.f_body, fs, t);
    }
    ImU32 tc = capturing ? C_ACCENT : fixed ? C_DIM : (text && *text) ? (hot ? C_HOT : C_TEXT) : C_FAINT;
    dl->PushClipRect(a, b, true);
    dl->AddText(L.f_body, fs, ImVec2(x + (w - ts.x) * 0.5f, y + (h - fs) * 0.5f), tc, t);
    dl->PopClipRect();
    return clicked && !fixed;
}

void draw_controls(ImDrawList *dl) {
    Settings *c = L.cfg;
    nav_begin();
    ImRect cr = panel(dl, "CONTROLS");
    float desc_h = 76 * L.U;
    ImGui::SetCursorScreenPos(cr.Min);
    ImGui::BeginChild("rows", ImVec2(cr.GetWidth(), cr.GetHeight() - desc_h), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoBackground);
    L.desc = nullptr;

    section("MOUSE");
    if (toggle("Mouse look", &c->mouse_look,
               "The mouse turns the camera directly, without the delay and speed limit of the "
               "game's stick input. Click the game window to capture the mouse; F1 releases "
               "it."))
        mark(&c->mouse_look);
    begin_children(c->mouse_look);
    if (slider("Mouse sensitivity", &c->mouse_sens, 1, 20, 0.5f, "%.1f", "How far the view turns per "
               "mouse movement."))
        mark(&c->mouse_sens);
    end_children();

    section("STICKS");
    if (c->modern_controls && toggle("Reborn gamepad layout", &c->use_modern_pad,
               "Use separate gameplay and menu bindings. Hold LB for weapons or RB for items. Select with the right stick."))
        mark(&c->use_modern_pad);
    if (toggle("Responsive sticks", &c->stick_direct,
               "Both sticks (and the move and look keys) are read directly: no delay, and a "
               "small dead zone instead of 38% of the stick's travel. Off: the game's original "
               "stick handling."))
        mark(&c->stick_direct);
    begin_children(c->stick_direct);
    if (modern_pad_active(c) && toggle("Invert right stick Y", &c->invert_stick_y,
               "By default pushing up looks up. This setting is independent of the original game."))
        mark(&c->invert_stick_y);
    float sdz = (float)c->stick_dead_zone;
    if (slider("Stick dead zone", &sdz, 0, 40, 2, "%.0f%%",
               "How far a stick must move before anything happens. Raise it if the view or "
               "Ripley drifts with the sticks at rest.")) {
        c->stick_dead_zone = (int)sdz;
        mark(&c->stick_dead_zone);
    }
    float ss = (float)c->stick_speed;
    if (slider("Camera stick speed", &ss, 50, 300, 10, "%.0f%%",
               "Turning and looking speed with the camera stick fully pushed, relative to the "
               "game's own (its Turn speed and Look speed options still apply).")) {
        c->stick_speed = (int)ss;
        mark(&c->stick_speed);
    }
    static const char *const curves[STICK_CURVES] = {g_stick_curves[0].name,
                                                     g_stick_curves[1].name,
                                                     g_stick_curves[2].name};
    int sci = c->stick_curve;
    if (choice("Camera stick response", &sci, curves, STICK_CURVES,
               "Linear: speed follows the stick. Smooth and Precise: slower near the centre for "
               "fine aiming, full speed at the edge. Movement is always linear.")) {
        c->stick_curve = sci;
        mark(&c->stick_curve);
    }
    end_children();

    section("BUTTONS");
    float W = ImGui::GetContentRegionAvail().x;
    ImVec2 o = ImGui::GetCursorScreenPos();
    float colx[5] = {o.x + 16 * L.U, o.x + W * 0.30f, o.x + W * 0.46f, o.x + W * 0.62f,
                     o.x + W * 0.79f};
    float cw = W * 0.15f, cw_pad = W * 0.20f, rh = 30 * L.U, gap = 5 * L.U;
    float hs = 15 * L.U;
    dl = ImGui::GetWindowDrawList();
    const char *heads[5] = {"ACTION", "PLAYSTATION", "KEY / MOUSE", "ALTERNATE", "CONTROLLER"};
    for (int i = 0; i < 5; i++)
        dl->AddText(L.f_label, hs, ImVec2(colx[i] + (i >= 2 ? 4 * L.U : 0), o.y), C_DIM, tr(heads[i]));
    float y = o.y + hs + 8 * L.U;
    SDL_GamepadType pt = pad_type();
    char nb[64];
    for (int a = 0; a < ACT_COUNT; a++) {
        if (a >= ACT_INTERACT && !c->modern_controls) continue;
        const ActionInfo &ai = g_actions[a];
        bool row_hot = false;
        float fs = 19 * L.U;
        dl->AddText(L.f_label, fs, ImVec2(colx[0], y + (rh - fs) * 0.5f), C_TEXT, tr(modern_pad_active(c) && a == ACT_CROSS ? "Crouch" :
                modern_pad_active(c) && a == ACT_TRIANGLE ? "Next item" : ai.label));
        dl->AddText(L.f_body, 16 * L.U, ImVec2(colx[1], y + (rh - 16 * L.U) * 0.5f), C_DIM,
                    tr(*ai.pad ? ai.pad : "(port feature)"));
        for (int col = 0; col < 3; col++) {
            char id[32];
            snprintf(id, sizeof id, "%d_%d", a, col);
            bool capturing = L.cap.action == a && L.cap.column == col;
            bool fixed = col == 2 && (ai.stick ||
                (modern_pad_active(c) && a >= ACT_DPAD_UP && a <= ACT_DPAD_RIGHT));
            const char *text = action_label(c, (Action)a, col, pt, nb, sizeof nb);
            bool clear = false;
            if (bind_cell(id, text, 1000 + a, col, colx[2 + col], col == 2 ? cw_pad : cw, y, rh,
                          capturing, fixed, &clear) &&
                L.cap.action < 0) {
                L.cap.action = a;
                L.cap.column = col;
                L.cap.started = SDL_GetTicks();
            }
            if (ImGui::IsItemHovered() || nav_is((int)L.nav_items.size() - 1))
                row_hot = true;
            if (clear) {
                if (col < 2) {
                    c->key[a][col] = 0;
                    mark(&c->key[a][col]);
                } else {
                    controller_bindings(c)[a] = -1;
                    mark(&controller_bindings(c)[a]);
                }
            }
        }
        if (row_hot)
            L.desc = "Click a box and press the key, mouse button or controller button to use. "
                     "Right-click or Delete clears it.";
        y += rh + gap;
    }
    ImGui::SetCursorScreenPos(ImVec2(o.x, y));
    ImGui::Dummy(ImVec2(W, 8 * L.U));
    ImGui::EndChild();

    ImRect dr(ImVec2(cr.Min.x, cr.Max.y - desc_h), cr.Max);
    dl = ImGui::GetWindowDrawList();
    dl->AddLine(ImVec2(dr.Min.x, dr.Min.y), ImVec2(dr.Max.x, dr.Min.y), IM_COL32(104, 230, 120, 40));
    if (!L.desc)
        L.desc = "Controller sticks always drive the PlayStation analog sticks. Clicking a stick "
                 "bound to Sprint keeps sprinting until the left stick returns to centre.";
    description(dl, dr);

    float by = L.S.y - 60 * L.U;
    if (footer_button("RESET CONTROLS", 0, L.S.x * 0.5f - 150 * L.U, by)) {
        Settings d;
        settings_defaults(&d);
        if (c->modern_controls) settings_preset(&d, PRESET_LEGACY);
        memcpy(c->key, d.key, sizeof c->key);
        memcpy(controller_bindings(c), modern_pad_active(c)
                   ? d.modern_pad : d.pad, sizeof c->pad);
        c->invert_stick_y = false;
        c->mouse_look = d.mouse_look, c->mouse_sens = d.mouse_sens;
        c->stick_direct = d.stick_direct, c->stick_speed = d.stick_speed;
        c->stick_dead_zone = d.stick_dead_zone, c->stick_curve = d.stick_curve;
        memcpy(L.saved->key, c->key, sizeof c->key);
        memcpy(L.saved->pad, c->pad, sizeof c->pad);
        memcpy(L.saved->modern_pad, c->modern_pad, sizeof c->modern_pad);
        L.saved->invert_stick_y = c->invert_stick_y;
        L.saved->mouse_look = c->mouse_look;
        L.saved->mouse_sens = c->mouse_sens;
        L.saved->stick_direct = c->stick_direct;
        L.saved->stick_speed = c->stick_speed;
        L.saved->stick_dead_zone = c->stick_dead_zone;
        L.saved->stick_curve = c->stick_curve;
        L.dirty = true;
    }
    if ((footer_button("BACK", 1, L.S.x * 0.5f + 150 * L.U, by) || nav_back()) && L.cap.action < 0)
        open_page(PAGE_MAIN);
}

void draw_capture_overlay(ImDrawList *dl) {
    if (L.cap.action < 0)
        return;
    dl->AddRectFilled(ImVec2(0, 0), L.S, IM_COL32(0, 0, 0, 150));
    float w = 560 * L.U, h = 150 * L.U;
    ImVec2 p0((L.S.x - w) * 0.5f, (L.S.y - h) * 0.5f), p1(p0.x + w, p0.y + h);
    dl->AddRectFilled(p0, p1, IM_COL32(8, 12, 10, 245), 6 * L.U);
    dl->AddRect(p0, p1, C_ACCENT, 6 * L.U, 0, 1.5f * L.U);
    char t[128];
    snprintf(t, sizeof t, "%s", tr(g_actions[L.cap.action].label));
    text_spaced(dl, L.f_title, 28 * L.U, L.S.x * 0.5f, p0.y + 22 * L.U, C_HOT, t, 2 * L.U);
    const char *m = tr(L.cap.column == 2 ? "Press a controller button or trigger"
                                      : "Press a key or mouse button");
    float fs = 19 * L.U;
    float mw = text_size(L.f_body, fs, m).x;
    dl->AddText(L.f_body, fs, ImVec2(L.S.x * 0.5f - mw * 0.5f, p0.y + 70 * L.U), C_TEXT, m);
    const char *m2 = tr("Esc to cancel  -  Delete to clear");
    float mw2 = text_size(L.f_body, 16 * L.U, m2).x;
    dl->AddText(L.f_body, 16 * L.U, ImVec2(L.S.x * 0.5f - mw2 * 0.5f, p0.y + 104 * L.U), C_DIM, m2);
}

/* Binding capture sees raw SDL events before ImGui. Returns true if the
 * event was consumed. */
bool capture_event(const SDL_Event &e) {
    if (L.cap.action < 0)
        return false;
    Settings *c = L.cfg;
    int a = L.cap.action, col = L.cap.column;
    auto finish = [&]() { L.cap.action = -1; };
    auto bind_key = [&](int code) {
        for (int o = 0; o < ACT_COUNT; o++)       /* one action per key */
            for (int k = 0; k < KEY_SLOTS; k++)
                if (c->key[o][k] == code && !(o == a && k == col)) {
                    c->key[o][k] = 0;
                    mark(&c->key[o][k]);
                }
        c->key[a][col] = code;
        mark(&c->key[a][col]);
        finish();
    };
    auto bind_pad = [&](int code) {
        for (int o = 0; o < ACT_COUNT; o++)
            if (controller_bindings(c)[o] == code && o != a) {
                controller_bindings(c)[o] = -1;
                mark(&controller_bindings(c)[o]);
            }
        controller_bindings(c)[a] = code;
        mark(&controller_bindings(c)[a]);
        finish();
    };
    switch (e.type) {
    case SDL_EVENT_KEY_DOWN:
        if (e.key.repeat)
            return true;
        if (e.key.scancode == SDL_SCANCODE_F1 || e.key.scancode == SDL_SCANCODE_F2 ||
            e.key.scancode == SDL_SCANCODE_F11 || e.key.scancode == SDL_SCANCODE_F12)
            return true; /* fixed port keys: mouse release, overlay, fullscreen, screenshot */
        if (e.key.scancode == SDL_SCANCODE_ESCAPE) {
            finish();
        } else if (e.key.scancode == SDL_SCANCODE_DELETE) {
            if (col < 2) {
                c->key[a][col] = 0;
                mark(&c->key[a][col]);
            } else {
                controller_bindings(c)[a] = -1;
                mark(&controller_bindings(c)[a]);
            }
            finish();
        } else if (col < 2) {
            bind_key((int)e.key.scancode);
        }
        return true;
    case SDL_EVENT_MOUSE_WHEEL:
        if (col < 2 && e.wheel.y != 0) {
            bool up = (e.wheel.y > 0) != (e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED);
            bind_key(up ? BIND_WHEEL_UP : BIND_WHEEL_DOWN);
        }
        return true;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (col < 2 && e.button.button >= 1 && e.button.button <= 5)
            bind_key(BIND_MOUSE + e.button.button);
        else
            finish();
        return true;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        if (col == 2 && SDL_GetTicks() - L.cap.started > 150)
            bind_pad(e.gbutton.button);
        return true;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (col == 2 && e.gaxis.value > 20000) {
            if (e.gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER)
                bind_pad(PAD_TRIGGER_L);
            else if (e.gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)
                bind_pad(PAD_TRIGGER_R);
        }
        return true;
    case SDL_EVENT_KEY_UP:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        /* releases still reach ImGui: the key that started the capture
         * (Enter) would otherwise stay held there and swallow its next press */
        return false;
    default:
        return false;
    }
}

const char *find_font(const char *const *paths) {
    for (; *paths; paths++)
        if (SDL_GetPathInfo(*paths, nullptr))
            return *paths;
    return nullptr;
}

#if defined(__linux__)
/* font file fontconfig picks for a pattern ("" if fc-match is missing) */
std::string fc_match(const char *pattern) {
    std::string cmd = std::string("fc-match -f '%{file}' '") + pattern + "' 2>/dev/null";
    std::string out;
    if (FILE *f = popen(cmd.c_str(), "r")) {
        char buf[512];
        while (fgets(buf, sizeof buf, f))
            out += buf;
        pclose(f);
    }
    bool ttf = out.size() > 4 && (out.compare(out.size() - 4, 4, ".ttf") == 0 ||
                                  out.compare(out.size() - 4, 4, ".otf") == 0);
    return ttf ? out : std::string();
}
#endif

void load_fonts() {
    ImGuiIO &io = ImGui::GetIO();
    static const char *const mac_title[] = {"/System/Library/Fonts/Supplemental/DIN Condensed Bold.ttf",
                                            "/System/Library/Fonts/Supplemental/Futura.ttc", nullptr};
    static const char *const mac_label[] = {"/System/Library/Fonts/Supplemental/DIN Alternate Bold.ttf",
                                            "/System/Library/Fonts/Avenir Next.ttc", nullptr};
    static const char *const mac_body[] = {"/System/Library/Fonts/Helvetica.ttc",
                                           "/System/Library/Fonts/HelveticaNeue.ttc", nullptr};
    const char *const *title = mac_title, *const *label = mac_label, *const *body = mac_body;
    const char *p;
    static const ImWchar ranges[] = {0x20,0xff, 0x100,0x24f, 0x400,0x52f, 0x2000,0x206f, 0};
    ImFont *def = io.Fonts->AddFontDefault();
#ifdef _WIN32
    /* Bahnschrift (Windows 10+) is a DIN typeface like the macOS fonts */
    const char *windir = SDL_getenv("WINDIR");
    static std::string wf[3];
    wf[0] = std::string(windir ? windir : "C:\\Windows") + "\\Fonts\\bahnschrift.ttf";
    wf[1] = std::string(windir ? windir : "C:\\Windows") + "\\Fonts\\segoeuib.ttf";
    wf[2] = std::string(windir ? windir : "C:\\Windows") + "\\Fonts\\segoeui.ttf";
    const char *const wtitle[] = {wf[0].c_str(), wf[1].c_str(), nullptr};
    const char *const wbody[] = {wf[2].c_str(), nullptr};
    title = wtitle;
    label = wtitle;
    body = wbody;
#elif defined(__linux__)
    /* common font packages (Debian/Ubuntu, Fedora, Arch layouts), then
     * whatever fontconfig picks */
    static const char *lx_title[] = {
        "/usr/share/fonts/truetype/dejavu/DejaVuSansCondensed-Bold.ttf",
        "/usr/share/fonts/dejavu-sans-fonts/DejaVuSansCondensed-Bold.ttf",
        "/usr/share/fonts/TTF/DejaVuSansCondensed-Bold.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf",
        "/usr/share/fonts/google-noto/NotoSans-Bold.ttf",
        "/usr/share/fonts/noto/NotoSans-Bold.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf",
        nullptr, nullptr};
    static const char *lx_body[] = {
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/google-noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
        nullptr, nullptr};
    static std::string fc_bold = fc_match("sans:bold"), fc_regular = fc_match("sans");
    lx_title[sizeof lx_title / sizeof lx_title[0] - 2] = fc_bold.empty() ? nullptr : fc_bold.c_str();
    lx_body[sizeof lx_body / sizeof lx_body[0] - 2] = fc_regular.empty() ? nullptr : fc_regular.c_str();
    title = lx_title;
    label = lx_title;
    body = lx_body;
#endif
    L.f_title = (p = find_font(title)) ? io.Fonts->AddFontFromFileTTF(p, 20.0f, nullptr, ranges) : def;
    L.f_label = (p = find_font(label)) ? io.Fonts->AddFontFromFileTTF(p, 20.0f, nullptr, ranges) : def;
    L.f_body = (p = find_font(body)) ? io.Fonts->AddFontFromFileTTF(p, 20.0f, nullptr, ranges) : def;
    if (!L.f_title) L.f_title = def;
    if (!L.f_label) L.f_label = def;
    if (!L.f_body) L.f_body = def;
}

void style() {
    ImGuiStyle &s = ImGui::GetStyle();
    ImGui::StyleColorsDark(&s);
    s.WindowPadding = ImVec2(0, 0);
    s.WindowBorderSize = 0;
    s.ChildBorderSize = 0;
    s.ItemSpacing = ImVec2(0, 4);
    s.ScrollbarSize = 10;
    s.ScrollbarRounding = 4;
    s.Colors[ImGuiCol_WindowBg] = ImVec4(0, 0, 0, 0);
    s.Colors[ImGuiCol_NavCursor] = ImVec4(0, 0, 0, 0);
    s.Colors[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
    s.Colors[ImGuiCol_ScrollbarGrab] = ImVec4(0.41f, 0.90f, 0.47f, 0.35f);
    s.Colors[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.41f, 0.90f, 0.47f, 0.6f);
    s.Colors[ImGuiCol_ScrollbarGrabActive] = ImVec4(0.41f, 0.90f, 0.47f, 0.8f);
    s.DisabledAlpha = 1.0f; /* rows draw their own disabled look */
}

/* ImGui context, style, fonts and backends for a window and GPU device */
void imgui_setup(SDL_Window *win, SDL_GPUDevice *dev, SDL_GPUTextureFormat fmt) {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    /* keyboard/controller navigation is handled by the pages themselves */
    style();
    load_fonts();
    ImGui_ImplSDL3_InitForSDLGPU(win);
    ImGui_ImplSDLGPU3_InitInfo ii = {};
    ii.Device = dev;
    ii.ColorTargetFormat = fmt;
    ii.MSAASamples = SDL_GPU_SAMPLECOUNT_1;
    ImGui_ImplSDLGPU3_Init(&ii);
}

void frame() {
    host.update(L.cfg->loc_lang);
    ImGuiIO &io = ImGui::GetIO();
    L.S = io.DisplaySize;
    L.U = fmaxf(0.5f, fminf(L.S.y / 720.0f, L.S.x / 1100.0f));
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(L.S);
    ImGuiWindowFlags wf = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                          ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
                          ImGuiWindowFlags_NoScrollbar;
    wf |= ImGuiWindowFlags_NoNav;
    ImGui::Begin("launcher", nullptr, wf);
    ImDrawList *bg = ImGui::GetBackgroundDrawList();
    if (L.ingame) render_calibration(L.calibrating);
    if (L.ingame && L.calibrating) {
        draw_calibration(ImGui::GetWindowDrawList());
        ImGui::End();
        return;
    }
    if (L.ingame) {
        /* the paused game stays visible behind the menu */
        bg->AddRectFilled(ImVec2(0, 0), L.S, IM_COL32(0, 0, 0, L.page == PAGE_MAIN ? 165 : 185));
    } else {
        background(bg);
        if (L.page != PAGE_MAIN)
            bg->AddRectFilled(ImVec2(0, 0), L.S, IM_COL32(0, 0, 0, 120));
    }
    ImDrawList *dl = ImGui::GetWindowDrawList();
    switch (L.page) {
    case PAGE_MAIN: L.ingame ? draw_pause(dl) : draw_main(dl); break;
    case PAGE_MODES: draw_modes(dl); break;
    case PAGE_SLOTS: draw_slots(dl); break;
    case PAGE_SETTINGS: draw_settings(dl); break;
    case PAGE_TUNE: draw_tuning(dl); break;
    case PAGE_CONTROLS: draw_controls(dl); break;
    case PAGE_QUIT: draw_quit(dl); break;
    }
    draw_capture_overlay(ImGui::GetForegroundDrawList());
    ImGui::End();
}

/* Render the current draw data into an offscreen texture of the swapchain
 * format and write it as PNG (UI screenshots for testing/docs). */
void write_shot(ImDrawData *dd, SDL_GPUTextureFormat fmt) {
    int w = (int)(dd->DisplaySize.x * dd->FramebufferScale.x);
    int h = (int)(dd->DisplaySize.y * dd->FramebufferScale.y);
    SDL_GPUTextureCreateInfo ti = {};
    ti.type = SDL_GPU_TEXTURETYPE_2D;
    ti.format = fmt;
    ti.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    ti.width = (Uint32)w;
    ti.height = (Uint32)h;
    ti.layer_count_or_depth = 1;
    ti.num_levels = 1;
    SDL_GPUTexture *t = SDL_CreateGPUTexture(L.dev, &ti);
    SDL_GPUTransferBufferCreateInfo bi = {};
    bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    bi.size = (Uint32)(w * h * 4);
    SDL_GPUTransferBuffer *tb = SDL_CreateGPUTransferBuffer(L.dev, &bi);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(L.dev);
    ImGui_ImplSDLGPU3_PrepareDrawData(dd, cmd);
    SDL_GPUColorTargetInfo ct = {};
    ct.texture = t;
    ct.clear_color = SDL_FColor{0.024f, 0.031f, 0.031f, 1.0f};
    ct.load_op = SDL_GPU_LOADOP_CLEAR;
    ct.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &ct, 1, nullptr);
    ImGui_ImplSDLGPU3_RenderDrawData(dd, cmd, rp);
    SDL_EndGPURenderPass(rp);
    SDL_GPUCopyPass *cp = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion reg = {};
    reg.texture = t;
    reg.w = (Uint32)w;
    reg.h = (Uint32)h;
    reg.d = 1;
    SDL_GPUTextureTransferInfo dst = {};
    dst.transfer_buffer = tb;
    SDL_DownloadFromGPUTexture(cp, &reg, &dst);
    SDL_EndGPUCopyPass(cp);
    SDL_GPUFence *f = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    SDL_WaitForGPUFences(L.dev, true, &f, 1);
    SDL_ReleaseGPUFence(L.dev, f);
    const uint8_t *px = (const uint8_t *)SDL_MapGPUTransferBuffer(L.dev, tb, false);
    bool bgra = fmt == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
    uint8_t *rgb = (uint8_t *)malloc((size_t)w * (size_t)h * 3);
    for (int i = 0; i < w * h; i++) {
        rgb[i * 3 + 0] = px[i * 4 + (bgra ? 2 : 0)];
        rgb[i * 3 + 1] = px[i * 4 + 1];
        rgb[i * 3 + 2] = px[i * 4 + (bgra ? 0 : 2)];
    }
    SDL_UnmapGPUTransferBuffer(L.dev, tb);
    png_write_rgb(L.shot_path, rgb, w, h);
    free(rgb);
    SDL_ReleaseGPUTransferBuffer(L.dev, tb);
    SDL_ReleaseGPUTexture(L.dev, t);
}

/* Feed one scripted key press every few frames (down, then up). */
void run_script() {
    if (L.script_pos >= L.script.size())
        return;
    int t = L.script_tick++ % 4;
    if (t != 0 && t != 1)
        return;
    SDL_Event e;
    SDL_zero(e);
    e.type = t == 0 ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    e.key.windowID = SDL_GetWindowID(L.win);
    e.key.scancode = L.script[L.script_pos];
    e.key.key = SDL_GetKeyFromScancode(e.key.scancode, SDL_KMOD_NONE, false);
    e.key.down = t == 0;
    if (!SDL_PushEvent(&e))
        SDL_Log("launcher: key event rejected: %s", SDL_GetError());
    if (t == 1)
        L.script_pos++;
}

/* Alt+Enter / F11 / Cmd+Ctrl+F: toggle fullscreen (saved like the Settings toggle) */
bool fullscreen_key(const SDL_Event &e) {
    if (e.type != SDL_EVENT_KEY_DOWN || !input_fullscreen_key(&e.key))
        return false;
    if (SDL_SetWindowFullscreen(L.win, !L.cfg->fullscreen)) {
        L.cfg->fullscreen = !L.cfg->fullscreen;
        mark(&L.cfg->fullscreen);
    }
    return true;
}

} // namespace

extern "C" void launcher_debug_keys(const char *list) {
    char buf[1024];
    snprintf(buf, sizeof buf, "%s", list);
    for (char *tok = strtok(buf, ","); tok; tok = strtok(nullptr, ",")) {
        SDL_Scancode sc = SDL_GetScancodeFromName(tok);
        if (sc != SDL_SCANCODE_UNKNOWN)
            L.script.push_back(sc);
        else
            SDL_Log("launcher: unknown key '%s' in script", tok);
    }
}

extern "C" void launcher_debug_shot(const char *path, const char *page) {
    if (page && !strcmp(page, "start")) {
        L.auto_start = true;
        return;
    }
    L.shot_path = path;
    L.page = !page ? PAGE_MAIN : !strcmp(page, "modes") ? PAGE_MODES
             : !strcmp(page, "settings") ? PAGE_SETTINGS
             : !strcmp(page, "controls")                   ? PAGE_CONTROLS
                                                           : PAGE_MAIN;
}

extern "C" bool launcher_run(SDL_Window *win, Settings *cfg, Settings *saved, const char *path) {
    L.win = win;
    L.cfg = cfg;
    L.saved = saved;
    L.path = path;
    L.result = -1;
    SDL_PathInfo file;
    L.first_run = !SDL_GetPathInfo(path, &file) && !L.auto_start && L.script.empty();
    if (!L.shot_path)
        L.page = L.first_run ? PAGE_MODES : PAGE_MAIN;
    L.menu_sel = 0;

    L.dev = render_create_device();
    if (!L.dev || !SDL_ClaimWindowForGPUDevice(L.dev, win)) {
        SDL_Log("launcher: GPU device unavailable: %s", SDL_GetError());
        if (L.dev)
            SDL_DestroyGPUDevice(L.dev);
        L.dev = nullptr;
        platform_show_gpu_error(win);
        return false;
    }
    SDL_SetGPUSwapchainParameters(L.dev, win, SDL_GPU_SWAPCHAINCOMPOSITION_SDR,
                                  SDL_GPU_PRESENTMODE_VSYNC);
    imgui_setup(win, L.dev, SDL_GetGPUSwapchainTextureFormat(L.dev, win));

    if (cfg->fullscreen)
        SDL_SetWindowFullscreen(win, true);
    load_art();
    check_disc();
    if (L.disc != DISC_OK)
        L.menu_sel = 1; /* "select disc image" */
    save_if_dirty();

    while (L.result < 0) {
        bool repaint = !tuning.child;
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if ((e.type >= SDL_EVENT_WINDOW_FIRST && e.type <= SDL_EVENT_WINDOW_LAST) ||
                e.type == SDL_EVENT_MOUSE_MOTION || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
                e.type == SDL_EVENT_MOUSE_BUTTON_UP)
                repaint = true;
            if (e.type == SDL_EVENT_QUIT ||
                (e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && e.window.windowID == SDL_GetWindowID(win)))
                L.result = 0;
            if (capture_event(e))
                continue;
            if (fullscreen_key(e))
                continue;
            ImGui_ImplSDL3_ProcessEvent(&e);
        }
        if (L.cap.action >= 0 && SDL_GetTicks() - L.cap.started > 8000)
            L.cap.action = -1; /* stale capture (e.g. no controller) */
        poll_picked();
        if (L.offer_after_disc && L.disc == DISC_OK && L.page == PAGE_MAIN) {
            L.offer_after_disc = false;
            if (tune_available()) offer_tuning(PAGE_MAIN);
        }
        if (L.result >= 0) break;
        if (tuning.child) {
            const int trial = tuning.trials, scene = tuning.scene;
            const float progress = tuning.fraction;
            tuning.poll(*L.cfg);
            repaint |= trial != tuning.trials || scene != tuning.scene || progress != tuning.fraction;
            SDL_Delay(40);
        }
        if (SDL_GetWindowFlags(win) & SDL_WINDOW_MINIMIZED) {
            SDL_Delay(16);
            continue;
        }
        ImGui_ImplSDLGPU3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        frame();
        ImGui::Render();
        ImDrawData *dd = ImGui::GetDrawData();
        // Let scripted releases and cancellation through while Apply waits
        // for an actual measurement. Physical input is never gated here.
        if (!tuning.child || L.script_tick % 4 == 1 ||
            (L.script_pos < L.script.size() && L.script[L.script_pos] == SDL_SCANCODE_ESCAPE))
            run_script();
        bool script_done = !tuning.child && L.script_pos >= L.script.size();
        if ((L.shot_path || L.auto_start) && script_done && ++L.shot_frames == 6) {
            if (L.shot_path)
                write_shot(dd, SDL_GetGPUSwapchainTextureFormat(L.dev, win));
            L.result = L.auto_start && L.disc == DISC_OK ? 1 : 0;
        }
        // The probe shares the GPU with this window. Keep polling controls
        // but don't resubmit an identical progress screen between updates.
        if (tuning.child && !repaint) continue;
        SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(L.dev);
        SDL_GPUTexture *sw = nullptr;
        SDL_WaitAndAcquireGPUSwapchainTexture(cmd, win, &sw, nullptr, nullptr);
        if (sw && dd->DisplaySize.x > 0 && dd->DisplaySize.y > 0) {
            ImGui_ImplSDLGPU3_PrepareDrawData(dd, cmd);
            SDL_GPUColorTargetInfo ct = {};
            ct.texture = sw;
            ct.clear_color = SDL_FColor{0.024f, 0.031f, 0.031f, 1.0f};
            ct.load_op = SDL_GPU_LOADOP_CLEAR;
            ct.store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &ct, 1, nullptr);
            ImGui_ImplSDLGPU3_RenderDrawData(dd, cmd, rp);
            SDL_EndGPURenderPass(rp);
        }
        SDL_SubmitGPUCommandBuffer(cmd);
    }
    tuning.stop();
    save_if_dirty();

    SDL_WaitForGPUIdle(L.dev);
    if (L.art)
        SDL_ReleaseGPUTexture(L.dev, L.art);
    L.art = nullptr;
    ImGui_ImplSDLGPU3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_ReleaseWindowFromGPUDevice(L.dev, win);
    SDL_DestroyGPUDevice(L.dev);
    L.dev = nullptr;
    return L.result > 0;
}

extern "C" bool launcher_auriga_selected(void) { return L.result == 2; }

/* ---- in-game overlay ---- */

extern "C" bool overlay_open(SDL_Window *win, SDL_GPUDevice *dev, SDL_GPUTextureFormat fmt,
                             Settings *cfg, Settings *saved, const char *path,
                             const OverlayInfo *info) {
    if (!win || !dev || fmt == SDL_GPU_TEXTUREFORMAT_INVALID)
        return false;
    L.win = win;
    L.dev = dev;
    L.cfg = cfg;
    L.saved = saved;
    L.path = path;
    L.info = *info;
    if (!L.imgui_ready) {
        /* created on first use and kept for the rest of the run */
        imgui_setup(win, dev, fmt);
        L.imgui_ready = true;
    }
    // Interactive only. Reopen pads after a toast or a previous F2 session.
    ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_AutoAll);
    ImGuiIO &io = ImGui::GetIO();
    io.ClearInputKeys();
    io.ClearInputMouse();
    L.ingame = true;
    L.calibrating=false;
    L.page = PAGE_MAIN;
    L.menu_sel = 0;
    L.quit_sel = 0;
    L.nav_items.clear();
    L.nav_prev.clear();
    L.nav_kb = false;
    L.cap.action = -1;
    L.tag = nullptr;
    L.pad_blocked = true;
    L.overlay_result = OVERLAY_OPEN;
    return true;
}

extern "C" void overlay_event(const SDL_Event *ev) {
    if (!L.ingame)
        return;
    const SDL_Event &e = *ev;
    if (capture_event(e))
        return;
    if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.scancode == SDL_SCANCODE_F2) {
        L.overlay_result = OVERLAY_RESUME;
        return;
    }
    if (fullscreen_key(e))
        return;
    ImGui_ImplSDL3_ProcessEvent(&e);
}

extern "C" int overlay_update(void) {
    if (!L.ingame)
        return OVERLAY_RESUME;
    if (L.cap.action >= 0 && SDL_GetTicks() - L.cap.started > 8000)
        L.cap.action = -1; /* stale capture (e.g. no controller) */
    ImGui_ImplSDLGPU3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    if (L.pad_blocked) {
        bool held = false;
        for (int k = ImGuiKey_GamepadStart; k <= ImGuiKey_GamepadRStickDown; k++)
            held |= ImGui::IsKeyDown((ImGuiKey)k);
        L.pad_blocked = held;
    }
    if (L.cap.action < 0 && pressed(ImGuiKey_GamepadStart, false))
        L.overlay_result = OVERLAY_RESUME;
    frame();
    ImGui::Render();
    if (L.overlay_result != OVERLAY_OPEN)
        save_if_dirty();
    return L.overlay_result;
}

extern "C" void overlay_render(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *target, int w, int h) {
    (void)w, (void)h;
    if (!L.ingame || !L.imgui_ready)
        return;
    ImDrawData *dd = ImGui::GetDrawData();
    if (!dd || dd->DisplaySize.x <= 0 || dd->DisplaySize.y <= 0)
        return;
    ImGui_ImplSDLGPU3_PrepareDrawData(dd, cmd);
    SDL_GPUColorTargetInfo ct = {};
    ct.texture = target;
    ct.load_op = SDL_GPU_LOADOP_LOAD; /* on top of the game image */
    ct.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &ct, 1, nullptr);
    ImGui_ImplSDLGPU3_RenderDrawData(dd, cmd, rp);
    SDL_EndGPURenderPass(rp);
}

extern "C" int overlay_selected_slot(void) { return L.slot; }
extern "C" bool overlay_previous_save(void) { return L.previous; }

extern "C" void overlay_close(void) {
    if (!L.ingame)
        return;
    save_if_dirty();
    L.cap.action = -1;
    release_preview();
    L.slots.clear();
    ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual);
    L.ingame = false;
}

/* ---- in-game messages (toast) ---- */

static struct {
    char text[320];
    bool error;
    Uint64 shown, until;
} T;

extern "C" void toast_state(char *text, size_t cap, const char *lang, int slot, bool save, bool ok, const char *reason) {
    host.update(lang);
    const char *action = ok ? (save ? tr("Game saved") : tr("Game loaded")) : state_error(reason);
    if (slot > 0) {
        char label[80];
        snprintf(label, sizeof label, tr("SLOT  %02d"), slot);
        snprintf(text, cap, "%s — %s", label, action);
    } else {
        snprintf(text, cap, "%s — %s", tr("QUICKSAVE"), action);
    }
}
extern "C" void toast_prepare(SDL_Window *win, SDL_GPUDevice *dev, SDL_GPUTextureFormat fmt) {
    if (L.imgui_ready || !win || !dev || fmt == SDL_GPU_TEXTUREFORMAT_INVALID)
        return;
    imgui_setup(win, dev, fmt);
    // Messages and the automap never navigate. SDL3's ImGui backend
    // polls all pads even with gamepad navigation disabled. This could
    // block the game thread on the Deck's background HID watchdog.
    ImGui_ImplSDL3_SetGamepadMode(ImGui_ImplSDL3_GamepadMode_Manual);
    L.imgui_ready = true;
}

extern "C" void toast_show(SDL_Window *win, SDL_GPUDevice *dev, SDL_GPUTextureFormat fmt,
                           const char *text, bool error) {
    toast_prepare(win, dev, fmt);
    if (!L.imgui_ready)
        return;
    snprintf(T.text, sizeof T.text, "%s", text);
    T.error = error;
    T.shown = SDL_GetTicks();
    T.until = T.shown + (error ? 3500 : 1800);
}

/* world units from the top of the screen to the bottom */
static const float MAP_VIEW_UNITS = 2400.0f;

static void draw_map(ImDrawList *dl, ImVec2 S, const AutomapView *m) {
    float U = S.y / 720.0f, scale = S.y / MAP_VIEW_UNITS;
    ImVec2 c(S.x * 0.5f, S.y * 0.5f);
    dl->AddRectFilled(ImVec2(0, 0), S, IM_COL32(0, 0, 0, 255));
    for (int i = 0; i < m->nsegs; i++) {
        const AutomapSeg &s = m->segs[i];
        dl->AddLine(ImVec2(c.x + (s.x0 - m->x) * scale, c.y + (s.z0 - m->z) * scale),
                    ImVec2(c.x + (s.x1 - m->x) * scale, c.y + (s.z1 - m->z) * scale),
                    C_ACCENT, 1.5f * U);
    }
    /* the player: a fixed marker whose tip points at their position */
    float w = 9 * U, h = 16 * U;
    dl->AddTriangleFilled(ImVec2(c.x - w, c.y - h), ImVec2(c.x + w, c.y - h), c,
                          IM_COL32(255, 255, 255, 255));
}

extern "C" bool toast_frame(const AutomapView *map) {
    if (L.ingame || !L.imgui_ready)
        return false;
    Uint64 now = SDL_GetTicks();
    if (T.until && now >= T.until)
        T.until = 0;
    if (!T.until && !map)
        return false;
    /* drawn over the game: leave the mouse cursor (captured for mouse
     * look) alone */
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    ImGui_ImplSDLGPU3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    io.ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
    ImVec2 S = io.DisplaySize;
    ImDrawList *dl = ImGui::GetForegroundDrawList();
    if (map)
        draw_map(dl, S, map);
    if (!T.until) {
        ImGui::Render();
        return true;
    }
    float U = fmaxf(0.5f, fminf(S.y / 720.0f, S.x / 1100.0f));
    /* fade in and out */
    float a = fminf(1.0f, fminf((float)(now - T.shown) / 120.0f, (float)(T.until - now) / 400.0f));
    float fs = 21 * U, pad = 14 * U;
    ImVec2 ts = text_size(L.f_label, fs, T.text);
    ImVec2 p0(28 * U, S.y - 36 * U - ts.y - pad * 2), p1(p0.x + ts.x + pad * 2 + 10 * U, S.y - 36 * U);
    ImU32 edge = T.error ? C_WARN : C_ACCENT;
    dl->AddRectFilled(p0, p1, IM_COL32(4, 7, 6, (int)(225 * a)), 6 * U);
    dl->AddRectFilled(p0, ImVec2(p0.x + 4 * U, p1.y), (edge & 0x00FFFFFF) | ((ImU32)(255 * a) << 24),
                      6 * U, ImDrawFlags_RoundCornersLeft);
    dl->AddText(L.f_label, fs, ImVec2(p0.x + pad + 10 * U, p0.y + pad),
                (C_TEXT & 0x00FFFFFF) | ((ImU32)(255 * a) << 24), T.text);
    ImGui::Render();
    return true;
}

extern "C" void toast_render(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *target, int w, int h) {
    (void)w, (void)h;
    if (!L.imgui_ready)
        return;
    ImDrawData *dd = ImGui::GetDrawData();
    if (!dd || dd->DisplaySize.x <= 0 || dd->DisplaySize.y <= 0)
        return;
    ImGui_ImplSDLGPU3_PrepareDrawData(dd, cmd);
    SDL_GPUColorTargetInfo ct = {};
    ct.texture = target;
    ct.load_op = SDL_GPU_LOADOP_LOAD;
    ct.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass *rp = SDL_BeginGPURenderPass(cmd, &ct, 1, nullptr);
    ImGui_ImplSDLGPU3_RenderDrawData(dd, cmd, rp);
    SDL_EndGPURenderPass(rp);
}
