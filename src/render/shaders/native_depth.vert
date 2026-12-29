#version 450
#extension GL_GOOGLE_include_directive : require
#define VERTEX_PASS
#include "native_common.glsl"
layout(location=0) in vec3 position;
void main(){gl_Position=project(u.camera,position);}
