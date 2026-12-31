#pragma once
#include "ray_scene.h"
#include "texcache.h"

// Free bits between TPAGE and cached alpha. The water bit must stay
// independent. Match the material codes in shaders/skin.glsl.
enum {
    COAT_ADULT   = 0x0200u, COAT_WATER   = 0x0400u,
    COAT_EGG     = 0x0800u, COAT_HUGGER  = 0x0a00u,
    COAT_BURSTER = 0x1000u, COAT_QUEEN   = 0x1200u,
    COAT_NEWBORN = 0x1800u, COAT_CLONE   = 0x1a00u,
    COAT_ORGANIC = 0x1a00u
};
void section_coatings(const uint8_t *ram);
// Nearest validated liquid sheet covering the projection origin in XZ.
bool section_water_level(const float eye[3],float *height);
// Each event is (world x, world z, rest level, signed age). Negative
// ages encode impacts. Entry zero carries the count and swimmer XZ + level.
enum { WATER_SLOTS=12 };
typedef struct {
    float v[WATER_SLOTS+1][4];
    float direction[WATER_SLOTS][2]; // movement XZ, two axes per vec4
    float bow[4]; // horizontal axis, strength, crest offset
} WaterEvents;
bool section_water_shot(const float a[3],const float b[3],unsigned section,uint64_t tick);
void section_water_reset(void);
void section_water_tick(const uint8_t *ram,unsigned section,uint64_t tick,WaterEvents *out);
// Model-space emission sites. Valid only until the next coating rebuild.
typedef struct { unsigned kind,mask; float point[2][3]; } SkinOutlet;
enum { SKIN_LIP=1, SKIN_RIB, SKIN_HIP };
bool section_skin_face(unsigned page,unsigned palette,const uint16_t uv[3],
                       const float edges[3],float pos[3][3],float normals[3][3],unsigned *zone,const SkinOutlet **outlet);
unsigned section_coating(unsigned page,unsigned palette,unsigned rect);
unsigned section_grab_coating(unsigned page,unsigned palette,unsigned rect);

typedef struct {
    int16_t box[32][6];
    uint32_t count, reachable;
    float priority[32], aperture[32];
} LightRooms;

void section_light_rooms(LightRooms *s,const uint8_t *ram,const float eye[3]);
void section_rank_rooms(LightRooms *s,const float eye[3],const float forward[3]);
float section_panel_aperture(const LightRooms *s,const float p[3]);
float section_panel_priority(const LightRooms *s,const float p[3]);
bool section_light_reachable(const LightRooms *s,const float p[3]);

// The mesh is owned by the caller. Material tiles are copied from VRAM
// before upload so texture eviction cannot invalidate an off-screen hit.
typedef struct {
    unsigned vertices, changes, changed[SECTION_MATERIALS];
    bool colors;
} SectionUpdate;
const SectionPaint *section_update(const uint8_t *ram,const uint16_t *vram,SectionUpdate *update);

typedef struct {
    unsigned rooms, triangles, quads, faces, nodes, materials, translucent;
    size_t bytes;
    TextureKey surface[SECTION_MATERIALS]; // MAP materials in first-use order, no guest pointers
} SectionStats;

typedef void (*SectionEmitter)(const RayFace *face, const PanelSeed *light, int reverse);
void section_lights(const uint8_t *ram, SectionEmitter emit);
typedef struct { float pos[3],color[3],normal[3],radius,aperture,power,score; } SectionLamp;
void section_raster_lamps(const uint8_t *ram,const uint16_t *vram);
unsigned section_lamps(const uint8_t *ram,const LightRooms *rooms,const float eye[3],
                       SectionLamp *out,unsigned limit);
enum { SECTION_PROJECTORS=4 };
typedef struct {
    float pos[SECTION_PROJECTORS][3], gain[SECTION_PROJECTORS];
    uint64_t frame;
    unsigned count;
} SectionLampHistory;
unsigned section_projectors(const uint8_t *ram,const LightRooms *rooms,const float eye[3],
                            SectionLamp out[SECTION_PROJECTORS],SectionLampHistory *history,uint64_t frame);
void section_prewarm(const uint8_t *ram, const uint16_t *vram);
// Optional single-writer storage. The renderer owns and frees scratch.tree.
// No guest data is retained for reuse across section builds.
typedef struct { SectionTree *tree; size_t capacity; } SectionScratch;
SectionTree *section_rebuild(SectionScratch *scratch, const uint8_t *ram, const uint16_t *vram,
                             SectionStats *stats, SectionEmitter emit, bool hardware);
SectionTree *section_build(const uint8_t *ram, const uint16_t *vram,
                           SectionStats *stats, SectionEmitter emit, bool hardware);

// Cursor over model UVs resident in this section, before actor creation.
typedef struct {
    unsigned group, face, surface;
    unsigned char residents[12], resident_count, ready;
    bool dense_prop;
} ModelCursor;
void section_prioritize_models(const uint8_t *ram, ModelCursor *cursor, bool restore);
bool section_next_texture(const uint8_t *ram, ModelCursor *cursor, TextureKey *key, bool variants);

typedef struct {
    unsigned actors, doors, props, skipped, total, faces[96], morphs;
    uint16_t travel[96];
} DynamicStats;
// Optional second index after the solid geometry in the same upload.
// The visibility pass visits only the solid range.
typedef struct { unsigned glass, sprites, nodes, sparks; } LayerStats;
// The first 'strips' faces are live additive triangles already at first_face.
typedef uint32_t (*SpriteTint)(unsigned page,unsigned clut,const float pos[3],uint32_t rgb,bool world);
LayerStats section_layers(RayTree *dst,unsigned first_node,unsigned first_face,unsigned glass,unsigned strips,
                          SpriteTint tint);
void section_local_doors(const uint8_t *ram,const uint16_t *vram,const float eye[3],unsigned generation);
unsigned dynamic_scene(const uint8_t *ram,const uint16_t *vram,RayTree *dest,
                       const float eye[3],unsigned generation,DynamicStats *stats);
unsigned dynamic_scene_build(const uint8_t *ram,const uint16_t *vram,RayTree *dest,
                       const float eye[3],unsigned generation,DynamicStats *stats, bool hardware);
