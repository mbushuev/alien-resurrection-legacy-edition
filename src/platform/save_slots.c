/* Save previews are expendable. The old state format and F5 filename
 * remain readable even without this module or if preview writing fails. */
#include "save_slots.h"
#include "launcher.h"
#include "../runtime/psx.h"
#include "../runtime/savestate.h"
#include "../render/render.h"
#include <stdlib.h>

typedef struct Preview {
    uint32_t magic, payload_crc, level, section;
    SDL_Time saved_at;
    uint8_t rgba[SLOT_WIDTH * SLOT_HEIGHT * 4];
} Preview;

#define PREVIEW_MAGIC 0x31505241u
static int pending = -1;
static bool previous;

static void slot_path(char path[1100], int index, bool backup, const char *suffix) {
    char base[24] = "quicksave";
    if (index) snprintf(base, sizeof base, "slot-%02d", index);
    snprintf(path, 1100, "%s/%s.state%s%s", platform_data_dir(), base, backup ? ".bak" : "", suffix);
}

static bool replace_copy(int index, const char *suffix) {
    char from[1100], dest[1100], tmp[1120];
    slot_path(from, index, false, suffix);
    slot_path(dest, index, true, suffix);
    snprintf(tmp, sizeof tmp, "%s.tmp", dest);
    if (SDL_CopyFile(from, tmp) && SDL_RenamePath(tmp, dest)) return true;
    SDL_RemovePath(tmp);
    return false;
}

static void save_preview(int index) {
    uint8_t *rgb = NULL;
    int w, h;
    char path[1100], tmp[1120];
    slot_path(path, index, false, "");
    uint32_t crc;
    if (state_inspect(path, &crc) || !render_capture(&rgb, &w, &h)) return;
    Preview *p = calloc(1, sizeof *p);
    if (!p || w < 1 || h < 1) goto done;
    SDL_GetCurrentTime(&p->saved_at);
    p->magic = PREVIEW_MAGIC;
    p->payload_crc = crc;
    p->level = mem_r8(rg(0x800A4612u));
    p->section = mem_r8(rg(0x800A4613u));
    /* Area-average into a letterboxed frame, including 4:3 and ultrawide. */
    int dw = SLOT_WIDTH, dh = dw*h/w;
    if (dh > SLOT_HEIGHT) dh = SLOT_HEIGHT, dw = dh*w/h;
    for (int i = 3; i < (int)sizeof p->rgba; i += 4) p->rgba[i] = 255;
    for (int y = 0; y < dh; ++y) {
        for (int x = 0; x < dw; ++x) {
            unsigned sum[3] = {0}, n = 0;
            int x0 = x*w/dw, y0 = y*h/dh;
            for (int j = y0; j == y0 || j < (y+1)*h/dh; ++j)
                for (int i = x0; i == x0 || i < (x+1)*w/dw; ++i) {
                    const uint8_t *src = rgb + 3*(j*w+i);
                    for (int c = 0; c < 3; ++c) sum[c] += src[c];
                    ++n;
                }
            int at = (y+(SLOT_HEIGHT-dh)/2)*SLOT_WIDTH + x+(SLOT_WIDTH-dw)/2;
            for (int c = 0; c < 3; ++c) p->rgba[4*at+c] = (uint8_t)(sum[c]/n);
        }
    }
    slot_path(path, index, false, ".preview");
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    if (!SDL_SaveFile(tmp, p, sizeof *p) || !SDL_RenamePath(tmp, path)) {
        LOGW("state", "preview unavailable: %s", SDL_GetError());
        SDL_RemovePath(tmp);
    }
done:
    free(p);
    free(rgb);
}

static void format_date(SlotInfo *info, SDL_Time when) {
    SDL_DateTime dt;
    if (SDL_TimeToDateTime(when, &dt, true))
        snprintf(info->date, sizeof info->date, "%04d-%02d-%02d   %02d:%02d",
                 dt.year, dt.month, dt.day, dt.hour, dt.minute);
}

void slot_read(int index, bool backup, SlotInfo *info) {
    char path[1100];
    SDL_PathInfo file;
    memset(info, 0, sizeof *info);
    if (index < 0 || index >= SLOT_COUNT) return;
    slot_path(path, index, backup, "");
    if (!SDL_GetPathInfo(path, &file)) return;
    info->occupied = true;
    format_date(info, file.modify_time);
    uint32_t crc;
    const char *why = state_inspect(path, &crc);
    if (why) {
        SDL_strlcpy(info->detail, why, sizeof info->detail);
        return;
    }
    info->valid = true;
    slot_path(path, index, backup, ".preview");
    if (!SDL_GetPathInfo(path, &file) || file.size != sizeof(Preview)) return;
    size_t size;
    Preview *p = SDL_LoadFile(path, &size);
    if (p && size == sizeof *p && p->magic == PREVIEW_MAGIC && p->payload_crc == crc) {
        info->preview = true;
        memcpy(info->rgba, p->rgba, sizeof info->rgba);
        if (p->saved_at > 0) format_date(info, p->saved_at);
        if (p->level >= 1 && p->level <= 12) {
            info->level = p->level;
            info->section = p->section;
        }
    }
    SDL_free(p);
}

void slot_request(int index, bool load, bool backup) {
    if (index < 0 || index >= SLOT_COUNT || state_request_pending() || (!load && backup)) return;
    char path[1100];
    slot_path(path, index, backup, "");
    pending = index;
    previous = backup;
    if (load) {
        state_request_load(path);
        return;
    }
    SDL_PathInfo file;
    if (SDL_GetPathInfo(path, &file)) {
        const char *why = state_inspect(path, NULL);
        /* Never replace a known-good backup with a broken or foreign state. */
        if (why || !replace_copy(index, "")) {
            platform_state_done(true, false, why ? why : "backup failed");
            return;
        }
        replace_copy(index, ".preview");
    }
    state_request_save(path);
}

int slot_finished(bool save, bool ok) {
    int index = pending;
    pending = -1;
    if (index >= 0) {
        if (save && ok) save_preview(index);
        LOGI("slot", "%s %d backup=%d success=%d", save ? "write" : "read", index, previous, ok);
    }
    return index;
}
