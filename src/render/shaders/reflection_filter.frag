#version 450
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_col;
layout(set = 2, binding = 0) uniform sampler2D rays;

void main() {
    vec4 center = textureLod(rays, v_uv, 0.0);
    o_col = vec4(0);
    if (center.w <= 0.0) return;
    // A single binomial resolve. A valid ray miss is black, a different
    // depth or a masked marking contributes neither colour nor weight.
    vec2 px = 1.0 / vec2(textureSize(rays, 0));
    vec3 sum = center.rgb * 4.0;
    float total = 4.0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            if (x == 0 && y == 0) continue;
            vec4 r = textureLod(rays, v_uv + vec2(x,y)*px, 0.0);
            float w = (x*y == 0 ? 2.0 : 1.0) *
                      (1.0 - smoothstep(0.025,0.075,abs(r.w - center.w) / center.w));
            sum += w * r.rgb;
            total += w;
        }
    o_col = vec4(sum / total, 1.0);
}
