#version 450
// GPU world batch. Page bits are attached to opaque caster triangles
// at upload. One VRAM sampler handles all PSX palettes and cutouts.
layout(location = 2) in vec2 in_uv;
layout(location = 3) in uvec4 in_info;
layout(location = 5) in vec4 in_view_pos;
layout(location = 0) out vec2 v_uv;
layout(location = 1) flat out uvec4 v_info;
layout(location = 2) flat out vec3 v_normal;
layout(set = 1, binding = 0, std140) uniform Projection {
    mat4 light_view_proj;
    uint page_mask;
} u;

void main() {
    bool caster = (in_info.x & u.page_mask) != 0u && in_view_pos.w > 0.5;
    gl_Position = caster ? u.light_view_proj * vec4(in_view_pos.xyz,1)
                         : vec4(2.0,2.0,2.0,1.0);
    v_uv = in_uv;
    v_info = in_info;
    v_info.x &= ~(128u << 16);
    v_normal = vec3(0);
}
