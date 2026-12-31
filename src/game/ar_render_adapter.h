#pragma once
#include "ar_section_scene.h"
#include "../render/air.h"

// Read live only at the original capture sites. The guest can swap maps
// between draw and present, so a process-global cached snapshot is unsafe.
bool ar_supported(void);
uint16_t ar_section(void);
uint16_t ar_phase(void);
uint8_t ar_level(void);
uint16_t ar_atlas(void);
uint32_t ar_map(void);
uint32_t ar_demo_state(void);
bool ar_campaign_section(unsigned id);
bool ar_title_background(void);
bool ar_lighting_scene(void);
bool ar_swimming(void);
bool ar_water_tinted(void);
bool ar_water_warp(float warp[64][2]);
struct EffectLights;
void ar_particle_triangle(struct EffectLights *fx,unsigned page,unsigned palette,
                          const float *a,const float *b,const float *c,unsigned brightness);
bool ar_smoke(unsigned page,unsigned palette);
bool ar_rig_emitter(float centre[3]);
void ar_air_frame(AirField *field,bool fog);
typedef enum { TILE_OTHER, TILE_SIGN, TILE_RAIL, TILE_RAIL_SIDE } DepthTile;
DepthTile ar_depth_tile(uint16_t page,uint32_t rect);

// Bind the active memory image only inside the adapter.
unsigned ar_dynamic_scene_build(RayTree *dest, const float eye[3], unsigned generation, DynamicStats *stats, bool hardware);
void ar_section_local_doors(const float eye[3], unsigned generation);
void ar_section_raster_lamps(void);
SectionTree *ar_section_rebuild(SectionScratch *scratch, SectionStats *stats, SectionEmitter emit, bool hardware);
const SectionPaint *ar_section_update(SectionUpdate *update);
void ar_section_lights(SectionEmitter emit);
void ar_section_coatings(void);
void ar_section_water_tick(unsigned section, uint64_t tick, RebornWake *out);
void ar_section_prioritize_models(ModelCursor *cursor, bool restore);
bool ar_section_next_texture(ModelCursor *cursor, TextureKey *key, bool variants);
void ar_section_prewarm(void);
