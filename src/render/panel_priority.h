#pragma once
#include <stdbool.h>

// Keep the record stride and capacity in sync with Fixtures in reflection.frag.
typedef struct {
    float center[3], size;
    float rgb[3], weight;
    float tangent[3], half_width;
    float bitangent[3], half_height;
} PanelLight;

enum { PANEL_COLS = 8, PANEL_TILE = 256, PANEL_CACHE = 256, PANEL_FADE_STEPS = 8 };

// Each active fixture owns a tile. Round up only on growth, so moving
// between connected rooms does not continually recreate the depth atlas.
static inline unsigned panel_rows(unsigned count) {
    unsigned rows=4;
    while (rows*PANEL_COLS<count && rows*PANEL_COLS<PANEL_CACHE) rows*=2;
    return rows;
}

// No ranking by view direction. Eligibility is independent for each lamp.
// Do not advance the fade twice when a frame is drawn in several batches.
static inline unsigned panel_step(unsigned level, bool eligible, bool fresh, bool advance) {
    if (!eligible) return 0;
    if (!level) return fresh ? PANEL_FADE_STEPS : 1;
    return advance && level<PANEL_FADE_STEPS ? level+1 : level;
}
