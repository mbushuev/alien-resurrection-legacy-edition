#version 450
#extension GL_GOOGLE_include_directive : require
layout(set = 2, binding = 0) uniform sampler2D source_tex;
#include "shadow_surface.glsl"

void main() {
    shadow_surface();
}
