#include "flashlight_sfx.h"
#include <math.h>
#include <stddef.h>

enum { RATE = 44100, TAIL = RATE / 8 };
static int16_t samples[2][TAIL];
static const int16_t *playing;
static int cursor;

/* Short switch travel, a spring detent and the hollow tool casing.
 * Use a private noise generator so the mixer cannot change gameplay RNG.
 * Generate each mono sound once. No file I/O or resampling on the audio path. */
static float impact(float t, float pitch, float grit) {
    if (t <= 0.0f || t > 0.074f) return 0.0f;
    float phase = t * pitch * 6.2831853f;
    float body = 0.30f * sinf(phase * 286) * expf(-t * 93);
    float rim = (0.32f * sinf(phase * 1337) + 0.19f * sinf(phase * 2129)) * expf(-t * 246);
    float contact = grit * (0.85f * expf(-t * 460) + 0.15f * expf(-t * 96));
    return fminf(1, t * 3600) * (body + rim + contact);
}

void flashlight_sfx_init(void) {
    for (int on = 0; on < 2; ++on) {
        uint32_t seed = 0x1979u + on;
        float low = 0, mid = 0, dc = 0;
        for (int i = 0; i < TAIL; ++i) {
            seed = 1664525u * seed + 1013904223u;
            float hiss = (float)(seed >> 8) / 8388608.0f - 1;
            mid += 0.65f * (hiss - mid);
            low += 0.14f * (mid - low);
            float grit = mid - low;
            float t = (float)i / RATE;
            float x = impact(t, on ? 0.85f : 1.06f, grit) * (on ? 0.56f : 0.80f);
            x += impact(t - (on ? 0.0145f : 0.009f), on ? 1.13f : 0.74f, grit) * (on ? 0.94f : 0.62f);
            x += impact(t - (on ? 0.032f : 0.021f), 0.69f, grit) * 0.18f;
            // Small, damped electrical transient behind the contact.
            float hz = on ? 740 + 3400 * t : 620 - 1800 * t;
            x += 0.045f * sinf(6.2831853f * hz * t) * expf(-t * 42);
            dc += 0.009f * (x - dc);
            float end = fminf(1, (TAIL - 1 - i) / 400.0f);
            samples[on][i] = (int16_t)((x - dc) * 7800 * end);
        }
    }
}

void flashlight_sfx_start(bool on) {
    playing = samples[on];
    cursor = 0;
}

void flashlight_sfx_stop(void) {
    playing = NULL;
}

void flashlight_sfx_mix(int16_t *stereo, int frames) {
    if (!playing) return;
    for (int i = 0; i < frames; ++i) {
        int32_t sample = playing[cursor++];
        for (int ch = 0; ch < 2; ++ch) {
            int32_t value = stereo[2 * i + ch] + sample;
            stereo[2 * i + ch] = (int16_t)(value > 32767 ? 32767 : value < -32768 ? -32768 : value);
        }
        if (cursor >= TAIL) {
            playing = NULL;
            return;
        }
    }
}
