/*
 * Stage 5: HD UTF-8 Typography & Dynamic Button Icon Overlay Renderer.
 *
 * Intercepts ALIEN.BIN's 0x8002F364 (draw_text_rgb) and 0x8002F2E4
 * (measure_text_width), resolves localized UTF-8 strings via LocEngine,
 * tokenizes {BTN_*} / PS1 icon bytes (0x18..0x1B) into UiIconId glyphs,
 * and renders razor-sharp TrueType text + HiDPI icons onto the display
 * target at native output resolution.
 */
#pragma once

#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stdint.h>

#include "../runtime/loc_engine.h"

#ifdef __cplusplus
extern "C" {
#endif

extern bool g_hd_text_enabled;
extern char g_hd_text_lang[16];     /* "en", "ru", "de", "fr", "es", "it" */
extern LocPlatform g_hd_text_plat;  /* PC / Xbox / DualSense / Switch */
extern bool g_trace_hud_layout;     /* headless frame and inset checks */
extern bool g_hd_text_trace;        /* diagnostic logging of text calls */

/* Asset discovery (localization/locales, localization/fonts, ui_design/atlas) */
bool hd_text_init_locale(const char *lang_code, LocPlatform plat);
struct Settings;
void hd_text_gamepad_icons(const struct Settings *settings);
void hd_text_shutdown_locale(void);
void hd_text_scan_loaded_banks(void);

/* GPU resource lifecycle (called from gpu_hw.c render_init / render_shutdown) */
bool hd_text_needs_gpu(void);
bool hd_text_gpu_init(SDL_GPUDevice *dev, SDL_GPUTextureFormat off_fmt,
                      SDL_GPUTextureFormat win_fmt, SDL_GPUSampler *linear_sampler);
void hd_text_gpu_shutdown(SDL_GPUDevice *dev);

/* Guest hooks called from native.c (0x80030134, 0x8002F364, 0x8002F2E4) */
void hd_text_on_tuk_fixup(uint32_t bank_base, uint16_t count, const uint32_t *guest_ptrs,
                          const char *(*read_cstr)(uint32_t addr, char *buf, size_t cap));
const char *hd_text_resolve_guest(uint32_t guest_ptr, char *fallback_buf, size_t fallback_cap);
int hd_text_measure_virtual(const char *utf8, int font_id);
void hd_text_queue(const char *utf8, int align, int x, int y,
                   int font_id, int blend_mode, uint32_t psx_rgb,
                   int *out_final_x, int *out_final_y);

/* Frame synchronization: called from gpu.c on GP1(05) display flip */
bool hd_text_menu_cursor(int y);
void hd_text_on_flip(void);
void hd_text_clear_all(void);

/* 2K 16:9 Static 2D Screen Replacement (SPLASH.BIN, ELOAD*.TIM, ECALIB.TIM) */
void hd_screen_note_vram_write(int x, int y, int w, int h);
void hd_screen_note_bar_rect(int x, int y, int w, int h);
void hd_screen_update(const uint16_t *vram, int dx, int dy, int dw, int dh,
                      bool rgb24, bool widescreen_active);
bool hd_screen_is_active(void);
bool hd_text_menu_has_back(void);
bool hd_text_calibration(void);
bool hd_text_is_skip_screen(void);

/* GPU submission from gpu_hw.c display_pass */
bool hd_text_has_frame_draws(void);
void hd_text_chapter(SDL_GPUDevice *, SDL_GPUCommandBuffer *, float, float, float);
void hd_text_prepare(SDL_GPUDevice *dev, SDL_GPUCommandBuffer *cmd,
                     float vp_w, float vp_h, int disp_w, int disp_h,
                     bool widescreen_43_safe);
void hd_text_draw(SDL_GPURenderPass *rp, SDL_GPUCommandBuffer *cmd,
                  float vp_w, float vp_h, bool is_offscreen);

#ifdef __cplusplus
}
#endif
