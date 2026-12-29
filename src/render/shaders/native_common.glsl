struct Lens { vec4 eye, right, up, forward; };
struct Light { vec4 center_radius, energy; };
#ifdef VERTEX_PASS
layout(set=1,binding=0,std140)
#else
layout(set=3,binding=0,std140)
#endif
uniform NativeFrame {
    Lens camera, lamp, shaft;
    vec4 event;    // seconds, flashlight, pressure, outside power
    vec4 circuit;  // active lights, split view, door, alarm
    float shadow_near_ratio, shadow_texel_size, lamp_tan_half, pad;
    Light sources[16];
} u;

vec4 project(Lens c,vec3 p) {
    vec3 q=p-c.eye.xyz;
    return vec4(dot(c.right.xyz,q),dot(c.up.xyz,q),0.035,dot(c.forward.xyz,q));
}
#ifndef VERTEX_PASS
float hash(vec2 s) {
    vec3 v=fract(vec3(s.xyx)*vec3(.1031,.1030,.0973));
    v+=dot(v,v.yzx+33.33);
    return fract((v.x+v.y)*v.z);
}
float noise2(vec2 p) {
    vec2 g=floor(p),f=fract(p);
    f=f*f*(3.-2.*f);
    return mix(mix(hash(g),hash(g+vec2(1,0)),f.x),
               mix(hash(g+vec2(0,1)),hash(g+vec2(1)),f.x),f.y);
}
float shaftLight(sampler2D depth,vec4 q) {
    if(q.w<.035) return 0.;
    vec3 p=q.xyz/q.w;
    float f=1.-smoothstep(.64,1.,dot(p.xy,p.xy));
    if(f<=0.)return 0.;
    float d=textureLod(depth,.5+p.xy*vec2(.5,-.5),0.).r;
    return f*(1.-smoothstep(.001,.014,d/p.z-1.));
}
#endif
