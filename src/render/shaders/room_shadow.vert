#version 450
#extension GL_GOOGLE_include_directive : require
#define RAY_SET 0
#define RAY_BINDING 0
#include "room_mesh.glsl"
layout(set=1,binding=0,std140) uniform Projection { mat4 transform; } u;
layout(location=0) out vec2 uv;
layout(location=1) flat out uvec2 coverage;
void main() {
    int k=gl_VertexIndex/3;
    int i=gl_VertexIndex%3;
    vec3 p=tree.faces[k].a.xyz;
    if (i==1) p+=tree.faces[k].ab.xyz;
    if (i==2) p+=tree.faces[k].ac.xyz;
    gl_Position=u.transform*vec4(p,1.0);
    uv=i==0 ? tree.faces[k].uv01.xy : i==1 ? tree.faces[k].uv01.zw : tree.faces[k].uv2;
    coverage=tree.faces[k].mask;
}
