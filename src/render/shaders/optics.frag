#version 450
// Operate in screen UV, before the HD overlay. No history or random taps.
#extension GL_GOOGLE_include_directive : require
#include "oled.glsl"
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_col;
layout(set = 2, binding = 0) uniform sampler2D streaks;
layout(set = 2, binding = 1) uniform sampler2D mid_light;
layout(set = 2, binding = 2) uniform sampler2D surface;
layout(set = 2, binding = 3) uniform sampler2D world_color;
layout(set = 3, binding = 0, std140) uniform Lens {
    vec4 rect;
    vec4 cam;
    vec4 enable; // inverse room fade distance (zero disables geometry), lens, pixel aspect correction, bounce
} u;

float edge(vec2 p) {
    vec2 d = min(p, 1.0 - p);
    return smoothstep(0.0, 0.045, min(d.x, d.y));
}

#include "receiver_tap.glsl"

vec4 receiver(vec2 p) {
    vec2 page = u.rect.xy + u.rect.zw * p;
    vec2 d;
    vec4 r=receiver_tap(page,u.cam.zw,d);
    // The nearest depth belongs to the centre of its own texel. Evaluate
    // that plane at this tap, or grazing coplanar samples cast horizontal
    // bands of contact shadow as the projected grid passes a row.
    float plane = dot(r.xyz,vec3((page-u.cam.xy)/u.cam.zw,1));
    if (abs(plane)>0.001) r.w *= 1.0+clamp(dot(r.xy,d)/plane,-0.05,0.05);
    return r;
}

// Integrate a bounded near field in eight directions. Only the rise
// above the previous horizon occludes the receiver. A bright neighbour
// has to face the receiver to send any diffuse energy back to it.
vec3 contact(vec3 eye, vec3 n, float z, vec2 focal) {
    vec3 units = vec3(1.0, max(0.5,u.enable.z),1.0);
    vec3 normal = normalize(n/units);
    vec3 here = eye * (z*u.enable.x) * units;
    float blocked = 0.0;
    vec3 transfer = vec3(0);
    vec2 dir = vec2(0.980785,0.195090);
    // One world unit here is the 480-unit fog start. Keep at least a
    // texel between samples and cap the radius in close-up views.
    float radius = clamp(0.355/(z*u.enable.x),0.035,0.25);
    for (int i=0; i<8; ++i) {
        float horizon = 0.0;
        for (int j=0; j<3; ++j) {
            float step_len = (j==0 ? 0.13 : (j==1 ? 0.43 : 0.95))*radius;
            vec2 shift = dir*step_len/units.xy;
            vec2 p = v_uv + shift*focal;
            float valid = edge(p);
            if (valid <= 0.0) continue;
            vec4 r = receiver(p);
            if (r.w <= 0.0 || dot(r.xyz,r.xyz) < 0.001) continue;
            vec3 other = (eye+vec3(shift,0.0)) * (r.w*u.enable.x) * units;
            vec3 delta = other-here;
            float distance2 = max(1e-8,dot(delta,delta));
            vec3 toward = delta*inversesqrt(distance2);
            float cosine = clamp(dot(normal,toward)-0.055,0.0,1.0);
            float angle = max(0.0,cosine-horizon);
            float range_weight = (1.0-smoothstep(0.004,0.158,distance2))*valid;
            blocked += angle*range_weight*(1.0-smoothstep(0.003,0.055,distance2));
            horizon = max(horizon,cosine*range_weight);
            if (angle > 0.0 && range_weight > 0.0 && u.enable.w > 0.0) {
                vec3 back = normalize(r.xyz/units);
                if (dot(back,other)>0) back = -back;
                float exchange = max(0.0,-dot(back,toward))*angle*range_weight;
                vec3 diffuse = textureLod(world_color,(u.rect.xy+u.rect.zw*p)/vec2(384,240),0).rgb;
                vec3 radiance = textureLod(mid_light,p,0.0).rgb;
                transfer += exchange*(diffuse*diffuse*0.95 + radiance*0.65);
            }
        }
        dir = mat2(0.707107,0.707107,-0.707107,0.707107)*dir;
    }
    vec4 scene = textureLod(world_color,(u.rect.xy+u.rect.zw*v_uv)/vec2(384,240),0);
    float pigment = max(0.0,2.0*scene.a-1.0);
    vec3 ambient = scene.rgb;
    // Do not crush black trim. Occlusion removes a share of the
    // underlying illumination and can never subtract a constant grey.
    vec3 occlusion = min(ambient*0.60,vec3(0.22)) * min(1.0,blocked*0.56*LAB_AO);
    vec3 pedestal = ambient + 0.04;
    vec3 bounced = (0.30*pigment) * transfer / (1.0+transfer);
    return sqrt(pedestal*pedestal+bounced) - pedestal - occlusion;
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
    float valid = (1.0 - smoothstep(1.15, 2.75, range)) * smoothstep(0.045, 0.19, nv);
    if (valid <= 0.0) return vec3(0);
    return contact(eye,n,s.w,focal) * valid;
}

// Compact cores drive a narrow horizontal diffraction streak. Remove
// broad areas such as the torch footprint or a uniformly white wall.
vec3 flare() {
    // The horizontal prefilter is wider than the spacing between taps.
    // Avoid dotted trails on subpixel lamps, even when panning slowly.
    vec4 energy = vec4(0.0);
    for (int i = -8; i <= 8; ++i) {
        float t = float(i) / 8.0;
        vec2 p = v_uv + vec2(t*0.089,0.0);
        float envelope = exp2(-6.0*t*t) * (1.0-smoothstep(.7,1.0,abs(t)));
        vec4 source = textureLod(streaks, p, 0.0);
        energy += source * (0.19 * envelope * edge(p));
    }
    // Lift small bright sources above the display quantisation floor
    // without letting a large bank of lights wash out the whole row.
    // A continuous knee lets subpixel lights enter and leave the
    // streak without switching an entire horizontal line on at once.
    float focus = energy.a / (energy.a + 0.012);
    // A coating changes the transmission of each channel. A lamp retains
    // its own colour, and black input never creates coloured light.
    return energy.rgb * vec3(.60,.79,1.) * (2.95 * focus / (1.0 + energy.a * 16.0));
}

void main() {
    vec3 bounce = u.enable.x > 0.0 ? indirect() : vec3(0);
    vec3 streak = u.enable.y > 0.0 ? flare() : vec3(0);
    o_col = vec4(bounce + streak, 1.0);
}
