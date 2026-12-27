#version 450
#extension GL_GOOGLE_include_directive : require
layout(set=2,binding=0) uniform sampler2D previous_grid;
#define RAY_BINDING 1
#include "room_ray.glsl"
layout(location=0) in vec2 v_uv;
layout(location=0) out vec4 o_col;

// Six cosine-weighted irradiance lobes per probe. Fixed directions,
// independent of frame and camera. Each texel also records a conservative
// distance to the adjacent wall for the interpolation visibility test.
void main() {
    uvec2 p=uvec2(gl_FragCoord.xy);
    uint side=p.x%6u, axis=side/2u;
    ivec3 cell=ivec3(p.x/6u,p.y%9u,p.y/9u);
    ivec3 old=cell+ivec3(u.reuse.xyz);
    if (u.reuse.w>=0.0 && int(p.y&3u)!=int(u.reuse.w) &&
        all(greaterThanEqual(old,ivec3(0))) && all(lessThan(old,ivec3(15,9,15)))) {
        o_col=texelFetch(previous_grid,ivec2(old.x*6+int(side),old.y+old.z*9),0);
        return;
    }
    vec3 org=u.grid.xyz+vec3(cell)*u.grid.w;
    vec3 n=axis==0u ? vec3(1,0,0) : axis==1u ? vec3(0,1,0) : vec3(0,0,1);
    if ((side&1u)!=0u) n=-n;
    vec3 a=n.yzx, b=cross(n,a);
    vec3 sum=vec3(0);
    float reach=u.grid.w*1.75;
    vec2 turn=vec2(1,0);
    for (int i=0;i<12;++i) {
        float r2=float(i)/12.0;
        vec3 dir=n*sqrt(1.0-r2)+(a*turn.x+b*turn.y)*sqrt(r2);
        float t=1050;
        vec3 normal;
        vec3 li=cast_room(org,dir,t,normal);
        sum+=li*(1.0-smoothstep(520.0,1050.0,t));
        if (i==0) reach=min(reach,t);
        turn=mat2(-0.737369,0.675490,-0.675490,-0.737369)*turn;
    }
    o_col=vec4(sum/12.0,reach);
}
