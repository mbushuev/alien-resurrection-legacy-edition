#version 450
#extension GL_GOOGLE_include_directive : require
#define VERTEX_PASS
#include "native_common.glsl"
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=2) in vec4 color;
layout(location=0) out vec3 pos;
layout(location=1) flat out vec3 norm;
layout(location=2) flat out vec4 surface;
void main(){
    pos=position; norm=normal; surface=color;
    gl_Position=project(u.camera,position);
}
