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
    uvec4 tlas;
#ifdef AIR_PATH
    vec4 medium;
    vec4 puffs[16];
#else
    vec4 liquid;
    vec4 wake[20];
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

vec3 hit_rgb(int id,vec3 w) {
    return modulation(GEO(id).a.w)*w.x+modulation(GEO(id).ab.w)*w.y+modulation(GEO(id).ac.w)*w.z;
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
    uvec4 color[5462];
    uvec4 image_rgb[32768];
    Box nodes[65536];
    FaceBlock faces[];
} section_tree;
#define tree section_tree
vec3 section_color(uint k) {
    return unpackUnorm4x8(tree.color[k>>2][k&3u]).rgb*(255.0/128.0);
}
vec3 section_rgb(int id,vec3 w) {
    uvec3 idx=DETAIL(id).tile[0].yzw;
    return section_color(idx.x)*w.x+section_color(idx.y)*w.y+section_color(idx.z)*w.z;
}
#define MAP_PAINT
#define hit_rgb section_rgb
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
#undef hit_rgb
#undef MAP_PAINT
#undef face_texel
#undef tree
#endif
#ifdef USE_RQ
#include "rq_scene.glsl"
#endif
