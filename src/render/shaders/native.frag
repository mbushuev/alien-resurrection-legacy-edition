#version 450
#extension GL_GOOGLE_include_directive : require
#include "native_common.glsl"
#include "oled.glsl"
const float PI=3.14159265;
const uint LIGHT_FLAGS=64u, F_CONTRAST=64u;
layout(set=2,binding=0) uniform sampler2D shadow_map;
layout(set=2,binding=1) uniform sampler2D fan_map;
#include "lamp_filter.glsl"
#include "surface_brdf.glsl"
layout(location=0) in vec3 pos;
layout(location=1) flat in vec3 norm;
layout(location=2) flat in vec4 surface;
layout(location=0) out vec4 color;

void main(){
    vec3 V=normalize(u.camera.eye.xyz-pos);
    vec3 n=dot(norm,V)<0.?-norm:norm;
    bool blade=surface.a< -1.5;
    bool wet=!blade&&surface.a<0.;
    bool mirror=u.camera.eye.w<0.;
    if(mirror && (wet||pos.y<.002))discard;
    // Steel panels, milled channels, flush fasteners and oxidation are
    // anchored in world coordinates, also in the reflected camera.
    vec3 a=abs(n);
    vec2 st=a.y>.7?pos.xz:(a.x>.7?pos.zy:pos.xy);
    vec2 pitch=wet?vec2(1.65,2.35):vec2(1.82,1.37);
    vec2 cell=fract(st/pitch+.5);
    vec2 edge=min(cell,1.-cell)*pitch;
    float seam=min(edge.x,edge.y);
    float aa=clamp(fwidth(seam),.001,.04);
    float gap=smoothstep(.004-aa,.012+aa,seam);
    float bolt=1.-smoothstep(.012-aa,.019+aa,length(edge-.065));
    float grain=mix(noise2(st*vec2(39,125)),.5,smoothstep(.25,.85,length(fwidth(st)*vec2(39,125))));
    float stain=noise2(st*2.1)*.6+noise2(st*8.9)*.27+grain*.13;
    float streak=noise2(st*vec2(21,1.4));
    vec3 pigment=surface.rgb*(.53+.57*stain+.21*streak)*mix(.25,1.,gap);
    pigment=mix(pigment,vec3(.12,.055,.022),smoothstep(.67,.91,stain)*.53);
    pigment*=1.-.6*bolt;
    vec3 N=perturb_micro_normal(n,pos,stain*.006+gap*.004-bolt*.003,wet?.21:.35);
    float rough=wet?.26+.22*stain:.46+.31*stain;
    if(blade){pigment=surface.rgb; N=n; rough=.53;}
    bool base=u.circuit.y>0. && gl_FragCoord.x<u.circuit.y && !mirror;
    float outside=smoothstep(31.6,34.,pos.z);
    vec3 radiance=pigment*mix(vec3(.006,.009,.014),vec3(.061,.114,.15),outside);
    for(int i=0;i<int(u.circuit.x);i++) {
        Light l=u.sources[i];
        vec3 to=l.center_radius.xyz-pos;
        float d2=dot(to,to),r2=d2/(l.center_radius.w*l.center_radius.w);
        if(r2>1. || (pos.z-32.)*(l.center_radius.z-32.)<0. && u.circuit.z<.45) continue;
        vec3 L=to*inversesqrt(max(d2,.000001));
        float att=(1.-r2)*(1.-r2)/(1.+3.8*r2);
        vec3 power=l.energy.rgb*(l.energy.w*att);
        float spec=base?0.:eval_ggx_specular(N,V,L,rough,.046)*LAB_SPECULAR;
        radiance+=power*(max(0.,dot(base?n:N,L))*pigment+spec);
    }
    vec3 ray=pos-u.lamp.eye.xyz;
    vec3 incident=normalize(-ray);
    float cosine=dot(-incident,u.lamp.forward.xyz);
    float cone=smoothstep(.79,.97,cosine)*(.31+.69*smoothstep(.94,.996,cosine));
    if(cone>0. && u.event.y>.001 && dot(n,incident)>0.){
        float lit=base?1.:sample_flashlight_shadow(project(u.lamp,pos),n,ray,u.lamp.forward.xyz,0.022,blade);
        float flux=cone*lit*3.85*u.event.y/(1.+.071*dot(ray,ray));
        float spec=base?0.:eval_ggx_specular(N,V,incident,rough,.041);
        radiance+=vec3(1.,.91,.74)*flux*(pigment*max(dot(N,incident),0.)+spec);
    }
    if(!base) {
        vec3 to=u.shaft.eye.xyz-pos;
        float flow=shaftLight(fan_map,project(u.shaft,pos));
        vec3 L=normalize(to);
        radiance+=vec3(.34,.74,1.)*flow*3.45/(1.+.03*dot(to,to))*
           (pigment*max(0.,dot(N,L))+eval_ggx_specular(N,V,L,rough,.036));
    }
    if(surface.a>0.)radiance+=surface.rgb*surface.a;
    color=vec4(radiance,wet?1.:0.);
}
