#version 450
#extension GL_GOOGLE_include_directive : require
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_col;
layout(set = 2, binding = 0) uniform sampler2D vram;
layout(set = 2, binding = 1) uniform sampler2D glow_near;
layout(set = 2, binding = 2) uniform sampler2D glow_wide;
layout(set = 2, binding = 3) uniform sampler2D optics;
layout(set = 2, binding = 4) uniform sampler2D weapon_mask;
layout(set = 2, binding = 5) uniform sampler2D reflections;
layout(set = 3, binding = 0) uniform DUni {
    vec4 rect;
    float scale; uint rgb24; uint filter_id; uint downsample;
    vec2 output_size; float glow; uint fx; // glow, weapon coverage, reflections
} u;
#include "common.glsl"

// Decode packed RGB24 before filtering. Keep every tap inside the visible
// rectangle so neither a neighboring framebuffer nor padding can bleed in.
vec3 pixel(ivec2 p, ivec2 extent) {
    p = clamp(p, ivec2(0), extent - ivec2(1));
    if (u.rgb24 == 0u)
        return texelFetch(vram, ivec2(u.rect.xy * u.scale) + p, 0).rgb;
    uint bo = uint(u.rect.x)*2u + uint(p.x)*3u;
    uint y = (uint(u.rect.y)+uint(p.y)) & 511u;
    uint lo = vram16(vram, uvec2((bo/2u)&1023u, y), u.scale);
    uint hi = vram16(vram, uvec2((bo/2u+1u)&1023u, y), u.scale);
    uint v = (lo | (hi << 16)) >> ((bo & 1u)*8u);
    return vec3(uvec3(v, v >> 8, v >> 16) & 255u)/255.0;
}

float kernel(float x, uint mode) {
    x = abs(x);
    if (mode == 1u) return max(0.0, 1.0-x);
    if (mode == 2u) {
        if (x < 1.0) return 1.0 + x*x*(1.5*x-2.5);
        return x < 2.0 ? 2.0 + x*(-4.0+x*(2.5-0.5*x)) : 0.0;
    }
    if (x < 0.0001) return 1.0;
    if (x >= 2.0) return 0.0;
    float a = x*3.14159265;
    return sin(a)*sin(a*0.5)*2.0/(a*a);
}

void resolve_scene() {
    vec2 size = u.rect.zw*(u.rgb24 != 0u ? 1.0 : u.scale);
    ivec2 extent = ivec2(size);
    vec2 pos = v_uv*size;
    vec2 ratio = size / max(u.output_size, vec2(1));
    bool down = u.downsample != 0u && max(ratio.x, ratio.y) > 1.001;
    uint mode = down ? 3u : u.filter_id;
    if (mode == 0u) {
        o_col = vec4(pixel(ivec2(pos), extent), 1.0);
        return;
    }
    if (down && u.downsample == 1u) {
        ivec2 n = ivec2(clamp(ceil(ratio), vec2(1), vec2(8)));
        vec3 result = vec3(0);
        for (int j=0; j<n.y; j++)
            for (int i=0; i<n.x; i++) {
                vec2 d = ((vec2(i,j)+0.5)/vec2(n)-0.5)*ratio;
                result += pixel(ivec2(floor(pos+d)), extent);
            }
        o_col = vec4(result/float(n.x*n.y), 1.0);
        return;
    }
    // Factored 2D filter. Scale the support for high-resolution sources.
    vec2 width = down ? clamp(ratio, vec2(1), vec2(3)) : vec2(1);
    ivec2 radius = ivec2(ceil(width * (mode == 1u ? 1.0 : 2.0)));
    pos -= 0.5;
    ivec2 base = ivec2(floor(pos));
    vec2 f = fract(pos);
    float wx[12];
    for (int x=1-radius.x; x<=radius.x; x++)
        wx[x+5] = kernel((float(x)-f.x)/width.x, mode);
    vec3 sum = vec3(0);
    float total = 0.0;
    for (int y=1-radius.y; y<=radius.y; y++) {
        float wy = kernel((float(y)-f.y)/width.y, mode);
        for (int x=1-radius.x; x<=radius.x; x++) {
            float weight = wx[x+5]*wy;
            sum += pixel(base+ivec2(x,y), extent)*weight;
            total += weight;
        }
    }
    o_col = vec4(clamp(sum/max(total,0.00001),0.0,1.0),1.0);
}

void main() {
    resolve_scene();
    if ((u.fx & 1u) != 0u) {
        vec4 lens = texture(optics, v_uv);
        vec3 halo = 0.39 * texture(glow_near, v_uv).rgb + 0.81 * texture(glow_wide, v_uv).rgb;
        // Keep the original hue of high-chroma safety paint and beacons.
        vec3 c = o_col.rgb;
        float peak = max(c.r, max(c.g, c.b));
        float sat = peak - min(c.r, min(c.g, c.b));
        float mask = 1.0 - 0.97 * smoothstep(0.10, 0.40, sat);
        // Keep the receiver's high-frequency detail through the contact
        // lighting, including edges of deck gratings and recessed seams.
        float relief = mix(0.13, 1.0, smoothstep(0.015, 0.26, peak));
        vec3 indirect = lens.rgb - 64.0/255.0;
        vec3 light = halo * u.glow + indirect * relief;
        // The coverage belongs to the displayed PSX page, including any
        // active-area crop. Mask the composite after filtering.
        float visible = 1.0;
        if ((u.fx & 2u) != 0u) {
            vec2 page = vec2(mod(u.rect.x, 384.0), u.rect.y) + v_uv * u.rect.zw;
            visible = 1.0 - texture(weapon_mask, page / vec2(384.0, 240.0)).r;
        }
        vec3 streak = vec3(0.38, 0.63, 0.86) * lens.a;
        // Reflected radiance already includes the material response.
        // Leave headroom without tinting it with the receiver's pigment.
        vec3 reflection = (u.fx & 4u) != 0u ? texture(reflections, v_uv).rgb : vec3(0);
        o_col.rgb += visible * ((1.0 - peak) * light + (1.0 - c) * streak) * mask;
        // A soft shoulder preserves the spacing between bright and dark
        // slats. Multiplying by (1 - peak) directly inverted their pattern
        // in the reflection, which looked like a second set of bands.
        float room = max(0.0, 1.0 - max(o_col.r, max(o_col.g, o_col.b)));
        float energy = max(reflection.r, max(reflection.g, reflection.b));
        o_col.rgb += visible * reflection * (0.90 * room / (room + max(0.35,energy)));
    }
}
