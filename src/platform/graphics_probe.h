/* Private AURIGA worker. Frame times include guest simulation and the final
 * display pass. No sync to a monitor, input, screenshots or readbacks. */
#pragma once
#include "graphics_tune.h"

static struct {
    int width, height, wide;
    GraphicsResult result;
    Uint64 previous;
    int count, blocks[256], chapters;
} probe;

static void probe_parse(const char *value) {
    char tail;
    if (sscanf(value, "%2d:%5dx%5d:%1d%c", &probe.result.tier, &probe.width,
               &probe.height, &probe.wide, &tail) != 4 ||
        probe.result.tier < 0 || probe.result.tier >= GRAPHICS_COUNT ||
        probe.width < 320 || probe.width > 8192 || probe.height < 200 ||
        probe.height > 8192 || probe.width * probe.height > 34000000 || probe.wide > 1)
        fatal("Invalid graphics sample");
}

static int probe_compare(const void *a, const void *b) {
    int x = *(const int *)a, y = *(const int *)b;
    return (x > y) - (x < y);
}

static void probe_finish(void) {
    GraphicsResult r = probe.result;
    if (probe.chapters != 2 || !r.frames) fatal("Incomplete graphics sample");
    render_shutdown();
    printf("RESULT %d %d %d %d %d %d %d\n", r.tier, r.msaa, r.hardware,
           r.frames, r.mean_us, r.p95_us, r.worst_us);
    fflush(stdout);
}

/* Discard loading and the first 60 frames in each section. Sample in
 * blocks of eight without serializing the GPU between blocks. */
static void probe_frame(void) {
    const unsigned warm = 60, duration = auriga_duration();
    unsigned tick = auriga_ticks;
    if (tick == 1 || tick % 120 == 0) {
        printf("SCENE %u %u %u\n", auriga_chapter, tick, duration);
        fflush(stdout);
    }
    if (tick < warm) return;
    if (tick == warm) {
        if (!SDL_WaitForGPUIdle(render_gpu_device())) fatal("Graphics sample warmup");
        probe.previous = SDL_GetTicksNS();
        probe.count = 0;
        return;
    }
    const unsigned end = warm + (duration - warm) / 8 * 8;
    if ((tick - warm) % 8 || tick > end) return;
    if (tick == end && !SDL_WaitForGPUIdle(render_gpu_device())) fatal("Graphics sample drain");
    Uint64 now = SDL_GetTicksNS();
    if (probe.count >= 256 || now <= probe.previous || now - probe.previous > 30000000000ull)
        fatal("Unusable graphics sample");
    probe.blocks[probe.count++] = (int)((now - probe.previous) / 8000);
    probe.previous = now;
    if (tick != end) return;

    int n = probe.count, total = 0, rolling = 0;
    GraphicsResult *r = &probe.result;
    for (int i = 0; i < n; ++i) {
        total += probe.blocks[i];
        rolling += probe.blocks[i];
        if (i >= 4) rolling -= probe.blocks[i - 4];
        if (i >= 3 && rolling / 4 > r->worst_us) r->worst_us = rolling / 4;
    }
    qsort(probe.blocks, n, sizeof(int), probe_compare);
    int p95 = probe.blocks[(n * 95 - 1) / 100];
    if (total / n > r->mean_us) r->mean_us = total / n;
    if (p95 > r->p95_us) r->p95_us = p95;
    r->frames += n * 8;
    ++probe.chapters;
}
