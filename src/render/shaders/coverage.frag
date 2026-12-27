#version 450
#extension GL_GOOGLE_include_directive : require
layout(set = 2, binding = 0) uniform sampler2D source_tex;
layout(location = 0) out vec4 o_col;
#include "shadow_surface.glsl"

void main() {
    // Match PSX cutouts without writing to either world attachment.
    shadow_surface();
    o_col = vec4(1.0);
}
