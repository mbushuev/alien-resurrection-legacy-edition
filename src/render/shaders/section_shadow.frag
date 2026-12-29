#version 450
#extension GL_GOOGLE_include_directive : require
#define RAY_SET 2
#define RAY_BINDING 0
#define SECTION_SHADOW
#include "room_mesh.glsl"
layout(location=0) in vec2 uv;
layout(location=1) flat in int face;
void main() {
    // The 8x8 average of a thin grille can be solid at its centre
    // despite dozens of open slots. Match both ray backends here.
    ivec2 st=ivec2(clamp(uv*64.0,0.0,63.99));
    int bit=st.y*64+st.x;
    if ((DETAIL(face).cut[bit>>7][(bit>>5)&3]&(1u<<(bit&31)))==0u) discard;
}
