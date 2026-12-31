/*
 * Stage 6: Modern Per-Pixel Lighting & 2048x2048 Flashlight Shadow Map Manager.
 *
 * Frame buffers populated by the game lighting adapter.
 */
#pragma once

#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stdint.h>

#include "reborn_scene.h"
#include "effects.h"

#ifdef __cplusplus
extern "C" {
#endif

extern RebornEffects g_effects;
void render_set_effects(RebornEffects next);
extern bool g_modern_lighting;
extern bool g_dynamic_shadows;
extern bool g_contrast_lighting;
extern bool g_lens_flares;
extern bool g_trace_lighting;
extern bool g_stage6_force_flashlight;
extern bool g_disable_lamp_shadows;
extern bool g_disable_room_relight;
extern bool g_disable_room_masks;
extern bool g_disable_room_shadows;
extern bool g_disable_light_bounce;
extern bool g_disable_light_specular;
extern bool g_disable_path_rear;
extern bool g_test_pt_phase, g_test_shadow_phase;
extern unsigned g_disable_dynamic_rear;
extern bool g_disable_reflections, g_disable_traced_reflections, g_color_grading, g_ray_tracing, g_path_tracing, g_path_shadows;
uint32_t stage6_connected_rooms(void);
float stage6_panel_aperture(const float p[3]);
float stage6_panel_priority(const float p[3]);
bool stage6_light_reachable(const float p[3]);
bool stage6_is_lamp(uint32_t p);
void stage6_reset_history(void);
uint16_t stage6_traversal_radius(uint32_t p, uint16_t raw);
bool stage6_vertex_light(uint32_t p, uint16_t out[4]);

typedef struct Stage6FrameState {
    RebornLight lights[STAGE6_MAX_LIGHTS];
    uint32_t cells[STAGE6_MAX_CELLS][2]; /* SSBO tail, adjacent to lights */
    uint32_t cell_count;
    uint32_t room_count, room_index[STAGE6_ROOM_SHADOWS];
    float cube_axis[3][4];
    float view_to_world[3][4];
    uint32_t light_count;
    float ambient_rgb[3];
    float fog_rgb[3];
    float fog_start;
    float fog_end;
    float light_view_proj[16]; /* column-major mat4 for GLSL */
    bool has_shadow_caster;
    float world_to_gte_scale;
    float metric_y, eye_z;
    uint32_t epoch;
} Stage6FrameState;

/* Called from ALIEN_8001DB54 (lights_update) to snapshot active lights */
void stage6_extract_frame_lights(void);

/* Called right before 3D GPU flush when g_camera.view is fresh for the current frame,
 * transforming world-space lights into exact current camera space (zero 1-frame lag). */
struct EffectLights;
typedef void (*ParticleGeometry)(struct EffectLights *);
void stage6_sync_camera_lights(ParticleGeometry geometry);
uint32_t stage6_smoke_rgb(unsigned page,unsigned clut,const float pos[3],
                          uint32_t rgb,bool world);

void stage6_build_cube_face(float out[16], const Stage6GpuLight *l, uint32_t face);

/* Access latest frame state for gpu_hw.c */
const Stage6FrameState *stage6_get_frame(void);

/* Build a standard right/left-handed GTE camera-space shadow projection matrix
 * for a spotlight at cam-space `eye`, looking along `dir` (unit vector). */
void stage6_build_spot_matrix(float out_col_major[16],
                              const float eye[3], const float dir[3],
                              float fov_rad, float near_z, float far_z);

#ifdef __cplusplus
}
#endif
