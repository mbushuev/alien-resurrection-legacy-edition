#version 450
#extension GL_GOOGLE_include_directive : require
layout(set = 2, binding = 0) uniform sampler2D source_tex;
#include "shadow_surface.glsl"

layout(location = 2) flat in vec3 v_normal;
layout(location = 0) out vec4 surface;

void main() {
    vec3 rgb = shadow_surface();
    uvec3 c = uvec3(round(clamp(rgb,0.0,1.0) * vec3(31,63,31)));
    uint packed_rgb = (c.x << 11) + (c.y << 5) + c.z;
    vec2 n = v_normal.xy / max(dot(abs(v_normal), vec3(1)), 1e-6);
    if (v_normal.z < 0.0)
        n = (1.0 - abs(n.yx)) * mix(vec2(-1),vec2(1),greaterThanEqual(n,vec2(0)));
    surface = vec4(vec2(packed_rgb & 255u, packed_rgb >> 8) / 255.0, 0.5 + 0.5 * n);
}
