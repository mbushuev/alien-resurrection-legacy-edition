#version 450
// Operate in screen UV, before the HD overlay. No history or random taps.
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_col;
layout(set = 2, binding = 0) uniform sampler2D streaks;
layout(set = 2, binding = 1) uniform sampler2D near_light;
layout(set = 2, binding = 2) uniform sampler2D mid_light;
layout(set = 2, binding = 3) uniform sampler2D far_light;
layout(set = 2, binding = 4) uniform sampler2D surface;
layout(set = 3, binding = 0, std140) uniform Lens {
    vec4 rect;
    vec4 cam;
    vec4 enable; // inverse room fade distance (zero disables geometry), lens, specular, bounce
} u;

float edge(vec2 p) {
    vec2 d = min(p, 1.0 - p);
    return smoothstep(0.0, 0.045, min(d.x, d.y));
}

vec4 receiver(vec2 p) {
    return textureLod(surface, (u.rect.xy + u.rect.zw * p) / vec2(384.0, 240.0), 0.0);
}

// A rough lobe samples a cone instead of reproducing the source as a
// sharp mirror image. Use only visible scene radiance, never another
// page or light from the previous frame.
vec3 cone(vec2 p, float spread) {
    return mix(textureLod(near_light, p, 0.0).rgb,
               textureLod(far_light, p, 0.0).rgb, spread) * edge(p);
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
    return fill * (0.19 * u.enable.w) - vec3(min(0.16, obscured * 0.033));
}

vec3 reflection() {
    vec4 s = receiver(v_uv);
    float finish = length(s.xyz);
    if (s.w <= 0.0 || finish < 0.1) return vec3(0);
    vec3 n = s.xyz / finish;
    vec2 center = (u.cam.xy - u.rect.xy) / u.rect.zw;
    vec2 focal = u.cam.zw / u.rect.zw;
    vec3 eye = vec3((v_uv - center) / focal, 1.0);
    if (dot(n,eye) > 0.0) n = -n;
    // At grazing angles a pixel may span several floor panels. Fade
    // before contact taps and ray intersections become under-sampled.
    float range = s.w * length(eye) * u.enable.x;
    float nv = abs(dot(normalize(eye), n));
    float valid = (1.0 - smoothstep(0.60, 1.95, range)) * smoothstep(0.045, 0.19, nv);
    if (valid <= 0.0) return vec3(0);
    vec3 ambient = contact(eye,n,s.w,focal) * valid;
    if (u.enable.z < 0.5 || finish <= 0.255) return ambient;
    vec3 r = reflect(eye, n);
    // Project the ray in reciprocal depth. Linear screen steps correspond
    // to perspective-correct differences in 1/z, including tilted decks.
    vec2 delta = (r.xy - eye.xy * r.z) * focal;
    float speed = length(delta);
    if (speed < 0.025 || r.z < -0.5) return ambient;
    float weight = valid * smoothstep(0.25, 0.95, finish) * (1.0 - smoothstep(0.65, 0.98, nv));
    vec3 light = vec3(0);
    // A small diffuse lobe keeps nearby flame reflections on rough decks.
    // Normalize by the complete kernel, so a partially hidden footprint
    // fades away instead of amplifying the remaining taps.
    vec3 soft = vec3(0);
    for (int i = 1; i <= 5; ++i) {
        vec2 p = v_uv + (0.070 * float(i)) * delta/speed;
        float zratio = receiver(p).w / s.w;
        if (zratio < 0.55 || edge(p) <= 0.0) break;
        float w = (6.0 - float(i)) / 15.0;
        soft += textureLod(far_light, p, 0.0).rgb * (w * edge(p) * smoothstep(0.55,0.93,zratio));
    }
    float previous = 0.0;
    for (int i = 1; i <= 16; ++i) {
        float t = (0.008 + 0.008 * float(i) + 0.00155 * float(i*i)) / speed;
        vec2 uv = v_uv + t * delta;
        float inv = 1.0 - t * r.z;
        if (inv < 0.12 || edge(uv) <= 0.0) break;
        float z = receiver(uv).w;
        if (z > 0.0 && z * inv <= s.w) {
            // Refine the first intersection. Reject foreground silhouettes
            // and the back of a wall rather than stretching them across a floor.
            float a = previous, b = t;
            for (int j = 0; j < 3; j++) {
                float m = (a+b)*0.5;
                float depth = receiver(v_uv + m*delta).w;
                if (depth > 0.0 && depth * (1.0 - m*r.z) <= s.w) b = m;
                else a = m;
            }
            vec2 hit = v_uv + b*delta;
            float error = abs(receiver(hit).w * (1.0 - b*r.z) / s.w - 1.0);
            float confidence = (1.0 - smoothstep(0.035,0.22,error))
                             * smoothstep(0.015,0.08,b*speed);
            light = cone(hit, clamp(0.48 + b*speed,0.48,0.94)) * confidence;
            break;
        }
        previous = t;
    }
    float fresnel = 0.34 + 0.66 * (1.0 - nv) * (1.0 - nv);
    vec3 reflected = (0.56 * light + 0.28 * soft) * weight * fresnel;
    return ambient + reflected / (1.0 + 1.9 * reflected);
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
    o_col = vec4(vec3(64.0/255.0) + (u.enable.x > 0.0 ? reflection() : vec3(0)),
                 u.enable.y > 0.0 ? flare() : 0.0);
}
