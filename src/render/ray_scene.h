#pragma once
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

// GPU layout shared with room_ray.glsl. No pointers to live texture tiles.
enum { RAY_LIMIT = 4096, RAY_NODES = RAY_LIMIT*2 };
typedef struct {
    float a[4], ab[4], ac[4];  // world vertices, packed modulation in w
    float uv[3][2];
    uint32_t mask[2];
    uint32_t cut[128];         // 64 x 64 binary coverage, see room_mesh.glsl
    uint32_t texel[64];         // filtered RGBA8 copy of the source tile
} RayFace;
typedef struct { float lo[4], hi[4]; } RayNode;
typedef struct {
    RayNode node[RAY_NODES];
    RayFace face[RAY_LIMIT];
} RayTree;

void ray_scene_reset(void);
void ray_scene_begin(uint32_t epoch, uint64_t frame, const float eye[3]);
void ray_scene_add(const RayFace *face);
void ray_scene_door(const RayFace *faces,unsigned count);
size_t ray_scene_build(RayTree *dst, unsigned *nodes, unsigned *retained);

// Single-writer scratch for up to RAY_LIMIT moving faces. Consumed
// by the next dynamic ray_scene_index call, with a separate output.
RayFace *ray_scene_staging(void);

// A separate immutable index for all rooms in one loaded MAP.
enum { SECTION_LIMIT=32768, SECTION_NODES=SECTION_LIMIT*2 };
// MAP vertex indices are 16-bit offsets in words with a stride of 3.
// Keep the mutable payload separate from the BVH, including on Ray Query.
enum { SECTION_COLORS=21848, SECTION_MATERIALS=512, SECTION_SIDE=16 };
typedef struct {
    uint32_t rgb[SECTION_COLORS];
    uint32_t tile[SECTION_MATERIALS][SECTION_SIDE*SECTION_SIDE];
} SectionPaint;
typedef struct {
    SectionPaint paint;
    RayNode node[SECTION_NODES];
    RayFace face[];
} SectionTree;
unsigned ray_scene_index(RayNode *nodes, RayFace *dst, const RayFace *faces, unsigned count, bool immutable);
