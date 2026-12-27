/*
 * Alien Resurrection: Reborn — Localization & Prompt Tokenizer Engine
 * C99 implementation (zero external dependencies).
 */
#include "loc_engine.h"
#include "../render/ui_icons_atlas.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LOC_MAX_BANKS     16
#define LOC_PTR_BUCKETS   2048  /* power of two; max ~350 active strings -> <20% load */

typedef struct LocBank {
    char name[24];
    char **strings;
    uint16_t count;
} LocBank;

typedef struct LocUiEntry {
    char *key;
    char *val;
} LocUiEntry;

typedef struct LocPtrSlot {
    uint32_t guest_ptr;   /* 0 = empty */
    uint8_t bank_idx;
    uint8_t is_main;
    uint16_t str_idx;
} LocPtrSlot;

struct LocEngine {
    char lang[16];
    LocBank banks[LOC_MAX_BANKS];
    size_t bank_count;

    LocUiEntry *ui;
    size_t ui_count;
    size_t ui_cap;

    LocPtrSlot ptr_map[LOC_PTR_BUCKETS];

    LocPlatform platform;
    int action_icons[LOC_PLAT_COUNT][LOC_ACT_COUNT];
};

/* ---- helpers ---- */

static void init_default_action_icons(LocEngine *eng) {
    for (int p = 0; p < LOC_PLAT_COUNT; p++)
        for (int a = 0; a < LOC_ACT_COUNT; a++)
            eng->action_icons[p][a] = -1;

    /* PC Keyboard + Mouse (special negative IDs: -2 = slider pip, -3 = ENTER badge, -4 = G badge) */
    int *pc = eng->action_icons[LOC_PLAT_PC];
    pc[LOC_ACT_INTERACT]     = UI_ICON_BTN_PC_KEY_E;
    pc[LOC_ACT_RELOAD]       = UI_ICON_BTN_PC_KEY_R;
    pc[LOC_ACT_FLASHLIGHT]   = UI_ICON_BTN_PC_KEY_F;
    pc[LOC_ACT_USE_ITEM]     = -4; /* [G] Quick-Use Item */
    pc[LOC_ACT_FIRE]         = UI_ICON_BTN_PC_MOUSE_LEFT;
    pc[LOC_ACT_CROUCH]       = UI_ICON_BTN_PC_KEY_CTRL;
    pc[LOC_ACT_SPRINT]       = UI_ICON_BTN_PC_KEY_SHIFT;
    pc[LOC_ACT_JUMP]         = UI_ICON_BTN_PC_KEY_E;
    pc[LOC_ACT_QUICK_TURN]   = UI_ICON_BTN_PC_MOUSE_RIGHT;
    pc[LOC_ACT_WEAPON_WHEEL] = UI_ICON_BTN_PC_KEY_Q;
    pc[LOC_ACT_ITEM_WHEEL]   = UI_ICON_BTN_PC_KEY_TAB;
    pc[LOC_ACT_WEAPON_NEXT]  = UI_ICON_BTN_PC_MOUSE_WHEEL;
    pc[LOC_ACT_WEAPON_PREV]  = UI_ICON_BTN_PC_MOUSE_WHEEL;
    pc[LOC_ACT_ITEM_NEXT]    = UI_ICON_BTN_PC_KEY_TAB;
    pc[LOC_ACT_ITEM_PREV]    = UI_ICON_BTN_PC_KEY_TAB;
    pc[LOC_ACT_CONFIRM]      = -3; /* [ENTER] Accept in menus */
    pc[LOC_ACT_CANCEL]       = UI_ICON_BTN_PC_KEY_ESC;
    pc[LOC_ACT_PAUSE]        = UI_ICON_BTN_PC_KEY_ESC;
    pc[LOC_ACT_START]        = UI_ICON_BTN_PC_KEY_ESC; /* [ESC] Pause / Resume */
    pc[LOC_ACT_SELECT]       = UI_ICON_BTN_PC_KEY_TAB;
    pc[LOC_ACT_MAP]          = UI_ICON_BTN_PC_KEY_TAB;

    /* Xbox */
    int *xb = eng->action_icons[LOC_PLAT_XBOX];
    xb[LOC_ACT_INTERACT]     = UI_ICON_BTN_XBOX_A;
    xb[LOC_ACT_RELOAD]       = UI_ICON_BTN_XBOX_X;
    xb[LOC_ACT_FLASHLIGHT]   = UI_ICON_BTN_XBOX_DPAD_UP;
    xb[LOC_ACT_USE_ITEM]     = UI_ICON_BTN_XBOX_B;
    xb[LOC_ACT_FIRE]         = UI_ICON_BTN_XBOX_RT;
    xb[LOC_ACT_CROUCH]       = UI_ICON_BTN_XBOX_RS;
    xb[LOC_ACT_SPRINT]       = UI_ICON_BTN_XBOX_LS;
    xb[LOC_ACT_JUMP]         = UI_ICON_BTN_XBOX_A;
    xb[LOC_ACT_QUICK_TURN]   = UI_ICON_BTN_XBOX_DPAD_DOWN;
    xb[LOC_ACT_WEAPON_WHEEL] = UI_ICON_BTN_XBOX_LB;
    xb[LOC_ACT_ITEM_WHEEL]   = UI_ICON_BTN_XBOX_LT;
    xb[LOC_ACT_WEAPON_NEXT]  = UI_ICON_BTN_XBOX_RB;
    xb[LOC_ACT_WEAPON_PREV]  = UI_ICON_BTN_XBOX_LB;
    xb[LOC_ACT_ITEM_NEXT]    = UI_ICON_BTN_XBOX_DPAD_RIGHT;
    xb[LOC_ACT_ITEM_PREV]    = UI_ICON_BTN_XBOX_DPAD_LEFT;
    xb[LOC_ACT_CONFIRM]      = UI_ICON_BTN_XBOX_A;
    xb[LOC_ACT_CANCEL]       = UI_ICON_BTN_XBOX_B;
    xb[LOC_ACT_PAUSE]        = UI_ICON_BTN_XBOX_MENU;
    xb[LOC_ACT_START]        = UI_ICON_BTN_XBOX_MENU;
    xb[LOC_ACT_SELECT]       = UI_ICON_BTN_XBOX_VIEW;
    xb[LOC_ACT_MAP]          = UI_ICON_BTN_XBOX_VIEW;

    /* PlayStation / DualSense */
    int *ps = eng->action_icons[LOC_PLAT_PS];
    ps[LOC_ACT_INTERACT]     = UI_ICON_BTN_PS_CROSS;
    ps[LOC_ACT_RELOAD]       = UI_ICON_BTN_PS_SQUARE;
    ps[LOC_ACT_FLASHLIGHT]   = UI_ICON_BTN_PS_DPAD_UP;
    ps[LOC_ACT_USE_ITEM]     = UI_ICON_BTN_PS_CIRCLE;
    ps[LOC_ACT_FIRE]         = UI_ICON_BTN_PS_R2;
    ps[LOC_ACT_CROUCH]       = UI_ICON_BTN_PS_R3;
    ps[LOC_ACT_SPRINT]       = UI_ICON_BTN_PS_L3;
    ps[LOC_ACT_JUMP]         = UI_ICON_BTN_PS_CROSS;
    ps[LOC_ACT_QUICK_TURN]   = UI_ICON_BTN_PS_DPAD_DOWN;
    ps[LOC_ACT_WEAPON_WHEEL] = UI_ICON_BTN_PS_L1;
    ps[LOC_ACT_ITEM_WHEEL]   = UI_ICON_BTN_PS_L2;
    ps[LOC_ACT_WEAPON_NEXT]  = UI_ICON_BTN_PS_R1;
    ps[LOC_ACT_WEAPON_PREV]  = UI_ICON_BTN_PS_L1;
    ps[LOC_ACT_ITEM_NEXT]    = UI_ICON_BTN_PS_DPAD_RIGHT;
    ps[LOC_ACT_ITEM_PREV]    = UI_ICON_BTN_PS_DPAD_LEFT;
    ps[LOC_ACT_CONFIRM]      = UI_ICON_BTN_PS_CROSS;
    ps[LOC_ACT_CANCEL]       = UI_ICON_BTN_PS_CIRCLE;
    ps[LOC_ACT_PAUSE]        = UI_ICON_BTN_PS_OPTIONS;
    ps[LOC_ACT_START]        = UI_ICON_BTN_PS_OPTIONS;
    ps[LOC_ACT_SELECT]       = UI_ICON_BTN_PS_CREATE;
    ps[LOC_ACT_MAP]          = UI_ICON_BTN_PS_CREATE;

    /* Nintendo Switch */
    int *sw = eng->action_icons[LOC_PLAT_SWITCH];
    sw[LOC_ACT_INTERACT]     = UI_ICON_BTN_SWITCH_B;
    sw[LOC_ACT_RELOAD]       = UI_ICON_BTN_SWITCH_Y;
    sw[LOC_ACT_FLASHLIGHT]   = UI_ICON_BTN_SWITCH_L;
    sw[LOC_ACT_USE_ITEM]     = UI_ICON_BTN_SWITCH_A;
    sw[LOC_ACT_FIRE]         = UI_ICON_BTN_SWITCH_ZR;
    sw[LOC_ACT_CROUCH]       = UI_ICON_BTN_SWITCH_R;
    sw[LOC_ACT_SPRINT]       = UI_ICON_BTN_SWITCH_L;
    sw[LOC_ACT_JUMP]         = UI_ICON_BTN_SWITCH_B;
    sw[LOC_ACT_QUICK_TURN]   = UI_ICON_BTN_SWITCH_X;
    sw[LOC_ACT_WEAPON_WHEEL] = UI_ICON_BTN_SWITCH_ZL;
    sw[LOC_ACT_ITEM_WHEEL]   = UI_ICON_BTN_SWITCH_L;
    sw[LOC_ACT_WEAPON_NEXT]  = UI_ICON_BTN_SWITCH_R;
    sw[LOC_ACT_WEAPON_PREV]  = UI_ICON_BTN_SWITCH_L;
    sw[LOC_ACT_ITEM_NEXT]    = UI_ICON_BTN_SWITCH_R;
    sw[LOC_ACT_ITEM_PREV]    = UI_ICON_BTN_SWITCH_L;
    sw[LOC_ACT_CONFIRM]      = UI_ICON_BTN_SWITCH_B;
    sw[LOC_ACT_CANCEL]       = UI_ICON_BTN_SWITCH_A;
    sw[LOC_ACT_PAUSE]        = UI_ICON_BTN_SWITCH_PLUS;
    sw[LOC_ACT_START]        = UI_ICON_BTN_SWITCH_PLUS;
    sw[LOC_ACT_SELECT]       = UI_ICON_BTN_SWITCH_MINUS;
    sw[LOC_ACT_MAP]          = UI_ICON_BTN_SWITCH_MINUS;
}

static void clear_locale_data(LocEngine *eng) {
    eng->lang[0] = '\0';
    for (size_t b = 0; b < eng->bank_count; b++) {
        for (uint16_t i = 0; i < eng->banks[b].count; i++)
            free(eng->banks[b].strings[i]);
        free(eng->banks[b].strings);
        eng->banks[b].strings = NULL;
        eng->banks[b].count = 0;
    }
    eng->bank_count = 0;

    for (size_t i = 0; i < eng->ui_count; i++) {
        free(eng->ui[i].key);
        free(eng->ui[i].val);
    }
    free(eng->ui);
    eng->ui = NULL;
    eng->ui_count = 0;
    eng->ui_cap = 0;
    /* Keep ptr_map? No — bank indices may shift across reloads, caller re-registers or clear. */
}

LocEngine *loc_create(void) {
    LocEngine *eng = (LocEngine *)calloc(1, sizeof(LocEngine));
    if (!eng) return NULL;
    eng->platform = LOC_PLAT_PC;
    init_default_action_icons(eng);
    return eng;
}

void loc_destroy(LocEngine *eng) {
    if (!eng) return;
    clear_locale_data(eng);
    free(eng);
}

/* ---- minimal strict UTF-8 JSON parser ---- */

typedef struct JsonCursor {
    const char *p;
    const char *end;
} JsonCursor;

static void j_ws(JsonCursor *jc) {
    while (jc->p < jc->end) {
        unsigned char c = (unsigned char)*jc->p;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') jc->p++;
        else break;
    }
}

static bool j_consume(JsonCursor *jc, char ch) {
    j_ws(jc);
    if (jc->p < jc->end && *jc->p == ch) {
        jc->p++;
        return true;
    }
    return false;
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

static bool j_parse_hex4(JsonCursor *jc, uint32_t *out) {
    if (jc->end - jc->p < 4) return false;
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        int h = hex_val(jc->p[i]);
        if (h < 0) return false;
        v = (v << 4) | (uint32_t)h;
    }
    jc->p += 4;
    *out = v;
    return true;
}

static void utf8_append(char **buf, size_t *len, size_t *cap, uint32_t cp) {
    if (*len + 5 >= *cap) {
        size_t ncap = (*cap ? *cap * 2 : 64);
        char *nb = (char *)realloc(*buf, ncap);
        if (!nb) return;
        *buf = nb;
        *cap = ncap;
    }
    char *b = *buf;
    if (cp <= 0x7Fu) {
        b[(*len)++] = (char)cp;
    } else if (cp <= 0x7FFu) {
        b[(*len)++] = (char)(0xC0u | (cp >> 6));
        b[(*len)++] = (char)(0x80u | (cp & 0x3Fu));
    } else if (cp <= 0xFFFFu) {
        b[(*len)++] = (char)(0xE0u | (cp >> 12));
        b[(*len)++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        b[(*len)++] = (char)(0x80u | (cp & 0x3Fu));
    } else {
        b[(*len)++] = (char)(0xF0u | (cp >> 18));
        b[(*len)++] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
        b[(*len)++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        b[(*len)++] = (char)(0x80u | (cp & 0x3Fu));
    }
}

static char *j_parse_string(JsonCursor *jc) {
    if (!j_consume(jc, '"')) return NULL;
    size_t len = 0, cap = 64;
    char *buf = (char *)malloc(cap);
    if (!buf) return NULL;
    while (jc->p < jc->end) {
        char c = *jc->p++;
        if (c == '"') {
            buf[len] = '\0';
            return buf;
        }
        if (c == '\\') {
            if (jc->p >= jc->end) { free(buf); return NULL; }
            char e = *jc->p++;
            switch (e) {
            case '"':  utf8_append(&buf, &len, &cap, '"'); break;
            case '\\': utf8_append(&buf, &len, &cap, '\\'); break;
            case '/':  utf8_append(&buf, &len, &cap, '/'); break;
            case 'b':  utf8_append(&buf, &len, &cap, '\b'); break;
            case 'f':  utf8_append(&buf, &len, &cap, '\f'); break;
            case 'n':  utf8_append(&buf, &len, &cap, '\n'); break;
            case 'r':  utf8_append(&buf, &len, &cap, '\r'); break;
            case 't':  utf8_append(&buf, &len, &cap, '\t'); break;
            case 'u': {
                uint32_t u1 = 0;
                if (!j_parse_hex4(jc, &u1)) { free(buf); return NULL; }
                if (u1 >= 0xD800u && u1 <= 0xDBFFu && jc->end - jc->p >= 6 &&
                    jc->p[0] == '\\' && jc->p[1] == 'u') {
                    jc->p += 2;
                    uint32_t u2 = 0;
                    if (!j_parse_hex4(jc, &u2)) { free(buf); return NULL; }
                    u1 = 0x10000u + (((u1 - 0xD800u) << 10) | (u2 - 0xDC00u));
                }
                utf8_append(&buf, &len, &cap, u1);
                break;
            }
            default:
                free(buf);
                return NULL;
            }
        } else {
            if (len + 2 >= cap) {
                cap *= 2;
                char *nb = (char *)realloc(buf, cap);
                if (!nb) { free(buf); return NULL; }
                buf = nb;
            }
            buf[len++] = c;
        }
    }
    free(buf);
    return NULL;
}

static bool j_skip_value(JsonCursor *jc);

static bool j_skip_array(JsonCursor *jc) {
    if (!j_consume(jc, '[')) return false;
    if (j_consume(jc, ']')) return true;
    for (;;) {
        if (!j_skip_value(jc)) return false;
        if (j_consume(jc, ',')) continue;
        return j_consume(jc, ']');
    }
}

static bool j_skip_object(JsonCursor *jc) {
    if (!j_consume(jc, '{')) return false;
    if (j_consume(jc, '}')) return true;
    for (;;) {
        char *k = j_parse_string(jc);
        if (!k) return false;
        free(k);
        if (!j_consume(jc, ':')) return false;
        if (!j_skip_value(jc)) return false;
        if (j_consume(jc, ',')) continue;
        return j_consume(jc, '}');
    }
}

static bool j_skip_value(JsonCursor *jc) {
    j_ws(jc);
    if (jc->p >= jc->end) return false;
    char c = *jc->p;
    if (c == '"') {
        char *s = j_parse_string(jc);
        if (!s) return false;
        free(s);
        return true;
    }
    if (c == '{') return j_skip_object(jc);
    if (c == '[') return j_skip_array(jc);
    /* primitive: number / true / false / null */
    const char *start = jc->p;
    while (jc->p < jc->end) {
        char ch = *jc->p;
        if (ch == ',' || ch == '}' || ch == ']' || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n')
            break;
        jc->p++;
    }
    return jc->p > start;
}

static bool parse_banks_object(LocEngine *eng, JsonCursor *jc) {
    if (!j_consume(jc, '{')) return false;
    if (j_consume(jc, '}')) return true;
    for (;;) {
        char *bname = j_parse_string(jc);
        if (!bname) return false;
        if (!j_consume(jc, ':')) { free(bname); return false; }
        if (!j_consume(jc, '[')) { free(bname); return false; }

        char **arr = NULL;
        size_t count = 0, cap = 0;
        if (!j_consume(jc, ']')) {
            for (;;) {
                char *s = j_parse_string(jc);
                if (!s) {
                    for (size_t i = 0; i < count; i++) free(arr[i]);
                    free(arr);
                    free(bname);
                    return false;
                }
                if (count == cap) {
                    cap = cap ? cap * 2 : 32;
                    arr = (char **)realloc(arr, cap * sizeof(char *));
                }
                arr[count++] = s;
                if (j_consume(jc, ',')) continue;
                if (!j_consume(jc, ']')) {
                    for (size_t i = 0; i < count; i++) free(arr[i]);
                    free(arr);
                    free(bname);
                    return false;
                }
                break;
            }
        }

        if (eng->bank_count < LOC_MAX_BANKS) {
            LocBank *b = &eng->banks[eng->bank_count++];
            strncpy(b->name, bname, sizeof(b->name) - 1);
            b->name[sizeof(b->name) - 1] = '\0';
            b->strings = arr;
            b->count = (uint16_t)count;
        } else {
            for (size_t i = 0; i < count; i++) free(arr[i]);
            free(arr);
        }
        free(bname);

        if (j_consume(jc, ',')) continue;
        return j_consume(jc, '}');
    }
}

static bool parse_legacy_ui_object(LocEngine *eng, JsonCursor *jc) {
    if (!j_consume(jc, '{')) return false;
    if (j_consume(jc, '}')) return true;
    for (;;) {
        char *k = j_parse_string(jc);
        if (!k) return false;
        if (!j_consume(jc, ':')) { free(k); return false; }
        char *v = j_parse_string(jc);
        if (!v) { free(k); return false; }
        if (eng->ui_count == eng->ui_cap) {
            eng->ui_cap = eng->ui_cap ? eng->ui_cap * 2 : 64;
            eng->ui = (LocUiEntry *)realloc(eng->ui, eng->ui_cap * sizeof(LocUiEntry));
        }
        eng->ui[eng->ui_count].key = k;
        eng->ui[eng->ui_count].val = v;
        eng->ui_count++;
        if (j_consume(jc, ',')) continue;
        return j_consume(jc, '}');
    }
}

bool loc_load_memory(LocEngine *eng, const char *json_utf8, size_t json_len) {
    if (!eng || !json_utf8 || json_len == 0) return false;
    clear_locale_data(eng);

    JsonCursor jc = { json_utf8, json_utf8 + json_len };
    /* Skip optional UTF-8 BOM */
    if (json_len >= 3 && (unsigned char)jc.p[0] == 0xEF &&
        (unsigned char)jc.p[1] == 0xBB && (unsigned char)jc.p[2] == 0xBF) {
        jc.p += 3;
    }
    if (!j_consume(&jc, '{')) return false;
    if (j_consume(&jc, '}')) return true;

    for (;;) {
        char *key = j_parse_string(&jc);
        if (!key) return false;
        if (!j_consume(&jc, ':')) { free(key); return false; }

        bool ok = true;
        if (strcmp(key, "language") == 0 || strcmp(key, "lang") == 0) {
            char *v = j_parse_string(&jc);
            if (!v) ok = false;
            else {
                strncpy(eng->lang, v, sizeof(eng->lang) - 1);
                eng->lang[sizeof(eng->lang) - 1] = '\0';
                free(v);
            }
        } else if (strcmp(key, "banks") == 0) {
            ok = parse_banks_object(eng, &jc);
        } else if (strcmp(key, "legacy_ui") == 0 || strcmp(key, "host_ui") == 0) {
            ok = parse_legacy_ui_object(eng, &jc);
        } else {
            ok = j_skip_value(&jc);
        }
        free(key);
        if (!ok) return false;

        if (j_consume(&jc, ',')) continue;
        return j_consume(&jc, '}');
    }
}

bool loc_load_file(LocEngine *eng, const char *json_path) {
    if (!eng || !json_path) return false;
    FILE *f = fopen(json_path, "rb");
    if (!f) return false;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
    long sz = ftell(f);
    if (sz <= 0 || sz > 16 * 1024 * 1024) { fclose(f); return false; }
    rewind(f);
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) { fclose(f); return false; }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[rd] = '\0';
    bool ok = loc_load_memory(eng, buf, rd);
    free(buf);
    return ok;
}

const char *loc_language(const LocEngine *eng) { return eng ? eng->lang : ""; }
size_t loc_bank_count(const LocEngine *eng) { return eng ? eng->bank_count : 0; }
size_t loc_ui_count(const LocEngine *eng) { return eng ? eng->ui_count : 0; }

static int find_bank_index(const LocEngine *eng, const char *bank_name) {
    if (!eng || !bank_name) return -1;
    for (size_t i = 0; i < eng->bank_count; i++) {
        if (strcmp(eng->banks[i].name, bank_name) == 0)
            return (int)i;
        /* Also allow matching without ".TUK" suffix */
        size_t nlen = strlen(bank_name);
        if (strncmp(eng->banks[i].name, bank_name, nlen) == 0 &&
            strcmp(eng->banks[i].name + nlen, ".TUK") == 0)
            return (int)i;
    }
    return -1;
}

const char *loc_get_bank_string(const LocEngine *eng, const char *bank_name, uint16_t index) {
    int bi = find_bank_index(eng, bank_name);
    if (bi < 0 || index >= eng->banks[bi].count) return NULL;
    return eng->banks[bi].strings[index];
}

const char *loc_ui(const LocEngine *eng, const char *key) {
    if (!eng || !key) return "";
    for (size_t i = 0; i < eng->ui_count; i++) {
        if (strcmp(eng->ui[i].key, key) == 0)
            return eng->ui[i].val;
    }
    return key;
}

/* ---- O(1) .TUK guest RAM pointer map ---- */

static uint32_t ptr_hash(uint32_t ptr) {
    ptr ^= ptr >> 16;
    ptr *= 0x7FEB352Du;
    ptr ^= ptr >> 15;
    return ptr & (LOC_PTR_BUCKETS - 1);
}

/* Known USA .TUK bank fingerprints (count, prefix of string[0]) for auto-identification
 * inside 0x80030134 without needing an extra file-loader hook. */
typedef struct BankFingerprint {
    const char *bank_name;
    uint16_t count;
    const char *prefix;
} BankFingerprint;

static const BankFingerprint k_fingerprints[] = {
    { "TEXTUK.TUK",  322, NULL }, /* unique count 322 */
    { "LEV01UK.TUK",  58, "WARNING" },
    { "LEV02UK.TUK",  37, NULL },
    { "LEV03UK.TUK",  73, NULL },
    { "LEV05UK.TUK",  55, NULL },
    { "LEV06UK.TUK",  52, NULL },
    { "LEV07UK.TUK",  50, NULL },
    { "LEV08UK.TUK",  29, NULL },
    { "LEV09UK.TUK",  51, NULL },
    { "LEV11UK.TUK",  27, NULL },
    { "LEV12UK.TUK",   9, NULL },
};

static int auto_identify_bank(const LocEngine *eng, uint16_t count, const char *first_str_ascii) {
    /* 1. Try exact unique count match among loaded banks first! */
    int matched = -1;
    int matches = 0;
    for (size_t i = 0; i < eng->bank_count; i++) {
        if (eng->banks[i].count == count) {
            matched = (int)i;
            matches++;
        }
    }
    if (matches == 1) return matched;

    /* 2. Disambiguate using known fingerprint prefix if multiple banks share a count. */
    if (first_str_ascii) {
        const char *clean = first_str_ascii;
        if ((unsigned char)clean[0] >= 0x0F && (unsigned char)clean[0] <= 0x17) clean++;
        for (size_t k = 0; k < sizeof(k_fingerprints) / sizeof(k_fingerprints[0]); k++) {
            if (k_fingerprints[k].count == count && k_fingerprints[k].prefix &&
                strncmp(clean, k_fingerprints[k].prefix, strlen(k_fingerprints[k].prefix)) == 0) {
                return find_bank_index(eng, k_fingerprints[k].bank_name);
            }
        }
    }
    return matched;
}

bool loc_register_tuk_bank(
    LocEngine *eng,
    const char *bank_name,
    const uint32_t *guest_ptrs,
    uint16_t count,
    const char *first_str_ascii,
    bool is_main_bank) {
    if (!eng || !guest_ptrs || count == 0) return false;
    int bi = bank_name ? find_bank_index(eng, bank_name)
                       : auto_identify_bank(eng, count, first_str_ascii);
    if (bi < 0) return false;

    /* Clear old entries belonging to this slot (main or level) and compact table */
    LocPtrSlot keep[LOC_PTR_BUCKETS];
    size_t keep_n = 0;
    for (size_t i = 0; i < LOC_PTR_BUCKETS; i++) {
        if (eng->ptr_map[i].guest_ptr != 0 && eng->ptr_map[i].is_main != (uint8_t)is_main_bank) {
            keep[keep_n++] = eng->ptr_map[i];
        }
    }
    memset(eng->ptr_map, 0, sizeof(eng->ptr_map));
    for (size_t i = 0; i < keep_n; i++) {
        uint32_t h = ptr_hash(keep[i].guest_ptr);
        while (eng->ptr_map[h].guest_ptr != 0) h = (h + 1) & (LOC_PTR_BUCKETS - 1);
        eng->ptr_map[h] = keep[i];
    }

    uint16_t limit = count < eng->banks[bi].count ? count : eng->banks[bi].count;
    for (uint16_t i = 0; i < limit; i++) {
        uint32_t p = guest_ptrs[i] & 0x1FFFFFFFu;
        if (p == 0) continue;
        uint32_t h = ptr_hash(p);
        while (eng->ptr_map[h].guest_ptr != 0 && eng->ptr_map[h].guest_ptr != p)
            h = (h + 1) & (LOC_PTR_BUCKETS - 1);
        eng->ptr_map[h].guest_ptr = p;
        eng->ptr_map[h].bank_idx = (uint8_t)bi;
        eng->ptr_map[h].is_main = (uint8_t)(is_main_bank ? 1 : 0);
        eng->ptr_map[h].str_idx = i;
    }
    return true;
}

const char *loc_resolve_guest_ptr(const LocEngine *eng, uint32_t guest_ptr) {
    if (!eng || guest_ptr == 0) return NULL;
    uint32_t p = guest_ptr & 0x1FFFFFFFu;
    uint32_t h = ptr_hash(p);
    for (size_t probes = 0; probes < LOC_PTR_BUCKETS; probes++) {
        const LocPtrSlot *slot = &eng->ptr_map[h];
        if (slot->guest_ptr == 0) return NULL;
        if (slot->guest_ptr == p) {
            if (slot->bank_idx < eng->bank_count &&
                slot->str_idx < eng->banks[slot->bank_idx].count) {
                return eng->banks[slot->bank_idx].strings[slot->str_idx];
            }
            return NULL;
        }
        h = (h + 1) & (LOC_PTR_BUCKETS - 1);
    }
    return NULL;
}

/* ---- Platform & Action Icons ---- */

void loc_set_platform(LocEngine *eng, LocPlatform plat) {
    if (eng && plat >= 0 && plat < LOC_PLAT_COUNT) eng->platform = plat;
}

LocPlatform loc_get_platform(const LocEngine *eng) {
    return eng ? eng->platform : LOC_PLAT_PC;
}

void loc_set_action_icon(LocEngine *eng, LocPlatform plat, LocActionId act, int ui_icon_id) {
    if (eng && plat >= 0 && plat < LOC_PLAT_COUNT && act >= 0 && act < LOC_ACT_COUNT)
        eng->action_icons[plat][act] = ui_icon_id;
}

int loc_get_action_icon(const LocEngine *eng, LocActionId act) {
    if (!eng || act < 0 || act >= LOC_ACT_COUNT) return -1;
    return eng->action_icons[eng->platform][act];
}

/* ---- {BTN_*} & PS1 Control-Byte Tokenizer ---- */

typedef struct TokenNameMap {
    const char *token;
    LocActionId act;
} TokenNameMap;

static const TokenNameMap k_token_map[] = {
    { "BTN_INTERACT",     LOC_ACT_INTERACT },
    { "BTN_RELOAD",       LOC_ACT_RELOAD },
    { "BTN_FLASHLIGHT",   LOC_ACT_FLASHLIGHT },
    { "BTN_USE_ITEM",     LOC_ACT_USE_ITEM },
    { "BTN_FIRE",         LOC_ACT_FIRE },
    { "BTN_CROUCH",       LOC_ACT_CROUCH },
    { "BTN_SPRINT",       LOC_ACT_SPRINT },
    { "BTN_JUMP",         LOC_ACT_JUMP },
    { "BTN_QUICK_TURN",   LOC_ACT_QUICK_TURN },
    { "BTN_WEAPON_WHEEL", LOC_ACT_WEAPON_WHEEL },
    { "BTN_ITEM_WHEEL",   LOC_ACT_ITEM_WHEEL },
    { "BTN_WEAPON_NEXT",  LOC_ACT_WEAPON_NEXT },
    { "BTN_WEAPON_PREV",  LOC_ACT_WEAPON_PREV },
    { "BTN_ITEM_NEXT",    LOC_ACT_ITEM_NEXT },
    { "BTN_ITEM_PREV",    LOC_ACT_ITEM_PREV },
    { "BTN_CONFIRM",      LOC_ACT_CONFIRM },
    { "BTN_ACCEPT",       LOC_ACT_CONFIRM },
    { "BTN_CANCEL",       LOC_ACT_CANCEL },
    { "BTN_BACK",         LOC_ACT_CANCEL },
    { "BTN_PAUSE",        LOC_ACT_PAUSE },
    { "BTN_START",        LOC_ACT_START },
    { "BTN_SELECT",       LOC_ACT_SELECT },
    { "BTN_MAP",          LOC_ACT_MAP },
    /* Legacy PS1 button & combo aliases used in original menu/tutorial strings */
    { "BTN_COMBO_1",      LOC_ACT_CONFIRM },
    { "BTN_COMBO_2",      LOC_ACT_CANCEL },
    { "BTN_COMBO_3",      LOC_ACT_INTERACT },
    { "BTN_CROSS",        LOC_ACT_CONFIRM },
    { "BTN_CIRCLE",       LOC_ACT_CANCEL },
    { "BTN_SQUARE",       LOC_ACT_RELOAD },
    { "BTN_TRIANGLE",     LOC_ACT_WEAPON_WHEEL },
};

static bool match_token(const char *s, size_t n, LocActionId *out_act) {
    for (size_t i = 0; i < sizeof(k_token_map) / sizeof(k_token_map[0]); i++) {
        if (strlen(k_token_map[i].token) == n && strncmp(s, k_token_map[i].token, n) == 0) {
            *out_act = k_token_map[i].act;
            return true;
        }
    }
    return false;
}

static void push_text(LocSegment *out, size_t *n, size_t max_n, const char *start, const char *end) {
    if (end <= start || *n >= max_n) return;
    out[*n].kind = LOC_SEG_TEXT;
    out[*n].text = start;
    out[*n].len = (size_t)(end - start);
    out[*n].icon_id = -1;
    out[*n].action = LOC_ACT_COUNT;
    (*n)++;
}

size_t loc_tokenize(
    const LocEngine *eng,
    const char *utf8_str,
    LocSegment *out_segs,
    size_t max_segs) {
    if (!utf8_str || !out_segs || max_segs == 0) return 0;

    const char *p = utf8_str;
    /* Mirror ALIEN.BIN 0x8002F3F8..0x8002F410: skip leading 0x0F..0x17 speaker/item prefix */
    if ((unsigned char)p[0] >= 0x0Fu && (unsigned char)p[0] <= 0x17u) {
        p++;
    }

    size_t count = 0;
    const char *run = p;

    while (*p != '\0' && count < max_segs) {
        unsigned char c = (unsigned char)*p;
        if (c == '\n' || c == '\r') {
            push_text(out_segs, &count, max_segs, run, p);
            if (count < max_segs) {
                out_segs[count].kind = LOC_SEG_NEWLINE;
                out_segs[count].text = NULL;
                out_segs[count].len = 0;
                out_segs[count].icon_id = -1;
                out_segs[count].action = LOC_ACT_COUNT;
                count++;
            }
            p++;
            /* Treat \r\n as one line break */
            if (c == '\r' && *p == '\n') p++;
            run = p;
            continue;
        }

        /* Original PS1 inline codes 0x18..0x1A (Triangle, Circle, Cross) and 0x1B (slider bar block!) */
        if (c >= 0x18u && c <= 0x1Bu) {
            push_text(out_segs, &count, max_segs, run, p);
            if (count < max_segs) {
                out_segs[count].kind = LOC_SEG_ICON;
                out_segs[count].text = NULL;
                out_segs[count].len = 0;
                if (c == 0x1Bu) {
                    /* 0x1B in ALIEN.BIN is a menu volume/sensitivity slider pip, NOT a button! */
                    out_segs[count].action = LOC_ACT_COUNT;
                    out_segs[count].icon_id = -2;
                } else {
                    static const LocActionId k_psx_ctrl[3] = {
                        LOC_ACT_WEAPON_WHEEL, LOC_ACT_CANCEL, LOC_ACT_CONFIRM
                    };
                    LocActionId act = k_psx_ctrl[c - 0x18u];
                    out_segs[count].action = act;
                    out_segs[count].icon_id = loc_get_action_icon(eng, act);
                }
                count++;
            }
            p++;
            run = p;
            continue;
        }

        /* Semantic {BTN_*} placeholder */
        if (c == '{') {
            const char *close = strchr(p + 1, '}');
            if (close && (size_t)(close - (p + 1)) <= 32) {
                LocActionId act = LOC_ACT_COUNT;
                if (match_token(p + 1, (size_t)(close - (p + 1)), &act)) {
                    push_text(out_segs, &count, max_segs, run, p);
                    if (count < max_segs) {
                        out_segs[count].kind = LOC_SEG_ICON;
                        out_segs[count].text = p;
                        out_segs[count].len = (size_t)(close - p + 1);
                        out_segs[count].action = act;
                        out_segs[count].icon_id = loc_get_action_icon(eng, act);
                        count++;
                    }
                    p = close + 1;
                    run = p;
                    continue;
                }
            }
        }

        p++;
    }

    push_text(out_segs, &count, max_segs, run, p);
    return count;
}
