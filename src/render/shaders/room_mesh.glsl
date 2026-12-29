struct Box { vec4 lo; vec4 hi; };
// One cache line per triangle in the hot traversal loop. Fetch
// coverage and colour only after a hit. See upload_faces in gpu_hw.c.
struct Geometry { vec4 a; vec4 ab; vec4 ac; vec4 uv01; };
struct Detail { vec2 uv2; uvec2 mask; uvec4 cut[32]; uvec4 tile[16]; };
struct FaceBlock { Geometry geo[64]; Detail detail[64]; };
#define GEO(k) tree.faces[(k)>>6].geo[(k)&63]
#define DETAIL(k) tree.faces[(k)>>6].detail[(k)&63]
layout(set=RAY_SET,binding=RAY_BINDING,std430) readonly buffer Scene {
#ifdef SECTION_SHADOW
    uvec4 color[5462];
    uvec4 image_rgb[32768];
    Box nodes[65536];
#else
    Box nodes[8192];
#endif
    FaceBlock faces[];
} tree;
