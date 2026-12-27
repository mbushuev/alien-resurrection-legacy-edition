#version 450
#extension GL_GOOGLE_include_directive : require
layout(set=2,binding=0) uniform sampler2D surface;
layout(set=2,binding=1) uniform sampler2D fresh;
layout(set=2,binding=2) uniform sampler2D history_tex;
layout(location=0) in vec2 v_uv;
layout(location=0) out vec4 o_col;
layout(set=3,binding=0,std140) uniform Resolve {
    vec4 world[3];
    vec4 rect, cam, grid, options, reuse;
    vec4 old_view[3];
    vec4 old_rect, old_cam, path;
} u;

// The full resolution primary and direct visibility passes run every
// frame. Secondary paths alternate across a checkerboard. Reconstruct
// missing samples at the new surface before consulting the old image.
#include "receiver_tap.glsl"

void main() {
    o_col=vec4(0);
    vec2 page=u.rect.xy+v_uv*u.rect.zw;
    vec2 uv=page/vec2(384,240);
    vec2 delta;
    vec4 s=receiver_tap(page,u.cam.zw,delta);
    if(length(s.xyz)<0.1 || s.w<=0.0) return;
    vec3 n=normalize(s.xyz);
    vec3 eye=vec3((page-u.cam.xy)/u.cam.zw,1);
    if(dot(n,eye)>0.0) n=-n;
    float z=s.w*(1.0+clamp(dot(n.xy,delta)/min(-0.002,dot(n,eye)),-0.05,0.05));
    ivec2 pixel=ivec2(gl_FragCoord.xy);
    bool exact=((pixel.x+pixel.y+int(u.path.y))&1)==0;
    ivec2 offsets[4]=ivec2[4](ivec2(-1,0),ivec2(1,0),ivec2(0,-1),ivec2(0,1));
    float total=0.0;
    vec3 current=vec3(0);
    ivec2 size=textureSize(fresh,0);
    for(int k=0;k<(exact?1:4);k++) {
        ivec2 p=pixel+(exact ? ivec2(0) : offsets[k]);
        p.x>>=1;
        if(any(lessThan(p,ivec2(0))) || any(greaterThanEqual(p,size))) continue;
        vec4 tap=texelFetch(fresh,p,0);
        float w=1.0-smoothstep(0.008,0.08,abs(tap.w-z)/z);
        current+=w*tap.rgb;
        total+=w;
    }
    current/=max(0.0001,total);
    if(u.path.z>0.0) {
        vec4 v=vec4(eye*z,1);
        vec4 x=vec4(dot(u.world[0],v),dot(u.world[1],v),dot(u.world[2],v),1);
        vec3 q=vec3(dot(u.old_view[0],x),dot(u.old_view[1],x),dot(u.old_view[2],x));
        vec2 st=(u.old_cam.xy+u.old_cam.zw*q.xy/max(q.z,1.0)-u.old_rect.xy)/u.old_rect.zw;
        if(q.z>1.0 && all(greaterThanEqual(st,vec2(0))) && all(lessThanEqual(st,vec2(1)))) {
            vec4 last=textureLod(history_tex,st,0);
            float match=1.0-smoothstep(0.003,0.025,abs(last.w-q.z)/q.z);
            float turn=smoothstep(0.0004,0.028,length(st-v_uv));
            float blend=min(u.path.z,mix(0.92,0.31,turn));
            if(!exact) blend=mix(blend,1.0,0.74-0.60*turn);
            blend*=1.0-0.86*smoothstep(0.085,0.23,length(last.rgb-current));
            current=mix(current,last.rgb,(total>0.0 ? blend : 1.0)*match);
        }
    }
    o_col=vec4(current,z);
}
