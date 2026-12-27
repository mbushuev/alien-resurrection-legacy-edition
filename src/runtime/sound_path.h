#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Camera observations are also needed when PGXP is disabled. */
bool spu_uses_listener(void);

/* US disc. Build one read-only room graph per listener update. */
typedef struct {
    int listener, source;
    float door, bend, via[3];
    bool redirected;
} SoundPath;

bool sound_path_begin(const float ear[3]);
SoundPath sound_path_to(const float emitter[3], uint32_t actor);
void sound_path_walls(float spans[6]);
