#version 450
#ifdef USE_RQ
#extension GL_EXT_ray_query : require
#endif
#extension GL_GOOGLE_include_directive : require
#define SECTION_PATH
#define AIR_PATH
#define RAY_BINDING 3
layout(set=2,binding=0) uniform sampler2D surface;
layout(set=2,binding=1) uniform sampler2D history_tex;
layout(set=2,binding=2) uniform sampler2D old_depth;
#include "room_ray.glsl"
#include "receiver_tap.glsl"
layout(location=0) in vec2 v_uv;
layout(location=0) out vec4 o_air;
layout(location=1) out float o_depth;

// Single scattering, in world units. The same alpha-tested static and
// animated geometry blocks surface and in-scattering rays.
bool occluded(vec3 p,vec3 dir,float reach) {
    if (reach<.6) return false;
#ifdef USE_RQ
    return scene_blocked(p,dir,reach,false)>0.;
#else
    if (u.options.x>0. && blocked_local(p,dir,reach)>0.) return true;
    return u.path.x>0. && blocked_section(p,dir,reach)>0.;
#endif
}

float phase_hg(float mu) {
    float g=clamp(u.medium.w,-.85,.85);
    float d=max(.01,1.+g*g-2.*g*clamp(mu,-1.,1.));
    return (1.-g*g)*inversesqrt(d*d*d);
}

float puff_density(vec3 p) {
    float density=0.;
    for (int j=0;j<int(u.grid.x);j++) {
        vec4 cloud=u.puffs[2*j];
        vec3 q=(p-cloud.xyz)/cloud.w;
        float h=1.-dot(q,q);
        if (h<=0.) continue;
        float swirl=sin(dot(q,vec3(2.,-4.,3.))+u.grid.y*1.7+sin(q.z*5.+u.grid.y));
        density+=h*h*u.puffs[2*j+1].x*(.84+.16*swirl);
    }
    return min(1.5,density);
}

// Integral of the compact (1-r²)² density over the part of the puff
// between the eye and the first surface. Use the same chord for extinction
// and light from a near-eye spot so a thin jet cannot fall between steps.
float puff_column(vec4 c,vec3 eye,vec3 ray,float far_t,out float distance_t) {
    distance_t=0.;
    vec3 v=(c.xyz-eye)/c.w;
    float along=dot(v,ray);
    vec3 offset=v-ray*along;
    float h2=1.-dot(offset,offset);
    if (h2<=0.) return 0.;
    float h=sqrt(h2);
    vec2 t=clamp(vec2(-along,far_t/c.w-along),-h,h);
    vec2 ti=t*(h2*h2+t*t*(.2*t*t-2.*h2/3.));
    distance_t=(along+.5*(t.x+t.y))*c.w;
    return max(0.,ti.y-ti.x)*c.w;
}

float column(vec3 eye,vec3 ray,float far_t) {
    float depth=0.;
    for (int i=0;i<int(u.grid.x);i++) {
        float t;
        depth+=puff_column(u.puffs[2*i],eye,ray,far_t,t)*.00060*u.puffs[2*i+1].x;
    }
    return depth;
}

// Backscatter from the player light is confined to real steam. Evaluate
// the cone and its shadow at each visible chord, independent of wall depth.
vec3 beam(Emitter l,vec3 eye,vec3 ray,float far_t) {
    float sum=0.;
    for (int j=0;j<int(u.grid.x);j++) {
        float t;
        float mass=puff_column(u.puffs[2*j],eye,ray,far_t,t)*u.puffs[2*j+1].x;
        if (mass<=.01) continue;
        vec3 p=eye+ray*t;
        vec3 d=l.pos.xyz-p;
        float dist2=max(.01,dot(d,d));
        float r2=dist2/(l.pos.w*l.pos.w);
        if (r2>=1.) continue;
        vec3 wi=d*inversesqrt(dist2);
        float cosine=dot(-wi,l.axis.xyz);
        float cone=smoothstep(l.axis.w,max(l.axis.w+.0001,l.rgb.w),cosine)*
                   mix(.12,1.,smoothstep(.90,.998,cosine));
        float fade=smoothstep(24.,145.,t)*(1.-r2)*(1.-r2)/(1.+5.*r2);
        float w=mass*cone*fade*phase_hg(dot(ray,wi));
        if (w>.02 && !occluded(p,wi,sqrt(dist2)-.45)) sum+=w;
    }
    return l.rgb.xyz*(.00046*sum);
}

vec3 integrate(Emitter l,vec3 eye,vec3 ray,float far_t,bool steam) {
    if (l.axis.w>0.) return steam ? beam(l,eye,ray,far_t) : vec3(0);
    bool opening=l.rgb.w<0.;
    bool strip=l.axis.w<0. && !opening;
    vec3 axis=strip ? l.axis.xyz : vec3(0);
    vec3 centre=l.pos.xyz+.5*axis-eye;
    float radius=l.pos.w+.5*length(axis);
    float along=dot(centre,ray);
    vec3 offset=centre-ray*along;
    float h2=radius*radius-dot(offset,offset);
    if (h2<=0.) return vec3(0);
    float halfLen=sqrt(h2);
    float start=max(1.,along-halfLen);
    float finish=min(far_t,along+halfLen);
    if (finish<=start) return vec3(0);
    // Stable quadrature over the occupied interval. Reproject the result
    // without adding a new noise phase on every static frame.
    int steps=u.grid.z>1. ? (opening ? 12 : (u.grid.x>0. ? 8 : 4)) : 2;
    float stepLen=(finish-start)/float(steps);
    // Spread the quadrature over the physical aperture. A single point
    // behind a bar can extinguish a whole shaft. Opposite sites keep
    // the centroid fixed as the camera turns, including on Low.
    vec3 side=vec3(0),up=vec3(0);
    if (opening) {
        vec3 n=l.axis.xyz;
        side=normalize(cross(n,abs(n.y)<.94 ? vec3(0,1,0) : vec3(0,0,1)));
        up=cross(n,side);
    }
    float sum=0.;
    for (int k=0;k<steps;k++) {
        float t=start+(float(k)+.5)*stepLen;
        vec3 p=eye+ray*t;
        vec3 d=l.pos.xyz-p;
        if (strip) d+=axis*clamp(-dot(d,axis)/max(.001,dot(axis,axis)),0.,1.);
        if (opening) {
            const vec2 disk[6]=vec2[6](vec2(.43,.08),vec2(-.43,-.08),
                vec2(-.18,.38),vec2(.18,-.38),vec2(.10,.08),vec2(-.10,-.08));
            vec2 xy=disk[k%6];
            // More energy travels through the centre of the aperture.
            // Keep opposite pairs so beam edges stay put on a turn.
            d-=l.axis.w*.74*(side*xy.x+up*xy.y);
        }
        float dist2=max(.01,dot(d,d));
        float r2=dist2/(l.pos.w*l.pos.w);
        if (r2>=1.) continue;
        vec3 wi=d*inversesqrt(dist2);
        float falloff=(1.-r2)*(1.-r2)/(1.+5.*r2);
        float density=u.medium.x;
        if (opening) {
            // Concentrate the shaft along the aperture normal. Reserve the
            // high gain for dust, never multiply local steam by it again.
            falloff*=smoothstep(.67,.97,dot(-wi,l.axis.xyz));
            density*=mix(110.,215.,u.grid.w);
        }
        if (falloff<.002) continue;
        if (steam) density+=.00040*puff_density(p);
        float weight=falloff*density*phase_hg(dot(ray,wi))*smoothstep(12.,100.,t);
        if (weight*stepLen<.000012) continue;
        if (!occluded(p,wi,sqrt(dist2)-.45)) sum+=weight;
    }
    return l.rgb.xyz*(sum*stepLen);
}

void main() {
    o_air=vec4(0);
    o_depth=0.;
    vec2 page=u.rect.xy+v_uv*u.rect.zw;
    vec2 shift;
    float z=receiver_tap(page,u.cam.zw,shift).w;
    if (z<=0.) return;
    o_depth=min(z,65000.);
    vec3 view=vec3((page-u.cam.xy)/u.cam.zw,1.);
    vec3 eye=pivot()+world_vec(vec3(0,0,u.options.y));
    vec3 delta=world_vec(view*z-vec3(0,0,u.options.y));
    float extent=length(delta);
    if (extent<2.) return;
    vec3 ray=delta/extent;
    float far_t=min(2800.,extent);
    // The compact support test also rejects every local density lookup
    // on pixels whose visible segment misses all clouds.
    float local=u.grid.x>0. ? column(eye,ray,far_t) : 0.;
    float tau=u.grid.w>0. ? min(.72,(far_t*u.medium.x+local)*u.medium.y) : 0.;
    vec3 total=vec3(0);
    for (int i=0;i<int(u.reuse.x);i++) total+=integrate(u.source[i],eye,ray,far_t,local>0.);
    vec3 light=max(vec3(0),total*u.medium.z*exp(-.5*tau));
    // Suppress the sub-black tail of distant practicals, not the scene itself.
    light*=smoothstep(.00007,.0015,max(light.r,max(light.g,light.b)));
    vec4 current=vec4(light/(1.+2.4*light),1.-exp(-tau));
    if (u.path.z>0.) {
        vec4 pos=vec4(eye+delta,1.);
        vec3 v=vec3(dot(pos,u.old_view[0]),dot(pos,u.old_view[1]),dot(pos,u.old_view[2]));
        vec2 prev=(u.old_cam.xy+u.old_cam.zw*v.xy/max(v.z,1.)-u.old_rect.xy)/u.old_rect.zw;
        if (u.path.y>0.) { prev=v_uv; v.z=z; }
        if (v.z>0. && all(greaterThan(prev,vec2(0))) && all(lessThan(prev,vec2(1)))) {
            float error=abs(textureLod(old_depth,prev,0.).x-v.z)/v.z;
            vec4 last=textureLod(history_tex,prev,0.);
            float change=length(last.rgb-current.rgb);
            float keep=u.path.z*(1.-smoothstep(.006,.055,error))*(1.-smoothstep(.0008,.009,change));
            // No afterimage on a beam switch, expired flash or new occluder.
            vec4 bound=current*.5;
            current=mix(current,clamp(last,current-bound,current+bound),keep);
        }
    }
    o_air=current;
}
