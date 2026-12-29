// Threaded world BVH shared by the irradiance grid and glossy pass.
// See ray_scene.h. The SSBO follows the sampled images in set two.
#define RAY_SET 2
#include "room_mesh.glsl"
#ifdef SECTION_PATH
struct Emitter { vec4 pos; vec4 rgb; vec4 axis; };
#endif
layout(set=3,binding=0,std140) uniform TraceView {
    vec4 world[3];
    vec4 rect;
    vec4 cam;
    vec4 grid;
    vec4 options; // node count, eye offset, glossy, diffuse
    vec4 reuse;   // offset into preceding grid, phase or -1 on invalidation
#ifdef SECTION_PATH
    vec4 old_view[3];
    vec4 old_rect;
    vec4 old_cam;
    vec4 path; // section node count, sequence index, history weight, range
    Emitter source[64];
#ifdef USE_RQ
    uvec4 tlas;
#endif
#endif
} u;

vec3 pivot() {
    return vec3(u.world[0].w,u.world[1].w,u.world[2].w);
}
vec3 world_vec(vec3 v) {
    return vec3(dot(u.world[0].xyz,v),dot(u.world[1].xyz,v),dot(u.world[2].xyz,v));
}
vec3 modulation(float rgb) {
    return unpackUnorm4x8(uint(rgb)).rgb*(255.0/128.0);
}

#define NODE_COUNT u.options.x
#define blocked_tree blocked_local
#define cast_tree local_hit
#include "trace_tree.glsl"
#undef NODE_COUNT
#undef blocked_tree
#undef cast_tree
vec3 cast_room(vec3 org, vec3 dir, inout float reach, out vec3 normal) {
    vec3 albedo;
    uint kind;
    return local_hit(org,dir,reach,normal,albedo,kind,0u);
}
#ifdef SECTION_PATH
layout(set=2,binding=RAY_BINDING+1,std430) readonly buffer Section {
    Box nodes[65536];
    FaceBlock faces[];
} section_tree;
#define tree section_tree
#define face_texel section_tile
#define tile_uv section_uv
#define NODE_COUNT u.path.x
#define blocked_tree blocked_section
#define cast_tree section_hit
#include "trace_tree.glsl"
#undef NODE_COUNT
#undef blocked_tree
#undef cast_tree
#undef tile_uv
#undef face_texel
#undef tree
#endif
#ifdef USE_RQ
#include "rq_scene.glsl"
#endif
