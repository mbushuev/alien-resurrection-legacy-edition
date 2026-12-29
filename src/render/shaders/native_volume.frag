#version 450
#extension GL_GOOGLE_include_directive : require
#include "native_common.glsl"
#include "oled.glsl"
layout(location=0) in vec2 uv;
layout(location=0) out vec4 output_color;
layout(set=2,binding=0) uniform sampler2D zbuffer;
layout(set=2,binding=1) uniform sampler2D lamp;
layout(set=2,binding=2) uniform sampler2D shaft;

// Integrate the visible chord of a turbulent steam jet rather than
// compositing a camera-facing card. Jets follow the pipes into the court.
float steam(vec3 eye,vec3 ray,float path,vec3 nozzle,float rate) {
    vec3 scale=vec3(.68,1.,1.85);
    vec3 v=ray*scale,q=(eye-nozzle)*scale;
    float t=clamp(-dot(q,v)/dot(v,v),0.,path);
    if(length(q+v*t)>2.75)return 0.;
    float sum=0.;
    for(int i=0;i<17;i++){
        float at=t+(float(i)-8.)*.155;
        if(at<=0.||at>=path)continue;
        vec3 p=eye+ray*at-nozzle;
        float life=p.x+.58*p.y;
        float w=clamp(.15+.39*life,.08,1.36);
        vec2 st=vec2(p.x+.5*p.z,p.y-p.z*.65)-vec2(.95,.72)*u.event.x;
        float n=noise2(st*2.45)+.42*noise2(st*5.8)+.16*noise2(st*13.);
        vec2 radial=vec2(p.z+.22*(n-.55),p.y-.49*p.x*p.x+.54*(n-.68))/w;
        sum+=exp(-3.*dot(radial,radial))*smoothstep(-.05,.15,life)*
             (1.-smoothstep(1.45,3.6,life))*n*n*n/(.5+w);
    }
    return 1.-exp(-.56*sum*rate);
}
void main(){
    float z=texture(zbuffer,uv).r;
    vec3 r=u.camera.right.xyz,b=u.camera.up.xyz;
    vec3 v=u.camera.forward.xyz+(2.*uv.x-1.)*r/dot(r,r)+(1.-2.*uv.y)*b/dot(b,b);
    vec3 eye=u.camera.eye.xyz, ray=normalize(v);
    float path=min(65.,length(v)*.035/max(z,.000001));
    vec2 energy=vec2(0.);
    float dist=min(path,15.);
    vec4 l=project(u.lamp,eye), s=project(u.shaft,eye);
    vec4 dl=(project(u.lamp,eye+ray*dist)-l)/32.;
    vec4 ds=(project(u.shaft,eye+ray*dist)-s)/32.;
    float start=.35+.3*hash(floor(gl_FragCoord.xy));
    l+=dl*start; s+=ds*start;
    for(int i=0;i<32;i++,l+=dl,s+=ds) {
        float a=shaftLight(lamp,l);
        float f=shaftLight(shaft,s);
        energy+=vec2(a*a/(1.+l.w*l.w*.087),f/(1.+s.w*s.w*.04));
    }
    energy*=dist/32.;
    float plume=u.event.z>.001 ? steam(eye,ray,path,vec3(-1.71,1.29,18.26),u.event.z) : 0.;
    if(eye.z>28.)plume+=steam(eye,ray,path,vec3(-3.8,1.55,46.7),u.event.w);
    output_color=vec4(energy,min(1.,plume),path);
}
