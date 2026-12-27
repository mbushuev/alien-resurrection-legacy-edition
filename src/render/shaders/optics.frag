#version 450
// Operate in screen UV, before the HD overlay. No history or random taps.
#extension GL_GOOGLE_include_directive : require
#include "oled.glsl"
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_col;
layout(set = 2, binding = 0) uniform sampler2D streaks;
layout(set = 2, binding = 1) uniform sampler2D mid_light;
layout(set = 2, binding = 2) uniform sampler2D surface;
layout(set = 3, binding = 0, std140) uniform Lens {
    vec4 rect;
    vec4 cam;
    vec4 enable; // inverse room fade distance (zero disables geometry), lens, reserved, bounce
} u;

float edge(vec2 p) {
    vec2 d = min(p, 1.0 - p);
    return smoothstep(0.0, 0.045, min(d.x, d.y));
}

vec4 receiver(vec2 p) {
    return textureLod(surface, (u.rect.xy + u.rect.zw * p) / vec2(384.0, 240.0), 0.0);
}

// Gather neighbours in view space, not raw screen depth. Facing nearby
// surfaces darken intersections. Bright facing surfaces also transfer
// a small amount of their colour through the same bounded footprint.
vec3 contact(vec3 eye, vec3 n, float z, vec2 focal) {
    vec2 dir = vec2(0.866,0.5);
    float obscured = 0.0;
    vec3 fill = vec3(0);
    for (int i=0; i<12; ++i) {
        float t = float(i) / 11.0;
        vec2 shift = dir * (0.008 + t*t*0.115);
        dir = mat2(-0.737,0.676,-0.676,-0.737)*dir;
        vec2 p = v_uv + shift*focal;
        vec4 sample_data = receiver(p);
        if (sample_data.w <= 0.0 || edge(p) <= 0.0) continue;
        vec3 delta = eye * (sample_data.w/z-1.0) + vec3(shift,0.0)*(sample_data.w/z);
        float dist = max(0.0001, length(delta));
        float incident = max(0.0, dot(n,delta)/dist - 0.055);
        float atten = incident * edge(p) * (1.0 - smoothstep(0.035,0.22,dist));
        obscured += atten;
        fill += textureLod(mid_light, p, 0.0).rgb * atten;
    }
    return fill * (0.19 * u.enable.w) - vec3(min(0.16, obscured * (0.060 * LAB_AO)));
}

vec3 indirect() {
    vec4 s = receiver(v_uv);
    float finish = length(s.xyz);
    if (s.w <= 0.0 || finish < 0.1) return vec3(0);
    vec3 n = s.xyz / finish;
    vec2 center = (u.cam.xy - u.rect.xy) / u.rect.zw;
    vec2 focal = u.cam.zw / u.rect.zw;
    vec3 eye = vec3((v_uv - center) / focal, 1.0);
    if (dot(n,eye) > 0.0) n = -n;
    // At grazing angles a pixel may span several floor panels. Fade
    // before contact taps become under-sampled.
    float range = s.w * length(eye) * u.enable.x;
    float nv = abs(dot(normalize(eye), n));
    float valid = (1.0 - smoothstep(0.60, 1.95, range)) * smoothstep(0.045, 0.19, nv);
    if (valid <= 0.0) return vec3(0);
    return contact(eye,n,s.w,focal) * valid;
}

// Compact cores drive a narrow horizontal diffraction streak. Remove
// broad areas such as the torch footprint or a uniformly white wall.
float flare() {
    // The horizontal prefilter is wider than the spacing between taps.
    // Avoid dotted trails on subpixel lamps, even when panning slowly.
    float energy = 0.0;
    for (int i = -8; i <= 8; ++i) {
        float t = float(i) / 8.0;
        vec2 p = v_uv + vec2(t*0.10,0.0);
        float envelope = (1.0-abs(t)) * (1.0-abs(t));
        vec2 source = textureLod(streaks, p, 0.0).rg;
        energy += (source.r * 0.18 + source.g * 0.08) * envelope * edge(p);
    }
    return energy / (1.0 + energy * 10.0);
}

void main() {
    o_col = vec4(vec3(64.0/255.0) + (u.enable.x > 0.0 ? indirect() : vec3(0)),
                 u.enable.y > 0.0 ? flare() : 0.0);
}
