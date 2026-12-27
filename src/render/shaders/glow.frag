#version 450
// First reduce the visible PSX display, then blur the energy in three octaves.
// Clamp every tap to this page. Adjacent VRAM includes the other framebuffer.
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_col;
layout(set = 2, binding = 0) uniform sampler2D src;
layout(set = 3, binding = 0, std140) uniform Params {
    vec4 rect;
} u;

void main() {
    vec2 size = vec2(textureSize(src, 0));
    vec3 sum = vec3(0);
    if (u.rect.z > 0.0) {
        vec2 center = u.rect.xy + v_uv * u.rect.zw;
        vec2 step_px = u.rect.zw / vec2(384.0, 216.0) / 3.0;
        for (int j = -1; j <= 1; ++j)
            for (int i = -1; i <= 1; ++i) {
                vec2 p = clamp(center + vec2(i,j) * step_px,
                               u.rect.xy + 0.5, u.rect.xy + u.rect.zw - 0.5);
                vec3 c = texture(src, p / size).rgb;
                float peak = max(c.r, max(c.g,c.b));
                sum += c * smoothstep(0.41, 0.89, peak);
            }
        sum /= 9.0;
    } else {
        for (int j = -1; j <= 1; ++j)
            for (int i = -1; i <= 1; ++i) {
                vec2 p = v_uv + vec2(i,j) * 1.65 / size;
                float w = (i == 0 ? 0.5 : 0.25) * (j == 0 ? 0.5 : 0.25);
                sum += texture(src, clamp(p, 0.5 / size, 1.0 - 0.5 / size)).rgb * w;
            }
    }
    o_col = vec4(sum, 1.0);
}
