layout(location = 0) in vec2 v_uv;
layout(location = 1) flat in uvec4 v_info;
layout(std140, set = 3, binding = 0) uniform ShadowFragUni { float scale; } u;

#include "common.glsl"
#include "world_texel.glsl"

vec3 shadow_surface() {
    uint flags = v_info.x >> 16;
    if ((flags & 1u) == 0u) return vec3(0);
    bool semi = (flags & 4u) != 0u;
    if ((flags & 128u) != 0u) {
        vec4 bounds = vec4((v_info.wwww >> uvec4(0u, 8u, 16u, 24u)) & 255u);
        vec2 uv = (v_uv - bounds.xy) / (bounds.zw - bounds.xy + 1.0);
        ivec2 sz = textureSize(source_tex, 0);
        ivec2 texel = clamp(ivec2(floor(uv * vec2(sz))), ivec2(0), sz - 1);
        vec4 sample_color = texelFetch(source_tex, texel, 0);
        float code = sample_color.a;
        if (code < 0.25 || (semi && code > 0.75)) discard;
        return sample_color.rgb / max(code,0.001);
    } else {
        uint texel = world_texel(source_tex, v_uv, v_info, u.scale);
        if (texel == 0u || (semi && (texel & 0x8000u) != 0u)) discard;
        return vec3((uvec3(texel) >> uvec3(0,5,10)) & 31u) / 31.0;
    }
}
