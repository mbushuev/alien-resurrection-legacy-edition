#version 450
#ifdef USE_RQ
#extension GL_EXT_ray_query : require
#endif
#extension GL_GOOGLE_include_directive : require
#define SECTION_PATH
#define RAY_BINDING 2
layout(set=2,binding=0) uniform sampler2D surface;
layout(set=2,binding=1) uniform sampler2D scene_tex;
#include "room_ray.glsl"
layout(location=0) in vec2 v_uv;
layout(location=0) out vec4 o_col;

#include "path_layers.glsl"
#include "skin.glsl"

// Cosine importance sampling. Lambert's cosine and the sampling PDF
// cancel, so the throughput below only needs the diffuse reflectance.
vec3 hemisphere(vec3 n, vec2 xi) {
    vec3 a=normalize(cross(n,abs(n.z)<0.95 ? vec3(0,0,1) : vec3(0,1,0)));
    float phi=6.2831853*xi.y;
    return n*sqrt(1.0-xi.x)+(a*cos(phi)+cross(n,a)*sin(phi))*sqrt(xi.x);
}

// Sample a live source at the next surface, including lights behind
// the eye. Weight selection by its unoccluded irradiance so even many
// changing lights cost only one additional visibility ray.
vec3 direct_sample(vec3 x,vec3 n,float r,vec3 wo,vec3 pigment,bool character,
                   bool mirrorMap, inout vec3 emission) {
    vec3 incoming=vec3(0), toward=vec3(0);
    float total=0.0, distance_to_light=0.0;
    for (int i=0;i<int(u.reuse.x);i++) {
        Emitter l=u.source[i];
        bool recess=l.rgb.w<0. && l.axis.w<=0.;
        vec3 delta=l.pos.xyz-x;
        if (recess) {
            if (dot(delta,delta)>=l.pos.w*l.pos.w) continue;
            // Only the front of the emitting patch can return its image.
            // The closest-hit test has already resolved the cutout, doors
            // and live geometry. Undo both surface offsets for this test.
            vec3 axis=normalize(l.axis.xyz);
            if (mirrorMap && dot(axis,n)>.98) {
                vec3 offset=delta+.65*n-1.5*axis;
                float dist2=dot(offset,offset)/(l.axis.w*l.axis.w);
                float core=smoothstep(.47,.84,max(pigment.r,max(pigment.g,pigment.b)));
                if (abs(dot(offset,axis))<1.25)
                    emission=max(emission,l.rgb.xyz*pigment*(core*(1.-smoothstep(1.,2.56,dist2))));
            }
        }
        bool beam=l.axis.w>0.0;
        if (l.axis.w<0.0 && !recess)
            delta+=l.axis.xyz*clamp(-dot(l.axis.xyz,delta)/max(0.001,dot(l.axis.xyz,l.axis.xyz)),0.0,1.0);
        float d2=dot(delta,delta);
        if (d2<2.0 || d2>=l.pos.w*l.pos.w || dot(delta,n)<=0.0) continue;
        float d=sqrt(d2);
        vec3 wi=delta/d;
        float f=d2/(l.pos.w*l.pos.w);
        float gain=dot(n,wi)*(1.0-f)*(1.0-f)/(1.0+2.4*f);
        // The receiver sees the lamp through the same perforated
        // geometry. Share the one visibility query with all other lights.
        if (recess) gain=1.7*dot(n,wi)*smoothstep(.34,.94,dot(-wi,l.axis.xyz))*
                         (1.-smoothstep(.08,.80,f))/(1.+10.*f);
        if (beam) gain*=smoothstep(l.axis.w,l.rgb.w,dot(-wi,l.axis.xyz));
        vec3 value=l.rgb.xyz*gain;
        float w=max(value.x,max(value.y,value.z));
        if (w<0.002) continue;
        total+=w;
        if (r*total<w) {
            incoming=value/w;
            toward=wi;
            distance_to_light=d;
        }
        // Conditional remapping keeps the residual uniform.
        r=(r*total<w) ? r*total/w : (r*total-w)/max(0.00001,total-w);
    }
    if (total<=0.0) return vec3(0);
    float limit=distance_to_light-1.0;
#ifdef USE_RQ
    if (scene_blocked(x,toward,limit,false)>0.0) return vec3(0);
#else
    if ((u.options.x>0.0 && blocked_local(x,toward,limit)>0.0) || blocked_section(x,toward,limit)>0.0) return vec3(0);
#endif
    vec3 response=pigment*pigment*0.72;
    if (character) {
        // A character in the reflected view still catches the lamp
        // on its curved silhouette, even with very dark albedo.
        vec3 h=toward+wo;
        float nh=max(0.0,dot(n,h)*inversesqrt(max(dot(h,h),0.0001)));
        float fresnel=0.04+0.38*pow(1.0-clamp(dot(wo,n),0.0,1.0),5.0);
        response+=vec3(fresnel*(0.12+3.0*pow(nh,24.0)));
    }
    return incoming*min(total,1.6)*response;
}

// The guest's baked vertex irradiance and luminous textures provide
// outgoing radiance along the path. Light transport is in approximate
// linear RGB. Always intersect the section, even for an off-camera ray.
vec3 transport(vec3 org, vec3 dir, vec2 xi, bool glossy, out bool actor, out vec3 emission) {
    emission=vec3(0);
    actor=false;
    vec3 energy=vec3(0), throughput=vec3(1);
    for (int bounce=0;bounce<3;bounce++) {
        float far_t=abs(u.path.w);
#ifdef USE_RQ
        float t=far_t;
        int idx;
        vec3 bary;
#else
        float live_t=far_t;
#endif
        vec3 n=vec3(0), pigment=vec3(0);
        uint kind=0u;
        vec3 incoming=vec3(0);
#ifdef USE_RQ
        bool live;
        if (intersectScene(org,dir,0.35,gl_RayFlagsNoneEXT,t,idx,bary,live)) {
            if (live) incoming=shadeLive(idx,bary,dir,n,pigment,kind);
            else incoming=shadeMap(idx,bary,dir,n,pigment,kind);
        }
        bool from_map=!live;
#else
        // A live mesh can bound a much longer section query. Admit
        // exactly one extra float step so ties still go to the MAP.
        if (u.options.x>0.0) {
            uint omit=(glossy && bounce==0) ? (uint(u.reuse.y)&96u) : 0u;
            incoming=local_hit(org,dir,live_t,n,pigment,kind,omit);
        }
        float t=live_t;
        float limit=min(far_t,uintBitsToFloat(floatBitsToUint(t)+1u));
        vec3 sn, sc;
        uint sk;
        vec3 room=section_hit(org,dir,limit,sn,sc,sk,0u);
        bool from_map=limit<=live_t;
        if(from_map) {
            t=limit;
            n=sn;
            pigment=sc;
            kind=sk;
            incoming=room;
        }
#endif
        // Moving doors change the reflected silhouette as well.
        // The same signed history tag covers a changing atlas picture.
        // A stationary camera must not freeze the previous video cell.
        if (glossy && bounce==0)
            actor=from_map ? kind==4u : kind==1u || (kind==2u && u.grid.z>0.0);
        bool thin=glossy && bounce==0 && u.grid.x>0;
        bool missed=t>=abs(u.path.w);
        if (missed && !thin) break;
        // Test control: isolate first mirror hits behind the eye by class.
        if (!missed && glossy && bounce==0 && ((u.path.w<0 && from_map) || ((uint(u.reuse.y)&kind)!=0u && !from_map))) {
            vec3 forward=world_vec(vec3(0,0,1));
            if (dot(org+dir*t-pivot()-forward*u.options.y,forward)<0.0) break;
        }
        // A visible light surface can appear in the glossy image. Clamp
        // isolated bright diffuse hits to keep low sample counts usable.
        if (!missed && bounce==0 && u.reuse.x>0.0) {
            vec3 x=org+dir*t+n*0.65;
            vec3 light=direct_sample(x,n,fract(xi.x*3.0+xi.y*7.0),-dir,pigment,actor && kind==1u,
                                     glossy && from_map,emission);
            incoming=max(incoming,emission);
            // A powered display already includes live vertex lighting.
            incoming=from_map && kind==4u ? max(incoming,light) : incoming+light;
        }
        if (thin) incoming=layers(org,dir,t,incoming,emission,actor);
        if (missed) { energy+=incoming; break; }
        float fog=1.0/(1.0+t*t*(1.0/11000000.0));
        energy+=throughput*fog*min(incoming,vec3(glossy && bounce==0 ? 1.6 : 0.69));
        throughput*=fog*min(pigment*pigment*0.68,vec3(0.65));
        if (bounce==2 || u.options.w<=0.0 || max(throughput.x,max(throughput.y,throughput.z))<0.008) break;
        org+=dir*t+0.65*n;
        xi=fract(xi.yx*vec2(1.324718,1.754878)+vec2(0.56984,0.325));
        dir=hemisphere(n,xi);
    }
    return energy;
}

#include "receiver_tap.glsl"
#include "ray_samples.glsl"
#define WAKE_LIST u.wake
#include "water.glsl"

void main() {
    o_col=vec4(0);
    // Primary visibility comes from the original raster, including
    // animated meshes, masks, the wide view and PSX texture coordinates.
    vec2 sample_uv=v_uv;
    float half_texel=0.5/480.0;
    sample_uv.x+=((int(gl_FragCoord.y)+int(u.path.y))&1)==0 ? -half_texel : half_texel;
    vec2 page=u.rect.xy+sample_uv*u.rect.zw;
    vec2 uv=page/vec2(384,240);
    vec2 correction;
    vec4 s=receiver_tap(page,u.cam.zw,correction);
    float finish=length(s.xyz);
    if (finish<0.1 || s.w<=0.0) return;
    vec3 eye=vec3((page-u.cam.xy)/u.cam.zw,1);
    vec3 n=s.xyz/finish;
    if (dot(n,eye)>0.0) n=-n;
    float z=s.w*(1.0+clamp(dot(n.xy,correction)/min(-0.002,dot(n,eye)),-0.05,0.05));
    vec3 pos=pivot()+world_vec(eye*z);
    vec3 dir=normalize(world_vec(eye*z-vec3(0,0,u.options.y)));
    mat3 m=transpose(mat3(u.world[0].xyz,u.world[1].xyz,u.world[2].xyz));
    vec3 N=normalize(m*(n/vec3(dot(m[0],m[0]),dot(m[1],m[1]),dot(m[2],m[2]))));
    bool pool=finish>1.25;
    bool skin=finish<.20;
    vec3 start=pos+0.85*N;
    if (pool) {
        vec3 surface=interface_waves(pos.xz,u.liquid.x);
        vec2 ripple=surface.xy+disturbance(pos,surface).xy;
        N=normalize(N+sign(N.y)*vec3(ripple.x,0,ripple.y));
    }
    float nv=clamp(-dot(N,dir),0.0,1.0);
    // Interleaved sites must each cover a full angular sequence.
    // Reusing the same phase on odd and even columns gives matching
    // distributions rather than disjoint halves of a sample disk.
    float phase=mod(floor(0.5*u.path.y),8.0);
    vec2 xi=fract(ray_samples(ivec2(gl_FragCoord.xy),0.0)+phase*vec2(0.375,0.125));
    vec4 base=textureLod(scene_tex,uv,0.0);
    float pigment=clamp(base.a*2.0-1.0,0.0,1.0);
    vec3 radiance=vec3(0);
    bool actor=false;
    vec3 emission;
    if (!pool && u.options.w>0 && pigment>0.015) {
        vec3 li=transport(start,hemisphere(N,xi),xi,false,actor,emission);
        vec3 low=base.rgb+0.095;
        radiance=sqrt(low*low+li*pigment*0.26)-low;
    }
    float coat=smoothstep(.32,.95,finish);
    // A rough painted panel reflects a much wider cone than clean
    // metal. Reduce the coherent image on the former, especially
    // across shallow bevels. Leave the broad diffuse path intact.
    // Dark steel can fail the generic glossy threshold. Spend a ray
    // only inside the reflected cone of a nearby fixture. Lighting
    // comes from the actual hit, never from the cone itself.
    float apertureWeight=0.;
    if (!pool && !skin && u.options.z>0.) {
        vec3 mirror=reflect(dir,N);
        for (int i=int(u.reuse.x)-1;i>=0;i--) {
            Emitter lamp=u.source[i];
            if (lamp.rgb.w>=0. || lamp.axis.w>=0.) break;
            vec3 toLamp=lamp.pos.xyz-start;
            float d2=max(1.,dot(toLamp,toLamp));
            float reach=1.-smoothstep(.25,1.,d2/(lamp.pos.w*lamp.pos.w));
            float alignment=dot(mirror,toLamp)*inversesqrt(d2);
            apertureWeight=max(apertureWeight,.064*reach*smoothstep(.83,.99,alignment));
        }
    }
    float polish=coat*coat;
    float weight=coat*(mix(.023,.117,polish)+mix(.038,.225,polish)*pow(1.0-nv,5.0));
    if (pool) {
        float f=.021+.979*pow(1.-nv,5.);
        float tir=(1.-smoothstep(.59,.74,nv))*u.liquid.y;
        weight=(.052+.54*f+.22*tir-.035*(u.liquid.y-tir))*smoothstep(1.,28.,length(pos-pivot()));
    }
    // Fresnel of a clear fluid on dark tissue. Share the existing
    // glossy path, including occluders outside the view.
    float gloss=skin ? receiver_gloss(finish) : 1.;
    if (skin) weight=gloss*(.105*gloss+.39*pow(1.-nv,5.));
    if (u.options.z>0 && max(weight,apertureWeight)>0.004 && nv>0.012) {
        // Truncated GGX microfacet sampling. Limit the long tail at one
        // sample per pixel, and preserve grazing energy on polished steel.
        // Map coat directly to roughness. The extra polish curve
        // below controls highlight energy independently of spread.
        float rough=mix(0.33,0.075,smoothstep(0.12,0.95,coat));
        if (skin) rough=.075+.14*(1.-gloss);
        if (pool) rough=.046;
        float phi=6.2831853*xi.y;
        vec3 tangent=normalize(cross(N,abs(N.z)<0.95 ? vec3(0,0,1) : vec3(0,1,0)));
        float spread=rough*rough*sqrt(xi.x/max(0.18,1.0-xi.x));
        vec3 h=normalize(N+spread*(cos(phi)*tangent+sin(phi)*cross(N,tangent)));
        vec3 ray=reflect(dir,h);
        if(dot(ray,N)<0.02) ray=reflect(dir,N);
        vec3 li=transport(start,ray,fract(xi+0.5),true,actor,emission);
        // Do not normalize dim silhouettes into bright, oily patches.
        // Only water needs an image throughout the dark range. Retain
        // stronger specular detail for bright geometry and particles.
        float energy=max(li.r,max(li.g,li.b));
        float returnGain=pool ? 1.26 : mix(.13,1.04,smoothstep(.025,.29,energy));
        if (skin) {
            // li is linear, the receiver accumulates display deltas.
            // A clear interface over dark chitin returns bright detail
            // even where the underlying game texture is nearly black.
            vec3 image=sqrt(li*weight);
            radiance+=image*(.18+1.18*smoothstep(.025,.19,energy))/(1.+image);
        } else {
            radiance+=weight*returnGain*smoothstep(0.004,0.008,weight)*li/(mix(0.188,0.092,polish)+li);
        }
        // The conventional glossy shoulder maps even a bright flash to
        // the same range as painted walls. Restore the emitter core in
        // proportion to surface finish, preserving hue on overlapping hits.
        float peak=max(emission.r,max(emission.g,emission.b));
        float highlight=min(0.38,max(weight,apertureWeight)*(pool ? 1.6 : 2.35))*smoothstep(0.01,0.11,peak);
        radiance+=highlight*emission/(0.38+peak);
    }
    // Only the intermediate texture uses signed depth. The receiver
    // still lies on the wall even while the reflected actor or beam moves.
    o_col=vec4(radiance,(actor || skin || pool) ? -z : z);
}
