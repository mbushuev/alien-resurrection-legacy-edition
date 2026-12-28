#version 450
#extension GL_GOOGLE_include_directive : require
layout(set=2,binding=0) uniform sampler2D visibility;
layout(set=2,binding=1) uniform sampler2D surface;
layout(set=3,binding=0,std140) uniform Projection { vec4 cam; } u;
layout(location=0) in vec2 v_uv;
layout(location=0) out vec4 o_col;
#include "receiver_tap.glsl"

// Filter only on this receiver. The source stores a quantised world
// normal above the three history bytes, so each neighbour costs one read.
vec4 decode(vec4 r) {
    uint age=uint(r.z)&255u;
    vec2 n=max(vec2(1),vec2(age&15u,age>>4u));
    vec2 vis=1.0-vec2(bitCount(uvec2(r.xy)&255u))*vec2(1.0,0.54)/n;
    return vec4(vis,n.x,r.w);
}

void main() {
    ivec2 size=textureSize(visibility,0);
    ivec2 p=ivec2(gl_FragCoord.xy);
    vec4 raw=texelFetch(visibility,p,0);
    vec4 c=decode(raw);
    o_col=vec4(1,1,0,0);
    if(c.w<=0.0) return;
    vec2 shift;
    vec2 page=v_uv*vec2(384,240);
    vec3 n=receiver_tap(page,u.cam.zw,shift).xyz;
    if(dot(n,n)<0.0001) return;
    n=normalize(n);
    vec3 eye=vec3((page-u.cam.xy)/u.cam.zw,1);
    if(dot(n,eye)>0.0) n=-n;
    // Predict inverse depth at the tap from the real face plane.
    // Neighbours on a ramp need not have similar camera depths.
    vec2 slope=n.xy*vec2(384,240)/(vec2(size)*u.cam.zw*min(-0.002,dot(n,eye)));
    vec3 key=floor(raw.xyz/256.0);
    float edge=0.0;
    vec2 total=vec2(1.0);
    vec2 sum=c.xy;
    // A settled, fully lit or dark disk has a hard contact edge.
    // Transitional visibility is a penumbra and retains full support.
    float contact=smoothstep(3.0,8.0,c.z)*abs(2.0*c.x-1.0);
    for(int y=-2;y<=2;y++) for(int x=-2;x<=2;x++) {
        int d=x*x+y*y;
        if(d==0 || d>5) continue;
        vec4 v=texelFetch(visibility,clamp(p+ivec2(x,y),ivec2(0),size-1),0);
        vec3 delta=floor(v.xyz/256.0)-key;
        float err=abs(v.w*(1.0+dot(slope,vec2(x,y)))-c.w)/c.w;
        float valid=(1.0-smoothstep(0.002,0.012,err))*(1.0-smoothstep(2.0,7.0,dot(delta,delta)));
        if(d<=2 && valid<0.7) edge=1.0;
        vec4 tap=decode(v);
        vec2 w=valid*exp2(-float(d)*vec2(0.70,0.34));
        w.x*=1.0-0.85*smoothstep(0.48,0.94,abs(c.x-tap.x))*smoothstep(1.0,8.0,c.z);
        w.x*=1.0-0.74*contact*smoothstep(0.06,0.46,abs(c.x-tap.x));
        total+=w;
        sum+=tap.xy*w;
    }
    // Reserve zero for the fast bilinear path. Only discontinuities
    // need a second, face-aware gather at full raster resolution.
    float code=1.0+dot(round(n*3.0)+3.0,vec3(1,8,64));
    o_col=vec4(sum/total,edge*code,c.w);
}
