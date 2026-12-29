/* Standalone host test. Use a fresh, empty test directory, never a player profile. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL_filesystem.h>
#include "memcard.h"
#include "psx.h"

static const char *dir;
const char *platform_data_dir(void) { return dir; }
void log_msg(int level, const char *tag, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

#define CHECK(expr) do { if (!(expr)) { fprintf(stderr, "failed: %s\n", #expr); return 1; } } while (0)

int main(int argc, char **argv) {
    CHECK(argc == 2 && strlen(argv[1]) < 950);
    dir = argv[1];
    CHECK(!SDL_GetPathInfo(dir, NULL) && SDL_CreateDirectory(dir));
    char path[1100];
    snprintf(path, sizeof path, "%s/memcard0.mcr", dir);
    memcard_init_all();
    CHECK(!SDL_GetPathInfo(path, NULL));
    int slot = memcard_create(0, "ARLE_TEST", 2);
    CHECK(slot == 0);
    uint8_t bytes[] = {7, 11, 23, 41};
    memcard_file_io(0, slot, 8190, bytes, sizeof bytes, true);
    memcard_flush(0);
    FILE *f = fopen(path, "rb");
    CHECK(f && !fseek(f, 8192 + 8190, SEEK_SET));
    uint8_t copy[4];
    CHECK(fread(copy, 1, sizeof copy, f) == sizeof copy && !memcmp(bytes, copy, sizeof copy));
    CHECK(!fclose(f));

    /* An external edit must win, including when Reborn tries to save again. */
    f = fopen(path, "r+b");
    CHECK(f && !fseek(f, 8192 + 8190, SEEK_SET) && fputc(99, f) == 99 && !fclose(f));
    memcard_file_io(0, slot, 8190, bytes, sizeof bytes, true);
    memcard_flush(0);
    f = fopen(path, "rb");
    CHECK(f && !fseek(f, 8192 + 8190, SEEK_SET) && fgetc(f) == 99 && !fclose(f));
    puts("PASS: blank slot, two-block save, replacement, stale write refusal");
    return 0;
}
