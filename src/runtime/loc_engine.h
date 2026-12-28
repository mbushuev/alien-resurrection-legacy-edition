/*
 * Alien Resurrection: Reborn — Localization & Prompt Tokenizer Engine
 *
 * Self-contained C99 module (zero external JSON dependencies) designed to drop
 * straight into src/runtime/ or src/ui/ during Stage 5.
 *
 * Features:
 *  - Loads localization/locales/<lang>.json (en, ru, de, fr, es, it)
 *  - Maps ALIEN.BIN .TUK RAM pointers (captured in 0x80030134) -> UTF-8 strings in O(1)
 *  - Looks up Reborn UI strings ("menu_settings", "prompt_interact", ...)
 *  - Splits strings containing {BTN_*} placeholders and PS1 control bytes (0x0A, 0x0D, 0x18..0x1D)
 *    into render-ready segments of UTF-8 text + UiIconId (from ui_icons_atlas.h)
 *  - Supports live switching across PC, Xbox, DualSense, and Switch glyphs + custom bindings
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum LocPlatform {
    LOC_PLAT_PC = 0,
    LOC_PLAT_XBOX = 1,
    LOC_PLAT_PS = 2,
    LOC_PLAT_SWITCH = 3,
    LOC_PLAT_COUNT = 4
} LocPlatform;

typedef enum LocActionId {
    LOC_ACT_INTERACT = 0,
    LOC_ACT_RELOAD,
    LOC_ACT_FLASHLIGHT,
    LOC_ACT_USE_ITEM,
    LOC_ACT_FIRE,
    LOC_ACT_CROUCH,
    LOC_ACT_SPRINT,
    LOC_ACT_JUMP,
    LOC_ACT_QUICK_TURN,
    LOC_ACT_WEAPON_WHEEL,
    LOC_ACT_ITEM_WHEEL,
    LOC_ACT_WEAPON_NEXT,
    LOC_ACT_WEAPON_PREV,
    LOC_ACT_ITEM_NEXT,
    LOC_ACT_ITEM_PREV,
    LOC_ACT_CONFIRM,
    LOC_ACT_CANCEL,
    LOC_ACT_PAUSE,
    LOC_ACT_START,
    LOC_ACT_SELECT,
    LOC_ACT_MAP,
    LOC_ACT_COUNT
} LocActionId;

typedef enum LocSegKind {
    LOC_SEG_TEXT = 0,     /* UTF-8 text slice [text, text + len) */
    LOC_SEG_ICON = 1,     /* UiIconId from ui_icons_atlas.h */
    LOC_SEG_NEWLINE = 2   /* Explicit line break (\n or \r) */
} LocSegKind;

typedef struct LocSegment {
    LocSegKind kind;
    const char *text;     /* Non-NULL for LOC_SEG_TEXT (not NUL-terminated; use len) */
    size_t len;
    int icon_id;          /* UiIconId for LOC_SEG_ICON, or -1 if fallback text */
    LocActionId action;   /* Semantic action for LOC_SEG_ICON (or LOC_ACT_COUNT) */
} LocSegment;

typedef struct LocEngine LocEngine;

/* Create / destroy engine instance. */
LocEngine *loc_create(void);
void loc_destroy(LocEngine *eng);

/* Load a locale JSON file (e.g., "localization/locales/ru.json").
 * Replaces any previously loaded locale strings while keeping custom bindings. */
bool loc_load_file(LocEngine *eng, const char *json_path);
bool loc_load_memory(LocEngine *eng, const char *json_utf8, size_t json_len);

/* Active language code from JSON metadata (e.g., "ru", "en"), or "" if none. */
const char *loc_language(const LocEngine *eng);
size_t loc_bank_count(const LocEngine *eng);
size_t loc_ui_count(const LocEngine *eng);

/* Lookup by explicit bank name ("TEXTUK.TUK", "LEV01UK.TUK") and string index. */
const char *loc_get_bank_string(const LocEngine *eng, const char *bank_name, uint16_t index);

/* Lookup Reborn UI string by key ("menu_settings", "prompt_interact", ...).
 * Returns key itself if missing (never NULL). */
const char *loc_ui(const LocEngine *eng, const char *key);

/* Register a freshly fixed-up .TUK bank from ALIEN.BIN hook 0x80030134.
 *  - bank_name: "TEXTUK.TUK" or "LEV01UK.TUK" .. "LEV10UK.TUK" (if NULL, auto-matched by
 *               count + first_str_ascii fingerprint against loaded banks!)
 *  - guest_ptrs: array of `count` resolved PS1 RAM addresses (from base + 4)
 *  - first_str_ascii: NUL-terminated English string at guest_ptrs[0] (used when bank_name == NULL)
 *  - is_main_bank: true for TEXTUK (0x800BC1B0), false for active level bank (replaces previous level bank) */
bool loc_register_tuk_bank(
    LocEngine *eng,
    const char *bank_name,
    const uint32_t *guest_ptrs,
    uint16_t count,
    const char *first_str_ascii,
    bool is_main_bank);

/* Resolve a PS1 RAM string pointer passed to 0x8002F364 / 0x8002F2E4.
 * Returns localized UTF-8 string if pointer belongs to a registered .TUK bank,
 * or NULL if it is a dynamic/formatted RAM string (caller should fall back to guest ASCII). */
const char *loc_resolve_guest_ptr(const LocEngine *eng, uint32_t guest_ptr);

/* Input platform & custom button glyph overrides. */
void loc_set_platform(LocEngine *eng, LocPlatform plat);
LocPlatform loc_get_platform(const LocEngine *eng);
void loc_reset_action_icons(LocEngine *eng);
void loc_set_action_icon(LocEngine *eng, LocPlatform plat, LocActionId act, int ui_icon_id);
int loc_get_action_icon(const LocEngine *eng, LocActionId act);

/* Tokenize a UTF-8 localized string (stripping any leading 0x0F..0x17 speaker/item prefix
 * just like ALIEN.BIN 0x8002F3F8) into renderable segments of text, button icons, and newlines.
 * Returns number of segments written (up to max_segs). */
size_t loc_tokenize(
    const LocEngine *eng,
    const char *utf8_str,
    LocSegment *out_segs,
    size_t max_segs);

#ifdef __cplusplus
}
#endif
