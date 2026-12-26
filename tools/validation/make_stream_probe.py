"""Create a disposable texture census build tree. Never package it for play."""
from pathlib import Path
import shutil
import subprocess
import sys


def modify(output, file, pairs):
    path = output / file
    text = path.read_text(encoding="utf-8")
    for needle, replacement in pairs:
        if text.count(needle) != 1:
            raise ValueError(needle)
        text = text.replace(needle, replacement)
    path.write_text(text, encoding="utf-8", newline="\n")


def main():
    out = Path(sys.argv[1])
    out.mkdir()
    files = subprocess.check_output(["git", "ls-files", "-z", "--", "VERSION", "CMakeLists.txt",
                                     "cmake", "src", "third_party", "assets", "tools/overrides*",
                                     "tools/validation/test_guest.c", "packaging/icon/AppIcon.ico"])
    for f in files.decode().split("\0"):
        if f:
            (out / f).parent.mkdir(exist_ok=True, parents=True)
            shutil.copyfile(f, out / f)
    # Keep primitive setup, VRAM ownership and decoded lookup. No SDL device.
    # This cannot model GPU readbacks, durations or image quality.
    modify(out, "src/render/gpu_hw.c", [
        ("    H.win = win;", """    H.win = win;
    if (!cfg->headless) fatal("Probe requires --headless");
    LOGI("probe", "texture census only, no rendering");
    g_gpu_backend = &g_gpu_hw;
    texcache_init(4, cache_upload, cache_release);
    return true;"""),
        ("static void flush_draws(void) {", """static void flush_draws(void) {
    H.draw_count += H.ndraws;
    H.ndraws = H.nverts = 0;
    return;"""),
        ("static void refresh_read(void) {", "static void refresh_read(void) { H.dirty = false; return;"),
        ("    texcache_write(x, y, w, h, false);", "    texcache_write(x, y, w, h, false); return;"),
        ("    texcache_copy(sx, sy, w, h, dx, dy);", "    texcache_copy(sx, sy, w, h, dx, dy); return;"),
        ("static void hw_vram_sync(int x, int y, int w, int h) {",
         "static void hw_vram_sync(int x, int y, int w, int h) { return;"),
        ("static SDL_GPUTexture *cache_upload(const uint16_t *src, int w, int h) {",
         "static SDL_GPUTexture *cache_upload(const uint16_t *src, int w, int h) { return (SDL_GPUTexture *)&H;"),
        ("static void cache_release(SDL_GPUTexture *texture) {",
         "static void cache_release(SDL_GPUTexture *texture) { return;"),
        ("void render_present(void) {", "void render_present(void) { flush_draws();"),
        ("void render_shutdown(void) {", "void render_shutdown(void) { texcache_shutdown(); return;"),
    ])
    modify(out, "src/render/texcache.c", [
        ("    for (int scale = 1; scale < cache.scale; scale *= 2) {",
         "    w *= cache.scale; h *= cache.scale; if (0) {"),
    ])


if __name__ == "__main__":
    main()
