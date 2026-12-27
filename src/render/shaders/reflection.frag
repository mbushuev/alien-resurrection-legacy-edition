#version 450
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_col;
layout(set = 2, binding = 0) uniform sampler2D surface;
layout(set = 2, binding = 1) uniform sampler2D sharp_light;
layout(set = 2, binding = 2) uniform sampler2D soft_light;
layout(set = 3, binding = 0, std140) uniform Lens {
    vec4 rect;
    vec4 cam;
    vec4 enable;
} u;

vec4 receiver(vec2 p) {
    return textureLod(surface, (u.rect.xy + u.rect.zw * p) / vec2(384.0,240.0), 0.0);
}

// Interleaved gradient noise is anchored to the sample grid. A still
// camera reproduces the same ray every frame, with no history buffer.
float jitter() {
    return fract(52.982 * fract(dot(floor(gl_FragCoord.xy), vec2(0.06711056, 0.00583715)))) - 0.5;
}

// Sample a single rough footprint around the intersection. Marching
// a second chain of glow samples would repeat the lamp along the deck.
vec3 radiance(vec2 hit, vec2 dir, float roughness, float noise) {
    vec2 d = dir * (0.004 + roughness * 0.011) * (1.0 + 0.32 * noise);
    vec3 core = textureLod(sharp_light, hit, 0.0).rgb;
    vec3 soft = 0.5 * textureLod(soft_light, hit, 0.0).rgb
              + 0.25 * (textureLod(soft_light, hit+d, 0.0).rgb + textureLod(soft_light, hit-d, 0.0).rgb);
    vec2 border = min(hit, 1.0 - hit);
    return mix(core, soft, 0.25 + 0.60 * roughness) * smoothstep(0.0, 0.045, min(border.x, border.y));
}

void main() {
    o_col = vec4(0);
    vec4 s = receiver(v_uv);
    float finish = length(s.xyz);
    if (s.w <= 0.0 || finish <= 0.255) return;
    vec3 n = s.xyz / finish;
    vec2 focal = u.cam.zw / u.rect.zw;
    vec3 eye = vec3((u.rect.xy + v_uv * u.rect.zw - u.cam.xy) / u.cam.zw, 1.0);
    float nv = abs(dot(eye, n)) / length(eye);
    float range = s.w * length(eye) * u.enable.x;
    float valid = (1.0 - smoothstep(1.6, 4.0, range)) * smoothstep(0.015, 0.06, nv);
    vec3 r = reflect(eye, n);
    vec2 delta = (r.xy - eye.xy * r.z) * focal;
    float speed = length(delta);
    if (valid <= 0.0 || speed < 0.025 || r.z < -0.5 || nv >= 0.95) return;

    // Nearest sampling protects geometry boundaries. Move the sampled
    // depth from the texel centre onto the ray origin on the same plane.
    vec2 page = u.rect.xy + v_uv * u.rect.zw;
    vec2 samples = vec2(textureSize(surface,0)) / vec2(384.0,240.0);
    vec2 offset = (0.5 - fract(page * samples)) / (samples * u.cam.zw);
    float z = s.w * (1.0 + clamp(dot(n.xy,offset) / dot(n,eye), -0.05, 0.05));
    o_col.a = z;
    float noise = jitter();
    float limit = min(0.56 / speed, 0.97 / max(r.z, 0.001));
    float a = 0.0;
    for (int i = 1; i <= 16; ++i) {
        float stepUV = (float(i) + (i == 16 ? 0.0 : noise * 0.70)) / 16.0;
        float b = limit * stepUV * (0.50 + 0.50 * stepUV);
        vec2 p = v_uv + b * delta;
        if (any(lessThan(p, vec2(0))) || any(greaterThan(p, vec2(1)))) break;
        float depth = receiver(p).w;
        // Interpolate 1/z in projected coordinates. Bracket the first
        // crossing, then solve for the actual hit inside the last step.
        if (depth > 0.0 && depth * (1.0 - b*r.z) <= z) {
            for (int j = 0; j < 3; ++j) {
                float m = (a+b)*0.5;
                float d = receiver(v_uv + m*delta).w;
                if (d > 0.0 && d * (1.0 - m*r.z) <= z) b = m;
                else a = m;
            }
            float za = receiver(v_uv + a*delta).w;
            float zb = receiver(v_uv + b*delta).w;
            float above = max(0.0, 1.0 - a*r.z - z / max(za, 0.001));
            float below = max(0.0, z / zb - (1.0 - b*r.z));
            float t = mix(a,b,above / max(above + below, 0.000001));
            float confidence = (1.0 - smoothstep(0.035,0.20,below*zb/z))
                             * smoothstep(0.006,0.04,t*speed);
            float polish = smoothstep(0.25, 0.90, finish);
            float fresnel = 0.14 + 0.86 * (1.0 - nv) * (1.0 - nv);
            float material = smoothstep(0.255, 0.36, finish) * mix(0.26, 0.94, polish);
            float weight = valid * confidence * material
                         * (1.0 - smoothstep(0.55,0.95,nv)) * fresnel;
            vec3 light = radiance(v_uv + t*delta, delta/speed, 1.0-polish, noise);
            // The input is already tone-mapped. Restore some energy to
            // saturated emitters without pushing white cores further.
            float chroma = max(light.r,max(light.g,light.b)) - min(light.r,min(light.g,light.b));
            light *= weight * (1.0 + 0.48 * smoothstep(0.06,0.44,chroma));
            // One shoulder for all three channels keeps hot amber and red hues.
            o_col.rgb = light / (1.0 + 1.15 * max(light.r, max(light.g,light.b)));
            break;
        }
        a = b;
    }
}
