struct Box { vec4 lo; vec4 hi; };
struct Face { vec4 a; vec4 ab; vec4 ac; vec4 uv01; vec2 uv2; uvec2 mask; uvec4 cut[2]; uvec4 tile[16]; };
layout(set=RAY_SET,binding=RAY_BINDING,std430) readonly buffer Scene {
#ifdef SECTION_SHADOW
    Box nodes[65536];
#else
    Box nodes[8192];
#endif
    Face faces[];
} tree;
