#pragma once
#include <stdbool.h>
#include <stdint.h>

void flashlight_sfx_init(void);
void flashlight_sfx_start(bool on);
void flashlight_sfx_stop(void);
void flashlight_sfx_mix(int16_t *stereo, int frames);
