#version 450
layout(location = 1) in vec2 v_uv;
layout(location = 2) flat in uvec4 v_info;
layout(set = 2, binding = 0) uniform sampler2D vram;
layout(set = 2, binding = 1) uniform sampler2D decoded;
layout(location = 0) out vec4 o_col;
void main() {
    uint flags = v_info.x >> 16;
    // prefill_draw excludes STP passes and uncached textures. Match the
    // VRAM mask and nearest alpha classification even for filtered colour.
    if ((flags & 16u) != 0u && texelFetch(vram, ivec2(gl_FragCoord.xy), 0).a > 0.5)
        discard;
    if ((v_info.x & 0x6000u) != 0u) {
        o_col = vec4(0);
        return;
    }
    vec4 bounds = vec4((v_info.wwww >> uvec4(0u, 8u, 16u, 24u)) & 255u);
    vec2 extent = bounds.zw - bounds.xy + 1.0;
    vec2 uv = (v_uv - bounds.xy) / extent;
    ivec2 size = textureSize(decoded, 0);
    ivec2 center = clamp(ivec2(floor(uv * vec2(size))), ivec2(0), size - 1);
    if (texelFetch(decoded, center, 0).a < 0.25) discard;
    o_col = vec4(0);
}
