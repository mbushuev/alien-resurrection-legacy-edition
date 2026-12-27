#version 450
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_col;
layout(set = 2, binding = 0) uniform sampler2D rays;

void main() {
    vec4 center = textureLod(rays, v_uv, 0.0);
    o_col = vec4(0);
    if (center.w <= 0.0) return;
    // Filter only the additional light. The original texture, material
    // detail, viewmodel and HUD remain full resolution. A depth edge or
    // masked marking contributes neither colour nor weight.
    vec2 px = 1.0 / vec2(textureSize(rays, 0));
    vec3 sum = center.rgb;
    float total = 1.0;
    for (int y = -2; y <= 2; ++y)
        for (int x = -2; x <= 2; ++x) {
            if (x == 0 && y == 0) continue;
            vec4 r = textureLod(rays, v_uv + vec2(x,y)*px, 0.0);
            float w = exp2(-0.49*float(x*x+y*y)) *
                      (1.0 - smoothstep(0.025,0.075,abs(r.w - center.w) / center.w));
            sum += w * r.rgb;
            total += w;
        }
    o_col = vec4(sum / total, 1.0);
}
