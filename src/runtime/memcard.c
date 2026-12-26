/*
 * Memory card images in the standard raw 128 KiB layout (compatible with
 * emulator .mcr files): block 0 holds the header and 15 directory frames,
 * blocks 1-15 hold save data (8 KiB each).
 */
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif
#include <SDL3/SDL_filesystem.h>

#include "memcard.h"
#include "psx.h"

#define CARD_SIZE 0x20000
#define FRAME 128
#define BLOCK 8192

static uint8_t g_card[2][CARD_SIZE];
static bool g_loaded[2];
static bool g_dirty[2];
static bool g_on_disk[2];
static uint8_t g_persisted[2][CARD_SIZE];

static void card_path(int port, char *out, size_t n) {
    snprintf(out, n, "%s/memcard%d.mcr", platform_data_dir(), port);
}

static void frame_checksum(uint8_t *f) {
    uint8_t x = 0;
    for (int i = 0; i < 127; i++)
        x ^= f[i];
    f[127] = x;
}

static void card_format_mem(uint8_t *card) {
    memset(card, 0, CARD_SIZE);
    card[0] = 'M';
    card[1] = 'C';
    frame_checksum(card);
    for (int i = 1; i < 16; i++) {
        uint8_t *f = card + i * FRAME;
        f[0] = 0xA0;
        f[8] = 0xFF;
        f[9] = 0xFF;
        frame_checksum(f);
    }
    for (int i = 16; i < 36; i++) {
        uint8_t *f = card + i * FRAME;
        memset(f, 0, FRAME);
        f[0] = f[1] = f[2] = f[3] = 0xFF;
        f[8] = f[9] = 0xFF;
        frame_checksum(f);
    }
    card[63 * FRAME] = 'M';
    card[63 * FRAME + 1] = 'C';
    frame_checksum(card + 63 * FRAME);
}

static bool read_card(FILE *f, uint8_t *data) {
    return fread(data, 1, CARD_SIZE, f) == CARD_SIZE && fgetc(f) == EOF &&
           !ferror(f) && data[0] == 'M' && data[1] == 'C';
}

/* Exclusive creation must work even with Windows CRTs that ignore fopen's x. */
static bool create_card(const char *path, const uint8_t *data) {
#ifdef _WIN32
    int fd = _open(path, _O_BINARY | _O_WRONLY | _O_CREAT | _O_EXCL, _S_IREAD | _S_IWRITE);
    if (fd < 0)
        return false;
    bool ok = _write(fd, data, CARD_SIZE) == CARD_SIZE;
    ok &= _close(fd) == 0;
#else
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0)
        return false;
    bool ok = write(fd, data, CARD_SIZE) == CARD_SIZE;
    ok &= close(fd) == 0;
#endif
    if (!ok)
        remove(path);
    return ok;
}

bool memcard_import(const char *source) {
    uint8_t data[CARD_SIZE];
    FILE *f = fopen(source, "rb");
    bool valid = f && read_card(f, data);
    if (f)
        fclose(f);
    /* Check the header, directory checksums and next-block indices. */
    for (int i = 0; valid && i <= 15; i++) {
        const uint8_t *p = data + i * FRAME;
        uint8_t sum = 0;
        for (int j = 0; j < FRAME; j++)
            sum ^= p[j];
        int next = p[8] | (p[9] << 8);
        valid = !sum && (!i || next < 15 || next == 0xFFFF);
    }
    if (!valid) {
        LOGE("card", "expected a readable, valid raw 128 KiB PS1 memory card");
        return false;
    }
    char path[1100];
    card_path(0, path, sizeof path);
    if (!SDL_CreateDirectory(platform_data_dir()) || !create_card(path, data)) {
        LOGE("card", "slot already occupied or cannot create %s. No card replaced.", path);
        return false;
    }
    LOGI("card", "imported a copy to %s", path);
    return true;
}

static void card_load(int port) {
    if (g_loaded[port])
        return;
    char path[1100];
    card_path(port, path, sizeof path);
    FILE *f = fopen(path, "rb");
    if (f) {
        bool ok = read_card(f, g_card[port]);
        fclose(f);
        if (!ok) {
            LOGE("card", "invalid card, refusing to replace %s", path);
            exit(1);
        }
        g_on_disk[port] = true;
        memcpy(g_persisted[port], g_card[port], CARD_SIZE);
        LOGI("card", "loaded %s", path);
    } else if (errno == ENOENT) {
        /* Leave the slot available for explicit import until the first save. */
        card_format_mem(g_card[port]);
    } else {
        LOGE("card", "cannot read %s, refusing to replace it", path);
        exit(1);
    }
    g_loaded[port] = true;
}

/* Refuse stale writes if another session or a restore changed the slot. */
static bool unchanged(int port, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f)
        return false;
    uint8_t current[CARD_SIZE];
    bool match = read_card(f, current) && !memcmp(current, g_persisted[port], CARD_SIZE);
    fclose(f);
    return match;
}

void memcard_flush(int port) {
    if (!g_dirty[port])
        return;
    char path[1100], tmp[1120];
    card_path(port, path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    SDL_CreateDirectory(platform_data_dir());
    /* Never truncate a card in place or replace a file that appeared after boot. */
    bool ok = create_card(g_on_disk[port] ? tmp : path, g_card[port]);
    if (ok && g_on_disk[port] && (!unchanged(port, path) || !SDL_RenamePath(tmp, path))) {
        remove(tmp);
        ok = false;
    }
    if (!ok) {
        LOGE("card", "cannot safely write %s", path);
        return;
    }
    memcpy(g_persisted[port], g_card[port], CARD_SIZE);
    g_on_disk[port] = true;
    g_dirty[port] = false;
}

void memcard_init_all(void) {
    card_load(0);
    card_load(1);
}

bool memcard_present(int port) {
    /* only the first slot has a card inserted */
    card_load(port & 1);
    return (port & 1) == 0;
}

static uint8_t *dir_frame(int port, int idx) {
    return g_card[port] + (idx + 1) * FRAME;
}

static uint32_t rd32le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}
static void wr32le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

bool memcard_dir_entry(int port, int idx, char *name, uint32_t *size) {
    card_load(port);
    uint8_t *f = dir_frame(port, idx);
    if (f[0] != 0x51)
        return false;
    memcpy(name, f + 10, 20);
    name[20] = 0;
    *size = rd32le(f + 4);
    return true;
}

bool memcard_match(const char *pat, const char *name) {
    if (!*pat)
        return !*name;
    if (*pat == '*')
        return true;
    if (*pat == '?' ? *name != 0 : *pat == *name)
        return memcard_match(pat + 1, name + 1);
    return false;
}

int memcard_find(int port, const char *name, uint32_t *size) {
    card_load(port);
    for (int i = 0; i < 15; i++) {
        uint8_t *f = dir_frame(port, i);
        if (f[0] == 0x51 && !strncmp((const char *)f + 10, name, 20)) {
            *size = rd32le(f + 4);
            return i;
        }
    }
    return -1;
}

bool memcard_file_size(int port, int slot, uint32_t *size) {
    uint8_t *f = dir_frame(port, slot);
    *size = rd32le(f + 4);
    return true;
}

static int block_of(int port, int slot, uint32_t off) {
    if (slot < 0 || slot >= 15 || off >= 15 * BLOCK)
        return -1;
    int blk = slot;
    for (uint32_t k = off / BLOCK; k > 0; k--) {
        uint8_t *f = dir_frame(port, blk);
        int next = f[8] | (f[9] << 8);
        if (next >= 15)
            return -1;
        blk = next;
    }
    return blk;
}

void memcard_file_io(int port, int slot, uint32_t off, uint8_t *buf,
                     uint32_t len, bool write) {
    for (uint32_t i = 0; i < len; i++) {
        int blk = block_of(port, slot, off + i);
        if (blk < 0)
            return;
        uint8_t *p = g_card[port] + (blk + 1) * BLOCK + ((off + i) % BLOCK);
        if (write) {
            *p = buf[i];
            g_dirty[port] = true;
        } else {
            buf[i] = *p;
        }
    }
}

int memcard_create(int port, const char *name, int blocks) {
    card_load(port);
    if (blocks < 1 || blocks > 15)
        return -1;
    uint32_t dummy;
    if (memcard_find(port, name, &dummy) >= 0)
        return -1;
    int free_idx[15], nf = 0;
    for (int i = 0; i < 15; i++) {
        uint8_t s = dir_frame(port, i)[0];
        if (s == 0xA0 || s == 0xA1 || s == 0xA2 || s == 0xA3)
            free_idx[nf++] = i;
    }
    if (nf < blocks)
        return -1;
    for (int k = 0; k < blocks; k++) {
        uint8_t *f = dir_frame(port, free_idx[k]);
        memset(f, 0, FRAME);
        f[0] = (k == 0) ? 0x51 : (k == blocks - 1 ? 0x53 : 0x52);
        if (k == 0 && blocks == 1)
            f[0] = 0x51;
        if (k == 0) {
            wr32le(f + 4, (uint32_t)blocks * BLOCK);
            snprintf((char *)f + 10, 21, "%s", name);
        }
        int next = (k + 1 < blocks) ? free_idx[k + 1] : 0xFFFF;
        f[8] = (uint8_t)next;
        f[9] = (uint8_t)(next >> 8);
        frame_checksum(f);
        memset(g_card[port] + (free_idx[k] + 1) * BLOCK, 0, BLOCK);
    }
    g_dirty[port] = true;
    memcard_flush(port);
    LOGI("card", "created %s (%d blocks) at slot %d", name, blocks,
         free_idx[0]);
    return free_idx[0];
}

bool memcard_delete(int port, const char *name) {
    uint32_t size;
    int blk = memcard_find(port, name, &size);
    if (blk < 0)
        return false;
    for (int k = 0; k < 15 && blk >= 0 && blk < 15; k++) {
        uint8_t *f = dir_frame(port, blk);
        int next = f[8] | (f[9] << 8);
        f[0] = (uint8_t)(0xA0 | (f[0] & 0x0F));
        frame_checksum(f);
        blk = next == 0xFFFF ? -1 : next;
    }
    g_dirty[port] = true;
    memcard_flush(port);
    return true;
}

bool memcard_rename(int port, const char *from, const char *to) {
    uint32_t size;
    int blk = memcard_find(port, from, &size);
    if (blk < 0)
        return false;
    uint8_t *f = dir_frame(port, blk);
    memset(f + 10, 0, 21);
    snprintf((char *)f + 10, 21, "%s", to);
    frame_checksum(f);
    g_dirty[port] = true;
    memcard_flush(port);
    return true;
}

bool memcard_format(int port) {
    card_load(port);
    card_format_mem(g_card[port]);
    g_loaded[port] = true;
    g_dirty[port] = true;
    memcard_flush(port);
    return true;
}

void memcard_sector_io(int port, int sector, uint8_t *buf, bool write) {
    card_load(port);
    if (sector < 0 || sector >= CARD_SIZE / FRAME) {
        memset(buf, 0, FRAME);
        return;
    }
    uint8_t *p = g_card[port] + sector * FRAME;
    if (write) {
        memcpy(p, buf, FRAME);
        g_dirty[port] = true;
        memcard_flush(port);
    } else {
        memcpy(buf, p, FRAME);
    }
}
