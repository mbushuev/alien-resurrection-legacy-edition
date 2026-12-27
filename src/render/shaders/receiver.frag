#version 450
#extension GL_GOOGLE_include_directive : require
layout(set = 2, binding = 0) uniform sampler2D source_tex;
layout(location = 2) flat in vec3 v_normal;
layout(location = 3) in float v_depth;
layout(location = 0) out vec4 o_col;
#include "shadow_surface.glsl"

void main() {
    // Match PSX cutouts. A solid weapon masks the world. The length of
    // the normal carries the finish, preserving depth even on matte paint.
    vec3 base = shadow_surface();
    float high = max(base.r, max(base.g, base.b));
    float low = min(base.r, min(base.g, base.b));
    float metal = smoothstep(0.035, 0.42, low) * (1.0 - smoothstep(0.08, 0.32, high-low));
    if (((v_info.x >> 16) & (2u | 1024u | 2048u)) != 0u) metal = 0.0;
    // Thin overlapping painted strips cannot resolve a reliable
    // normal at this scale. Keep their depth for occlusion only.
    bool marking = ((v_info.x >> 16) & (1024u | 2048u)) != 0u;
    o_col = vec4(marking ? vec3(0) : v_normal * (0.25 + 0.75 * metal), v_depth);
}
