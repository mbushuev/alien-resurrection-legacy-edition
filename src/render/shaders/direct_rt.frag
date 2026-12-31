#version 450
#ifdef USE_RQ
#extension GL_EXT_ray_query : require
#endif
#extension GL_GOOGLE_include_directive : require
#define SECTION_PATH
#define RAY_BINDING 2
layout(set=2,binding=0) uniform sampler2D surface;
layout(set=2,binding=1) uniform sampler2D history_tex;
#include "room_ray.glsl"
layout(location=0) in vec2 v_uv;
layout(location=0) out vec4 o_soft;
layout(location=1) out vec4 o_room;

float blocker(vec3 p,vec3 d,float t) {
#ifdef USE_RQ
    return scene_blocked(p,d,t,false);
#else
    float hit=u.options.x>0.0 ? blocked_local(p,d,t) : 0.0;
    if (hit>0.0 || u.path.x<=0.0) return hit;
    return blocked_section(p,d,t);
#endif
}
vec2 disk(vec2 xi) {
    float a=6.2831853*xi.y;
    return sqrt(xi.x)*vec2(cos(a),sin(a));
}
#include "receiver_tap.glsl"
#include "history_plane.glsl"
#include "ray_samples.glsl"

void main() {
    o_soft=vec4(0);
    o_room=vec4(0);
    vec2 shift;
    vec4 s=receiver_tap(v_uv*vec2(384,240),u.cam.zw,shift);
    if (s.w<=0.0 || length(s.xyz)<0.04) return;
    vec3 eye=vec3((v_uv*vec2(384,240)-u.cam.xy)/u.cam.zw,1);
    vec3 n=normalize(s.xyz);
    if(dot(n,eye)>0.0) n=-n;
    float z=s.w*(1.0+clamp(dot(n.xy,shift)/min(-0.002,dot(n,eye)),-0.05,0.05));
    vec3 x=pivot()+world_vec(eye*z);
    mat3 m=transpose(mat3(u.world[0].xyz,u.world[1].xyz,u.world[2].xyz));
    vec3 N=normalize(m*(n/vec3(dot(m[0],m[0]),dot(m[1],m[1]),dot(m[2],m[2]))));
    // The guest camera scales positions by about eight. Apply the
    // subpixel tolerance in world units, with a cap for distant rails.
    float range=length(m[2])*z;
    vec3 start=x+clamp(range*0.0024,0.38,1.10)*N;
    // Static local RT has no frame jitter. PT integrates a balanced
    // cycle of lens samples. A light stored as one bit uses the
    // closest point of the tube, never a new random position.
    float phase=u.path.x>0.0 ? mod(u.path.y,8.0) : 0.0;
    // The radial strata already vary within a 2x2 quad, but the
    // bit-reversed angles used to land in one quadrant. Give adjacent
    // receivers opposing directions even on the first frame after a cut.
    ivec2 px=ivec2(gl_FragCoord.xy);
    vec2 seed=ray_samples(px,0.0);
    seed.y+=float((px.x&1)*2+(px.y&1))*0.25;
    vec2 xi=fract(seed+phase*vec2(0.125,0.375));
    vec2 uv=disk(xi);
    // Two complementary samples replace older bits during motion.
    // The projected history and the stationary eight-frame cycle keep
    // the same format. Both lobes use the very same emitter disk.
    bool paired=u.path.z>0.0 && u.grid.w==0.0;
    int samples=paired ? 2 : 1;
    // Opposite azimuths stratify the cosine hemisphere. Vary the
    // radius pair across the eight-frame cycle independently of the lens.
    // Two opposing hemisphere directions repeat modulo half a turn.
    // Spread both radius and azimuth over the same-plane filter disk on
    // turns. A small scramble breaks up repeats along long straight edges.
    // Retain the block scramble during forward expansion and at rest.
    vec2 hemi=xi;
    vec3 oldForward=u.old_view[2].xyz;
    float travel=abs(dot(u.old_view[2],vec4(pivot(),1)));
    float swing=length(cross(oldForward,m[2]))*u.cam.z;
    if (paired && swing>0.75 && travel<8.0) {
        vec2 lattice=vec2(dot(vec2(px),vec2(0.39838,0.27296)),
                          dot(vec2(px),vec2(0.20665,0.01096)));
        hemi=fract(lattice+phase*vec2(0.125,0.375)+0.04*fract(seed));
    }
    vec2 first=paired ? disk(hemi) : uv;
    vec2 other=disk(vec2(1.0-hemi.x,hemi.y+0.5));
    uint ao=0u;
    uint torch=0u;
    // A rung or a vent may have very few neighbours on its own plane.
    // Integrate a second diameter there instead of blurring across it.
    vec4 depths=textureGather(surface,v_uv,3);
    vec4 residual=abs(depths-z);
    bool edge=paired && max(max(residual.x,residual.y),max(residual.z,residual.w))>0.04*z;
    int lensCount=edge ? 4 : samples;
    // Small isolated receivers also have too little same-plane support
    // for the two ambient rays. Complete the other two azimuths there.
    int ambientCount=edge ? 4 : samples;
    bool contact=false;
    float shadowTravel=0.0, exposure=0.0;
    // Keep the centroid on the emitter when moving. Independent radii
    // on opposite sides made thin cast shadows wobble between frames.
    // Keep E[r^2] = 0.5 for a uniform disk. Narrow the radial strata
    // of the moving pair so a thin bar does not alternate between
    // both rays missing it and both hitting. At rest use the full disk.
    vec2 diameter=uv*inversesqrt(max(1e-8,dot(uv,uv)))*sqrt(0.44+0.12*xi.x);
    const float lensRadius=2.15; // world units
    if (u.reuse.y>0.0) {
        vec3 a=normalize(cross(N,abs(N.z)<0.95 ? vec3(0,0,1) : vec3(0,1,0)));
        vec3 b=cross(N,a);
        for(int k=0;k<ambientCount;k++) {
            float r=k<2 ? hemi.x : fract(hemi.x+0.5);
            vec2 t=(k&1)==0 ? first : other;
            if(k>=2) t=disk(vec2(k==2 ? r : 1.0-r,hemi.y+(k==2 ? 0.25 : 0.75)));
            vec3 ray=N*sqrt((k&1)==0 ? 1.0-r : r)+a*t.x+b*t.y;
            if(blocker(start,ray,64.0)>0.0) ao|=1u<<k;
        }
    }
    uvec3 mask=uvec3(0);
    for (int i=0;i<int(u.reuse.x);i++) {
        Emitter l=u.source[i];
        bool beam=l.axis.w>0.0;
        if ((!beam && u.reuse.z<=0.0) || (beam && u.reuse.w<=0.0)) continue;
        vec3 delta=l.pos.xyz-start;
        if(l.axis.w<0.0 && l.rgb.w>=0.) {
            float t=-dot(delta,l.axis.xyz)/max(dot(l.axis.xyz,l.axis.xyz),0.001);
            delta+=l.axis.xyz*clamp(t,0.0,1.0);
        }
        float d2=dot(delta,delta);
        // A recessed emitter uses -axis.w for its physical radius, -rgb.w
        // for its coverage channel. Integrate in the lamp plane. The seven
        // sites have zero centroid, no camera phase, and avoid an axis-aligned
        // lattice that can alias with the pitch of a perforated guard.
        if (l.rgb.w<0.0 && !beam) {
            if (d2<1. || d2>=.8*l.pos.w*l.pos.w || dot(delta,N)<=0. ||
                dot(-delta,l.axis.xyz)<.34*sqrt(d2)) continue;
            vec3 axis=normalize(l.axis.xyz);
            vec3 a=normalize(cross(axis,abs(axis.y)<.94 ? vec3(0,1,0) : vec3(0,0,1)));
            vec3 b=cross(axis,a);
            const vec2 sites[7]=vec2[7](vec2(0),vec2(.89,.13),vec2(-.89,-.13),
                vec2(-.33,.77),vec2(.33,-.77),vec2(.39,.48),vec2(-.39,-.48));
            uint open=0u;
            for (int j=0;j<7;j++) {
                // Concentrate the samples on the hot core. The outer two
                // rays give the dimmer edges of a diffuser a softer tail.
                float extent=j==1 || j==2 ? .61 : .27;
                vec3 v=delta-extent*l.axis.w*(a*sites[j].x+b*sites[j].y);
                float len=length(v);
                if (dot(v,N)>0. && blocker(start,v/len,len-.55)<=0.) open++;
            }
            mask.z|=open<<(10u+3u*(uint(-l.rgb.w)-1u));
            continue;
        }
        // A missing bit means visible. Test the extra glossy annulus
        // too, or a wall beyond the diffuse radius becomes transparent.
        if(d2<1.0 || d2>=(beam ? 1.0 : abs(u.grid.z))*l.pos.w*l.pos.w || dot(delta,N)<0.0) continue;
        if(beam && dot(-delta,l.axis.xyz)<l.axis.w*sqrt(d2)) continue;
        // A newly exposed point has no blocker from which to compute
        // travel. Still reject old occlusion when the lens has shifted
        // across the segment. Forward travel along the ray is harmless.
        if (beam && paired) exposure=length(cross(u.old_rect.xyz,delta*inversesqrt(d2)));
        for(int k=0;k<(beam ? lensCount : 1);k++) {
            vec3 v=delta;
            if(beam) {
                vec2 t=paired ? ((k&1)==0 ? diameter : -diameter) : uv;
                if(k>=2) t=vec2(-t.y,t.x);
                v+=lensRadius*(normalize(m[0])*t.x+normalize(m[1])*t.y);
            }
            float d=length(v);
#ifdef USE_RQ
            float gap=scene_blocked(start,v/d,d-0.55,beam);
#else
            float gap=blocker(start,v/d,d-0.55);
#endif
            if (beam && paired && k==1 && ((gap>0.0)!=(torch!=0u)))
                lensCount=4;
            if(gap<=0.0) continue;
            if (beam) {
                torch|=1u<<k;
                // Similar triangles give R * gap / (d-gap) at the receiver.
                // Keep subpixel penumbrae sharp. The actual coverage still
                // comes from the disk rays, even across a floor/wall seam.
                float projection=(1.5*u.cam.w)*gap/(range*(d-gap));
                if (u.grid.z>0.) contact=contact || lensRadius*projection<1.0;
                // Component transverse to the ray, projected past this
                // blocker onto the actual receiver. Units are shadow texels.
                vec3 ray=v/d;
                vec3 shift=u.old_rect.xyz-ray*(dot(u.old_rect.xyz,N)/max(0.10,dot(ray,N)));
                float lateral=length(shift);
                shadowTravel=max(shadowTravel,projection*lateral);
            }
            // Keep constant channel indices for FXC.
            else if (i<22) mask.x|=1u<<i;
            else if (i<44) mask.y|=1u<<(i-22);
            else mask.z|=1u<<(i-44);
        }
    }
    // Two exact FIFO masks in half-float channels. Once the full
    // cycle has been seen a stationary surface gives the same answer
    // every frame. Still trace both tests, so doors and actors can move.
    uvec2 bits=uvec2(torch,ao);
    uvec2 added=uvec2(uint(lensCount),uint(ambientCount));
    uvec2 counts=added;
    // Each half stores an exact integer up to 2047. Keep three bits
    // above each byte for the receiver normal in world space.
    vec3 surfaceCode=round(3.0*N)+3.0;
    if (u.path.z>0.0 && u.path.x>0.0) {
        vec4 p=vec4(x,1);
        vec3 q=vec3(dot(u.old_view[0],p),dot(u.old_view[1],p),dot(u.old_view[2],p));
        vec2 st=(u.old_cam.xy+u.old_cam.zw*q.xy/max(q.z,1.0))/vec2(384,240);
        if (u.grid.w>0.0) { st=v_uv; q.z=z; }
        if(q.z>1.0 && all(greaterThanEqual(st,vec2(0))) && all(lessThan(st,vec2(1)))) {
            vec2 grid=vec2(textureSize(history_tex,0));
            ivec2 prev=ivec2(st*grid);
            vec4 last=texelFetch(history_tex,prev,0);
            // The nearest FIFO belongs to its texel centre. Evaluate
            // that depth on this plane before aging its visibility bits.
            float scale=1.0;
            if (u.grid.w==0.0)
                scale+=dot(old_slope(N,q),((vec2(prev)+0.5)/grid-st)*vec2(384,240));
            float match=1.0-smoothstep(0.003,0.022,abs(abs(last.w)*scale-q.z)/q.z);
            float turn=smoothstep(0.004,0.050,length(st-v_uv));
            vec3 gap=floor(last.xyz/256.0)-surfaceCode;
            match*=1.0-smoothstep(2.0,7.0,dot(gap,gap));
            uint previous=uint(last.z)&255u;
            uvec2 age=uvec2(previous&15u,previous>>4u);
            vec2 keep=match*vec2(u.path.w,1.0)*mix(vec2(7.0),vec2(4.0,6.0),turn);
            keep.x*=1.0-smoothstep(0.20,1.15,max(shadowTravel,exposure/lensRadius));
            counts+=min(min(age,uvec2(round(keep))),uvec2(8u)-added);
            bits|=(uvec2(last.xy)<<added)&((uvec2(1u)<<counts)-1u);
        } else if (paired && !edge && u.reuse.y>0.0) {
            // At the leading screen edge no previous hemisphere is
            // available. Complete two more strata here instead of
            // carrying a noisy first estimate across the whole wall.
            vec3 a=normalize(cross(N,abs(N.z)<0.95 ? vec3(0,0,1) : vec3(0,1,0)));
            vec3 b=cross(N,a);
            float r=fract(hemi.x+0.5);
            for (int j=0;j<2;j++) {
                vec2 t=disk(vec2(r,hemi.y+0.25+float(j)*0.5));
                if (blocker(start,N*sqrt(1.0-r)+a*t.x+b*t.y,64.0)>0.0) bits.y|=4u<<j;
                r=1.0-r;
            }
            counts.y=4u;
        }
    }
    o_soft=vec4(vec3(vec2(bits),float(counts.x+counts.y*16u))+256.0*surfaceCode,contact ? -z : z);
    o_room=vec4(vec3(mask),z);
}
