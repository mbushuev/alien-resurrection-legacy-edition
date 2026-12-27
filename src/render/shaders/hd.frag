#version 450
// A high resolution image in place of game textures: premultiplied alpha, tinted
// by the vertex colour. Alpha is the image's coverage; the VRAM target keeps its
// own alpha, which holds the PS1 mask bit.
layout(location = 0) in vec4 v_col;
layout(location = 1) in vec2 v_uv;
layout(location = 2) flat in uvec4 v_info;
layout(location = 0) out vec4 o_col;
layout(set = 2, binding = 0) uniform sampler2D image;

// Signed distances in 720-line HUD units. The dark keyline keeps a
// precise white centre legible over lamps as well as dark corridors.
float capsule(vec2 p, vec2 a, vec2 b) {
    vec2 d = b-a;
    return length(p-a-d*clamp(dot(p-a,d)/dot(d,d), 0.0, 1.0));
}

void main() {
    if (v_info.x >= 1u && v_info.x <= 4u) {
        vec2 p = abs(v_uv);
        float radius = length(p);
        float dot_d = radius - (v_info.x == 2u ? 1.85 : 1.08);
        float arms = 32.0;
        if (v_info.x == 1u) {
            // A small sight aperture. Subdue the phosphor rim so that
            // the white bead remains the only bright aiming reference.
            float aa = max(fwidth(v_uv.x), 0.25);
            float rim = abs(radius - 4.1);
            float ring = 1.0 - smoothstep(0.42-aa*0.52, 0.42+aa*0.52, rim);
            float key = 1.0 - smoothstep(1.0-aa*0.56, 1.0+aa*0.56, rim);
            float bead = 1.0 - smoothstep(1.12-aa*0.55, 1.12+aa*0.55, radius);
            float core = 1.0 - smoothstep(1.95-aa*0.59, 1.95+aa*0.59, radius);
            vec3 ink = mix(vec3(0.02), mix(v_col.rgb,vec3(1),0.38), ring);
            o_col = vec4(ink,1.0) * (0.66*key*(1.0-core));
            o_col += vec4(mix(vec3(0.015), vec3(1), bead),1.0) * core;
            o_col *= v_col.a;
            return;
        } else if (v_info.x == 3u) {
            arms = max(abs(radius-7.8)-0.69, 1.9-min(p.x,p.y));
            arms = min(arms, capsule(vec2(max(p.x,p.y),min(p.x,p.y)),
                                    vec2(6.6,0), vec2(10,0)) - 0.57);
        } else if (v_info.x == 4u) {
            arms = capsule(vec2(max(p.x,p.y),min(p.x,p.y)), vec2(4,0), vec2(10,0))-0.54;
        }
        float aa = max(fwidth(v_uv.x), 0.25);
        float d = min(arms, dot_d);
        float stroke = 1.0 - smoothstep(-0.56*aa, 0.56*aa, d);
        float coverage = 1.0 - smoothstep(-0.64*aa, 0.64*aa, d - 1.0);
        vec3 pigment = dot_d < arms ? vec3(1.0) : v_col.rgb;
        o_col = vec4(mix(vec3(0.01),pigment,stroke)*coverage, coverage) * v_col.a;
        return;
    }
    vec4 t = texture(image, v_uv);
    o_col = vec4(t.rgb * v_col.rgb, t.a) * v_col.a;
}
