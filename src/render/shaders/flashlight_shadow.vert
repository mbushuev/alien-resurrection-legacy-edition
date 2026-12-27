#version 450
// Stage 6 — Flashlight Shadow Map Pass (Vertex)
// Projects LAYER_WORLD_3D camera-space vertices into the flashlight light frustum.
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
layout(set = 1, binding = 0) uniform ShadowVertUni {
    mat4 light_view_proj;
} u;

void main() {
    if (in_view_pos.w < 0.5) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
    } else {
        gl_Position = u.light_view_proj * vec4(in_view_pos.xyz, 1.0);
    }
    v_normal = in_normal;
    v_uv = in_uv;
    v_info = in_info;
}
