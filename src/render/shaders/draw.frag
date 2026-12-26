#version 450
#extension GL_GOOGLE_include_directive : require
// PS1 polygon shading: 4/8/15-bit textures with CLUTs decoded from raw VRAM
// words, texture windows, modulation, semi-transparency passes, mask bit.
layout(location = 0) noperspective in vec4 v_col;
layout(location = 1) in vec2 v_uv;
layout(location = 2) flat in uvec4 v_info;
layout(location = 0) out vec4 o_col;
layout(set = 2, binding = 0) uniform sampler2D vram;
layout(set = 2, binding = 1) uniform sampler2D decoded;
layout(set = 3, binding = 0) uniform FUni { float scale; uint pass; uint pad0; uint pad1; } u;
#include "common.glsl"

// Windowed jinc, radius two. Evaluate 2*J1(x)/x as a polynomial in x*x.
float jinc(float radius2) {
    float z = -2.4674011 * radius2;
    float sum = 1.0;
    for (int k = 10; k > 0; --k)
        sum = 1.0 + sum*z/float(k*(k+1));
    return sum;
}

vec4 jinc2(vec2 pos, ivec2 size) {
    vec4 sum = vec4(0);
    float weights = 0.0;
    ivec2 start = ivec2(floor(pos-0.5)) - 1;
    for (int j = 0; j < 4; ++j) for (int i = 0; i < 4; ++i) {
        ivec2 p = start + ivec2(i,j);
        vec2 d = vec2(p) + 0.5 - pos;
        float r2 = min(dot(d,d), 4.0);
        float weight = jinc(r2) * (1.0 - 0.25*r2);
        sum += texelFetch(decoded, clamp(p, ivec2(0), size-1), 0) * weight;
        weights += weight;
    }
    return clamp(sum / max(0.001, weights), 0.0, 1.0);
}

void main() {
    uint flags = v_info.x >> 16;
    bool textured = (flags & 1u) != 0u, raw = (flags & 2u) != 0u,
         semi = (flags & 4u) != 0u, setmask = (flags & 8u) != 0u;
    if ((flags & 16u) != 0u && texelFetch(vram, ivec2(gl_FragCoord.xy), 0).a > 0.5)
        discard;
    vec3 rgb = v_col.rgb;
    float mask = setmask ? 1.0 : 0.0;
    if (textured) {
        vec3 t;
        bool stp;
        if ((flags & 128u) != 0u) {
            vec4 bounds = vec4((v_info.wwww >> uvec4(0,8,16,24)) & 255u);
            vec2 extent = bounds.zw - bounds.xy + 1.0;
            vec2 uv = (v_uv - bounds.xy) / extent;
            ivec2 size = textureSize(decoded, 0);
            ivec2 center = clamp(ivec2(floor(uv*vec2(size))), ivec2(0), size-1);
            // Clamp-to-edge sampler and private mip chain prevent atlas bleed.
            float code = texelFetch(decoded, center, 0).a;
            vec4 colour = texture(decoded, uv);
            if ((flags & 256u) != 0u && max(length(dFdx(v_uv)), length(dFdy(v_uv))) <= 1.0)
                colour = jinc2(uv * vec2(size), size);
            if (code < 0.25) discard;
            stp = code > 0.75;
            t = clamp(colour.rgb / max(colour.a, 0.001), 0.0, 1.0);
        } else {
            uint tpage = v_info.x & 0x1FFu;
            uvec2 uv = uvec2(ivec2(floor(v_uv))) & 0xFFu;
            uint tw = v_info.z;
            uint mx = tw & 31u, my = (tw >> 5) & 31u, ox = (tw >> 10) & 31u, oy = (tw >> 15) & 31u;
            uv.x = (uv.x & ~(mx * 8u)) | ((ox & mx) * 8u);
            uv.y = (uv.y & ~(my * 8u)) | ((oy & my) * 8u);
            uint tx = (tpage & 15u) * 64u, ty = ((tpage >> 4) & 1u) * 256u;
            uint depth = (tpage >> 7) & 3u;
            uint clut = v_info.y;
            uint cx = (clut & 63u) * 16u, cy = (clut >> 6) & 511u;
            uint texel;
            if (depth == 0u) {
                uint w = vram16(vram, uvec2(tx + uv.x / 4u, ty + uv.y), u.scale);
                texel = vram16(vram, uvec2(cx + ((w >> ((uv.x & 3u) * 4u)) & 15u), cy), u.scale);
            } else if (depth == 1u) {
                uint w = vram16(vram, uvec2(tx + uv.x / 2u, ty + uv.y), u.scale);
                texel = vram16(vram, uvec2(cx + ((w >> ((uv.x & 1u) * 8u)) & 255u), cy), u.scale);
            } else {
                texel = vram16(vram, uvec2(tx + uv.x, ty + uv.y), u.scale);
            }
            if (texel == 0u)
                discard;
            stp = (texel & 0x8000u) != 0u;
            t = vec3(float(texel & 31u), float((texel >> 5) & 31u), float((texel >> 10) & 31u)) / 31.0;
        }
        if (semi && u.pass == 1u && stp)
            discard;
        if (semi && u.pass == 2u && !stp)
            discard;
        // The modulation input is the 5-bit channel shifted left by 3.
        // Expanding white to 255 first over-lights modulated textures.
        if (raw)
            rgb = t;
        else if ((flags & 64u) != 0u)
            rgb = min(floor(t * 31.0 * floor(v_col.rgb * 255.0 + 0.0001) / 16.0) / 255.0, vec3(1.0));
        else
            rgb = min(t * v_col.rgb * (255.0 / 128.0), vec3(1.0));
        mask = (stp || setmask) ? 1.0 : 0.0;
    }
    if ((flags & 64u) == 0u) {
        const int psx[16] = int[16](-4,0,-3,1, 2,-2,3,-1, -3,1,-4,0, 3,-1,2,-2);
        ivec2 p = ivec2(gl_FragCoord.xy / u.scale) & 3;
        float d = (flags & 32u) != 0u ? float(psx[p.x + p.y*4]) : 0.0;
        rgb = floor(clamp(rgb*255.0 + d, 0.0, 255.0)/8.0)/31.0;
    }
    o_col = vec4(rgb, mask);
}
