#version 450
#extension GL_GOOGLE_include_directive : require
#define SECTION_PATH
#define RAY_BINDING 2
layout(set=2,binding=0) uniform sampler2D surface;
layout(set=2,binding=1) uniform sampler2D history_tex;
#include "room_ray.glsl"
layout(location=0) in vec2 v_uv;
layout(location=0) out vec4 o_soft;
layout(location=1) out vec4 o_room;

bool occluded(vec3 p,vec3 d,float t) {
    if (u.options.x>0.0 && blocked_local(p,d,t)) return true;
    return u.path.x>0.0 && blocked_section(p,d,t);
}
vec2 disk(vec2 xi) {
    float a=6.2831853*xi.y;
    return sqrt(xi.x)*vec2(cos(a),sin(a));
}
#include "receiver_tap.glsl"

void main() {
    o_soft=vec4(1,1,0,0);
    o_room=vec4(0);
    vec2 shift;
    vec4 s=receiver_tap(v_uv*vec2(384,240),u.cam.zw,shift);
    if (s.w<=0.0 || length(s.xyz)<0.1) return;
    vec3 eye=vec3((v_uv*vec2(384,240)-u.cam.xy)/u.cam.zw,1);
    vec3 n=normalize(s.xyz);
    if(dot(n,eye)>0.0) n=-n;
    float z=s.w*(1.0+clamp(dot(n.xy,shift)/min(-0.002,dot(n,eye)),-0.05,0.05));
    vec3 x=pivot()+world_vec(eye*z);
    mat3 m=transpose(mat3(u.world[0].xyz,u.world[1].xyz,u.world[2].xyz));
    vec3 N=normalize(m*(n/vec3(dot(m[0],m[0]),dot(m[1],m[1]),dot(m[2],m[2]))));
    vec3 start=x+0.38*N;
    float seed=fract(52.982*fract(dot(gl_FragCoord.xy,vec2(0.06711056,0.00583715))));
    vec2 xi=fract(vec2(seed,seed*13.0)+u.path.y*vec2(0.75487766,0.56984029));
    vec2 uv=disk(xi);
    float ao=1.0, torch=1.0;
    if (u.reuse.y>0.0) {
        vec3 a=normalize(cross(N,abs(N.z)<0.95 ? vec3(0,0,1) : vec3(0,1,0)));
        vec3 ray=N*sqrt(1.0-xi.x)+a*uv.x+cross(N,a)*uv.y;
        if(occluded(start,ray,64.0)) ao=0.46;
    }
    uvec3 mask=uvec3(0);
    for (int i=0;i<int(u.reuse.x);i++) {
        Emitter l=u.source[i];
        bool beam=l.axis.w>0.0;
        if ((!beam && u.reuse.z<=0.0) || (beam && u.reuse.w<=0.0)) continue;
        vec3 delta=l.pos.xyz-start;
        if(l.axis.w<0.0) {
            float t=-dot(delta,l.axis.xyz)/max(dot(l.axis.xyz,l.axis.xyz),0.001);
            delta+=l.axis.xyz*clamp(t+0.44*(seed-0.5),0.0,1.0);
        }
        float d2=dot(delta,delta);
        if(d2<1.0 || d2>=l.pos.w*l.pos.w || dot(delta,N)<0.0) continue;
        if(beam) {
            if(dot(-delta,l.axis.xyz)<l.axis.w*sqrt(d2)) continue;
            delta+=4.5*(normalize(m[0])*uv.x+normalize(m[1])*uv.y);
        }
        float d=length(delta);
        if(occluded(start,delta/d,d-0.55)) {
            if (beam) torch=0.0;
            // FXC cannot dynamically address a vector component on
            // the left side in a variable-length visibility loop.
            else if (i<22) mask.x|=1u<<i;
            else if (i<44) mask.y|=1u<<(i-22);
            else mask.z|=1u<<(i-44);
        }
    }
    vec2 soft=vec2(torch,ao);
    if (u.path.z>0.0) {
        vec4 p=vec4(x,1);
        vec3 q=vec3(dot(u.old_view[0],p),dot(u.old_view[1],p),dot(u.old_view[2],p));
        vec2 st=(u.old_cam.xy+u.old_cam.zw*q.xy/max(q.z,1.0))/vec2(384,240);
        if(q.z>1.0 && all(greaterThanEqual(st,vec2(0))) && all(lessThanEqual(st,vec2(1)))) {
            vec4 last=textureLod(history_tex,st,0);
            float match=1.0-smoothstep(0.003,0.022,abs(last.w-q.z)/q.z);
            float turn=smoothstep(0.0005,0.022,length(st-v_uv));
            soft=mix(soft,last.xy,match*mix(vec2(0.79,0.93),vec2(0.30,0.68),turn));
        }
    }
    o_soft=vec4(soft,0,z);
    o_room=vec4(vec3(mask),z);
}
