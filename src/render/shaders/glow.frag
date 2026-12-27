#version 450
// First reduce the visible PSX display, then blur the energy in three octaves.
// Clamp every tap to this page. Adjacent VRAM includes the other framebuffer.
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_col;
layout(set = 2, binding = 0) uniform sampler2D src;
layout(set = 2, binding = 1) uniform sampler2D surface;
layout(set = 3, binding = 0, std140) uniform Params {
    vec4 rect;
    vec4 page;
} u;

void main() {
    vec2 size = vec2(textureSize(src, 0));
    vec4 sum = vec4(0);
    if (u.rect.z < 0.0) {
        // Decouple the width of the horizontal kernel from the height
        // of a highlight. Suppress large uniform pools of reflected light.
        float broad = texture(surface, v_uv).a;
        vec2 seed = vec2(0);
        for (int i = -6; i <= 6; ++i) {
            vec2 p = v_uv + vec2(float(i)*1.5, 0.0)/size;
            float weight = 7.0 - abs(float(i));
            float hot = texture(src,p).a;
            seed.x += hot * weight;
            seed.y += (texture(src,p+vec2(0,1.3)/size).a +
                       texture(src,p-vec2(0,1.3)/size).a) * (0.5*weight);
        }
        sum.rg = max(vec2(0),seed/49.0 - 0.97 * broad);
    } else if (u.rect.z > 0.0) {
        vec2 center = u.rect.xy + v_uv * u.rect.zw;
        vec2 step_px = u.rect.zw / vec2(384.0, 216.0) / 3.0;
        for (int j = -1; j <= 1; ++j)
            for (int i = -1; i <= 1; ++i) {
                vec2 p = clamp(center + vec2(i,j) * step_px,
                               u.rect.xy + 0.5, u.rect.xy + u.rect.zw - 0.5);
                vec3 c = texture(src, p / size).rgb;
                float peak = max(c.r, max(c.g,c.b));
                // The blue coating catches hot luminous cores, not all
                // saturated paint. Preserve this signal through the pyramid.
                float energy = dot(c, vec3(0.32, 0.56, 0.12));
                float core = smoothstep(0.42, 0.74, energy) * smoothstep(0.53, 0.83, peak);
                sum += vec4(c * smoothstep(0.20, 0.77, peak), core);
            }
        sum /= 9.0;
        if (u.page.z > 0.0) {
            vec2 q = (u.page.xy + v_uv * u.page.zw) / vec2(384.0,240.0);
            if (textureLod(surface, q, 0.0).w < 0.0) sum = vec4(0);
        }
    } else {
        for (int j = -1; j <= 1; ++j)
            for (int i = -1; i <= 1; ++i) {
                vec2 p = v_uv + vec2(i,j) * 1.65 / size;
                float w = (i == 0 ? 0.5 : 0.25) * (j == 0 ? 0.5 : 0.25);
                sum += texture(src, clamp(p, 0.5 / size, 1.0 - 0.5 / size)) * w;
            }
    }
    o_col = sum;
}
