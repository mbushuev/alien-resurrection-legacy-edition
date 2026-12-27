#version 450
#extension GL_GOOGLE_include_directive : require
layout(set = 2, binding = 0) uniform sampler2D source_tex;
layout(location = 2) flat in vec3 v_normal;
layout(location = 3) in float v_depth;
layout(location = 4) noperspective in vec3 v_color;
layout(location = 0) out vec4 o_col;
layout(location = 1) out vec4 o_scene;
#include "shadow_surface.glsl"

void main() {
    // Also retain the guest's vertex-lit surface behind the gun. This
    // avoids a second full multisample resolve of the entire VRAM atlas.
    vec3 base = shadow_surface();
    uint flags = v_info.x >> 16;
    vec3 shade = (flags & 2u) != 0u ? vec3(1.0) : v_color * (255.0 / 128.0);
    o_scene = vec4((flags & 1u) != 0u ? base * shade : v_color, 1.0);
    float high = max(base.r, max(base.g, base.b));
    float low = min(base.r, min(base.g, base.b));
    float metal = smoothstep(0.035, 0.42, low) * (1.0 - smoothstep(0.08, 0.32, high-low));
    if ((flags & (2u | 1024u | 2048u)) != 0u) metal = 0.0;
    // Thin overlapping painted strips cannot resolve a reliable
    // normal at this scale. Keep their depth for occlusion only.
    bool marking = (flags & (1024u | 2048u)) != 0u;
    o_col = vec4(marking ? vec3(0) : v_normal * (0.25 + 0.75 * metal), v_depth);
}
