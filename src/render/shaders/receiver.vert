#version 450
layout(location = 0) in vec2 in_pos;
layout(location = 1) in vec4 in_col;
layout(location = 2) in vec2 in_uv;
layout(location = 3) in uvec4 in_info;
layout(location = 4) in float in_w;
layout(location = 5) in vec4 in_view_pos;
layout(location = 6) in vec3 in_normal;

layout(location = 0) out vec2 v_uv;
layout(location = 1) flat out uvec4 v_info;
layout(location = 2) flat out vec3 v_normal;
layout(location = 3) out float v_depth;
layout(location = 4) noperspective out vec3 v_color;
layout(set = 1, binding = 0) uniform Page { vec4 rect; } u;

void main() {
    vec2 ndc = (in_pos - u.rect.xy) / u.rect.zw * 2.0 - 1.0;
    bool weapon = (in_info.x & (4096u << 16)) != 0u;
    float w = weapon ? in_w : max(in_view_pos.z, 1.0);
    gl_Position = vec4(ndc.x * w, -ndc.y * w, weapon ? 0.0 : 0.5, w);
    if (!weapon && in_view_pos.w < 0.5) gl_Position = vec4(2.0,2.0,2.0,1.0);
    v_depth = w;
    v_normal = in_normal;
    v_color = in_col.rgb;
    v_uv = in_uv;
    v_info = in_info;
}
