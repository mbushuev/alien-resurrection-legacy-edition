#version 450
#extension GL_GOOGLE_include_directive : require
#include "skin.glsl"
// Stage 6 — Modern Per-Pixel Lighting, Reverse-Z Flashlight Shadows & OpenXR Stereo Vertex Shader
layout(location = 0) in vec2 in_pos;
layout(location = 1) in vec4 in_col;
layout(location = 2) in vec2 in_uv;
layout(location = 3) in uvec4 in_info;
layout(location = 4) in float in_w;
layout(location = 5) in vec4 in_view_pos;
layout(location = 6) in vec3 in_normal;

layout(location = 0) noperspective out vec4 v_col;
layout(location = 1) out vec2 v_uv;
layout(location = 2) flat out uvec4 v_info;
layout(location = 3) out vec4 v_view_pos;
layout(location = 4) out vec3 v_normal;
layout(location = 5) out vec4 v_shadow_coord;
layout(location = 6) out vec3 v_world_pos;
layout(location = 7) flat out vec4 v_lamp_eye;

layout(set = 1, binding = 0) uniform Stage6VertUni {
    mat4 view_proj;
    mat4 light_view_proj;
    vec2 vram_size;
    uint use_view_proj;
    float pad;
    vec4 view_to_world[3];
} u;

void main() {
    if (u.use_view_proj != 0u && in_view_pos.w > 0.5) {
        gl_Position = u.view_proj * vec4(in_view_pos.xyz, 1.0);
    } else {
        vec2 n = in_pos / u.vram_size * 2.0 - 1.0;
        gl_Position = vec4(n.x * in_w, -n.y * in_w, min(in_w, 1.0 / 64.0 + 0.001), in_w);
    }
    v_col = in_col;
    v_uv = in_uv;
    v_info = in_info;
    v_view_pos = in_view_pos;
    v_normal = coating_normal(in_info,in_normal);
    // Probe just inside the visible side of boundary walls. The offset
    // only affects leaf selection, never rasterized position or depth.
    vec3 pos = in_view_pos.xyz;
    vec4 probe = vec4(pos - pos * (min(4.0 / max(length(pos), 1e-4), 0.025)), 1.0);
    v_world_pos = vec3(dot(u.view_to_world[0], probe),
                       dot(u.view_to_world[1], probe),
                       dot(u.view_to_world[2], probe));

    if ((in_info.x & 1024u)!=0u) {
        vec4 point=vec4(pos,1);
        v_world_pos=vec3(dot(u.view_to_world[0],point),dot(u.view_to_world[1],point),dot(u.view_to_world[2],point));
    }
    // First-person lighting probes the player's BSP leaf, freeing
    // this varying for edge distance. Every draw is a triangle list.
    if ((in_info.x&0x10000000u)!=0u && (in_info.x&TISSUE_MASK)==0u) {
        // FXC cannot dynamically address a stage output as an l-value.
        uint corner=uint(gl_VertexIndex)%3u;
        float edge=max(0.,in_view_pos.w-1.);
        v_world_pos=vec3(corner==0u ? edge : 0., corner==1u ? edge : 0.,
                         corner==2u ? edge : 0.);
    }
    v_lamp_eye = u.light_view_proj[3];
    v_shadow_coord = u.light_view_proj * vec4(pos, 1.0);
}
