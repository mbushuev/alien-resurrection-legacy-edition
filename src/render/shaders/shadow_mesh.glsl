#define RAY_SET 0
#define RAY_BINDING 0
#include "room_mesh.glsl"
layout(set=1,binding=0,std140) uniform Projection { mat4 transform; } u;
layout(location=0) out vec2 uv;
#ifdef SECTION_SHADOW
layout(location=1) flat out int face;
#else
layout(location=1) flat out uvec2 coverage;
#endif
void main() {
    int k=gl_VertexIndex/3;
    int i=gl_VertexIndex%3;
    vec3 p=GEO(k).a.xyz;
    if (i==1) p+=GEO(k).ab.xyz;
    if (i==2) p+=GEO(k).ac.xyz;
    gl_Position=u.transform*vec4(p,1.0);
    uv=i==0 ? GEO(k).uv01.xy : i==1 ? GEO(k).uv01.zw : DETAIL(k).uv2;
#ifdef SECTION_SHADOW
    face=k;
#else
    coverage=DETAIL(k).mask;
#endif
}
