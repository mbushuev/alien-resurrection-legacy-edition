#pragma once
#include "ray_scene.h"
#include "texcache.h"

// The mesh is owned by the caller. Material tiles are copied from VRAM
// before upload so texture eviction cannot invalidate an off-screen hit.
typedef struct {
    unsigned rooms, triangles, quads, faces, nodes, materials;
    size_t bytes;
} SectionStats;

typedef void (*SectionEmitter)(const RayFace *face, const PanelSeed *light, int reverse);
SectionTree *section_build(const uint8_t *ram, const uint16_t *vram,
                           SectionStats *stats, SectionEmitter emit);

typedef struct { unsigned actors, doors, props, skipped, total, faces[96]; } DynamicStats;
unsigned dynamic_scene(const uint8_t *ram,const uint16_t *vram,RayTree *dest,
                       const float eye[3],unsigned generation,DynamicStats *stats);
