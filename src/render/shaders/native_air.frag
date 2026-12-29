#version 450
#extension GL_GOOGLE_include_directive : require
#include "native_common.glsl"
#include "oled.glsl"
layout(location=0) in vec2 uv;
layout(location=0) out vec4 output_color;
layout(set=2,binding=0) uniform sampler2D scene;
layout(set=2,binding=1) uniform sampler2D zbuffer;
layout(set=2,binding=2) uniform sampler2D reflected;
layout(set=2,binding=3) uniform sampler2D volume;

// Bilateral reconstruction of integrated air only. Keep geometry,
// planar receivers and the display path on the full resolution grid.
vec3 scatter(float distanceToSurface){
    vec2 size=vec2(textureSize(volume,0));
    vec2 pos=uv*size-.5;
    vec2 t=fract(pos);
    vec3 sum=vec3(0);
    float total=0.;
    for(int j=0;j<=1;j++)for(int i=0;i<=1;i++){
        vec2 w=mix(1.-t,t,vec2(i,j));
        vec4 s=textureLod(volume,(floor(pos)+vec2(i,j)+.5)/size,0.);
        float diff=abs(s.w-distanceToSurface)/(.05+.08*distanceToSurface);
        float weight=w.x*w.y/(1.+diff*diff);
        sum+=s.xyz*weight*min(1.,distanceToSurface/max(s.w,.05)); total+=weight;
    }
    return sum/max(total,1.e-7);
}
void main(){
    vec4 src=texture(scene,uv);
    float z=texture(zbuffer,uv).r;
    vec3 r=u.camera.right.xyz,b=u.camera.up.xyz;
    vec3 v=u.camera.forward.xyz+(2.*uv.x-1.)*r/dot(r,r)+(1.-2.*uv.y)*b/dot(b,b);
    vec3 eye=u.camera.eye.xyz, ray=normalize(v);
    float path=min(65.,length(v)*.035/max(z,.000001));
    vec3 p=eye+ray*path;
    bool base=gl_FragCoord.x<u.circuit.y;
    vec3 c=src.rgb;
    if(u.pad>0.){
        // The native game world pipeline has already applied a filmic
        // shoulder. Recover linear energy for mist and the planar receiver.
        c=pow(c,vec3(2.2));
        c/=max(vec3(.09),1.-c);
        if(base){output_color=vec4(src.rgb,1.);return;}
    }
    if(z<.000001)c=vec3(.048,.102,.16)*(.74+.35*ray.y);
    if(src.a>.5 && abs(p.y)<.05 && !base && (int(u.circuit.w)&1)==0){
        vec2 q=p.xz;
        float ripple=noise2(q*vec2(5.,41.)+u.event.x*.16);
        float water=smoothstep(.16,.73,.64*noise2(q*1.11)+.22*noise2(q*3.7)+.14*ripple);
        vec2 st=uv+vec2(.004*(noise2(q*32.)-.5),(.008+.017*(1.-water))*(ripple-.5));
        vec3 image=texture(reflected,st).rgb*.5;
        vec2 dy=vec2(.00084,.0029)*(2.-water);
        image+=.25*(texture(reflected,st+dy).rgb+texture(reflected,st-dy).rgb);
        float fresnel=.14+.86*pow(1.-clamp(abs(ray.y),0.,1.),4.);
        c+=image*(LAB_REFLECTION*fresnel*(.16+1.25*water));
    }
    // Bounded ray segments in lamp space. Sample the same shadow maps as
    // the surface shader. Occluders can move even when the camera is still.
    if(!base && (int(u.circuit.w)&2)==0){
        vec3 air=scatter(path);
        vec2 energy=air.xy;
        c+=LAB_SHAFTS*(vec3(.083,.076,.058)*energy.x*u.event.y+
            vec3(.078,.194,.32)*energy.y*(u.shaft.eye.z>30.?u.event.w:1.));
        c=mix(c,vec3(.32,.49,.58),air.z*.88);
        float exterior=smoothstep(31.9,35.,p.z);
        float fog=1.-exp(-max(0.,path-max(0.,32.-eye.z))*
                         (.056+.085*exp(-abs(p.y)*.65)));
        // The gate reveals a cold haze. As the floodlights sequence on,
        // the air above ankle level clears and a low mist remains.
        float ground=1.-smoothstep(.05,2.4,max(p.y,0.));
        float clearAir=1.-u.event.w*(.78-.24*ground);
        c=mix(c,vec3(.074,.146,.221),fog*exterior*clearAir);
        if(eye.z>32. && u.event.w>.01){
            // Two visible cones from the lamps either side of the court.
            for(int j=0;j<2;j++){
                float side=j==0?-1.:1.;
                vec3 q=eye-vec3(side*4.29,5.75,50);
                float d=clamp(-dot(q.xz,ray.xz)/max(.01,dot(ray.xz,ray.xz)),0.,path);
                vec3 v=q+ray*d;
                float rad=.36+max(0.,-v.y)*.29;
                float cone=exp(-3.*dot(v.xz,v.xz)/(rad*rad))*smoothstep(-6.,-4.,v.y)
                           *(1.-smoothstep(-.12,.04,v.y));
                c+=vec3(.102,.19,.24)*cone*u.event.w;
            }
        }
        c=mix(c,vec3(.013,.027,.043),1.-exp(-.006*path));
    }
    // Encode for the production display shoulder, bloom and black toe.
    float start=smoothstep(.2,6.,u.event.x);
    // A dark adaptation beat. Leave the lamp cores readable throughout.
    c*=mix(.025+smoothstep(.05,.7,max(c.r,max(c.g,c.b)))*.23,1.,start);
    c=max(c-vec3(.0012),vec3(0.));
    output_color=vec4(pow(c/(1.+c),vec3(1./2.2)),1.);
}
