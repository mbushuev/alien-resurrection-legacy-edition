#pragma once
#include "ray_scene.h"
#include "texcache.h"

// The mesh is owned by the caller. Material tiles are copied from VRAM
// before upload so texture eviction cannot invalidate an off-screen hit.
typedef struct {
    unsigned rooms, triangles, quads, faces, nodes, materials, translucent;
    size_t bytes;
} SectionStats;

typedef void (*SectionEmitter)(const RayFace *face, const PanelSeed *light, int reverse);
SectionTree *section_build(const uint8_t *ram, const uint16_t *vram,
                           SectionStats *stats, SectionEmitter emit);

typedef struct {
    unsigned actors, doors, props, skipped, total, faces[96], morphs;
} DynamicStats;
// Optional second index after the solid geometry in the same upload.
// The visibility pass visits only the solid range.
typedef struct { unsigned glass, sprites, nodes; } LayerStats;
LayerStats section_layers(RayTree *dst,unsigned first_node,unsigned first_face,unsigned glass);
unsigned dynamic_scene(const uint8_t *ram,const uint16_t *vram,RayTree *dest,
                       const float eye[3],unsigned generation,DynamicStats *stats);
