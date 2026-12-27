#version 450
#extension GL_GOOGLE_include_directive : require
#define SECTION_PATH
#define RAY_BINDING 3
layout(set=2,binding=0) uniform sampler2D surface;
layout(set=2,binding=1) uniform sampler2D scene_tex;
layout(set=2,binding=2) uniform sampler2D history_tex;
#include "room_ray.glsl"
layout(location=0) in vec2 v_uv;
layout(location=0) out vec4 o_col;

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
vec3 direct_sample(vec3 x,vec3 n,float r) {
    vec3 incoming=vec3(0), toward=vec3(0);
    float total=0.0, distance_to_light=0.0;
    for (int i=0;i<int(u.reuse.x);i++) {
        Emitter l=u.source[i];
        vec3 delta=l.pos.xyz-x;
        bool beam=l.axis.w>0.0;
        if (l.axis.w<0.0)
            delta+=l.axis.xyz*clamp(-dot(l.axis.xyz,delta)/max(0.001,dot(l.axis.xyz,l.axis.xyz)),0.0,1.0);
        float d2=dot(delta,delta);
        if (d2<2.0 || d2>=l.pos.w*l.pos.w || dot(delta,n)<=0.0) continue;
        float d=sqrt(d2);
        vec3 wi=delta/d;
        float f=d2/(l.pos.w*l.pos.w);
        float gain=dot(n,wi)*(1.0-f)*(1.0-f)/(1.0+2.4*f);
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
    vec3 ignore_n,ignore_c;
    section_hit(x,toward,limit,ignore_n,ignore_c);
    return limit<distance_to_light-1.0 ? vec3(0) : incoming*min(total,1.6);
}

// The guest's baked vertex irradiance and luminous textures provide
// outgoing radiance along the path. Light transport is in approximate
// linear RGB. Always intersect the section, even for an off-camera ray.
vec3 transport(vec3 org, vec3 dir, vec2 xi, bool glossy) {
    vec3 energy=vec3(0), throughput=vec3(1);
    for (int bounce=0;bounce<3;bounce++) {
        bool from_map=true;
        float t=abs(u.path.w);
        vec3 n, pigment;
        vec3 incoming=section_hit(org,dir,t,n,pigment);
        // Composite closer dynamic meshes from the current display page.
        // Leave nearly coincident section geometry on the stable index.
        if (bounce==0 && glossy && u.options.x>0.0 && t>1.5) {
            float limit=t-1.0;
            vec3 ln, lc;
            vec3 local=local_hit(org,dir,limit,ln,lc);
            if (limit<t-1.0) {
                from_map=false;
                t=limit;
                n=ln;
                pigment=lc;
                incoming=local;
            }
        }
        if (t>=abs(u.path.w)) break;
        // Test control: suppress only first static MAP mirror hits behind the eye.
        if (u.path.w<0 && from_map && glossy && bounce==0) {
            vec3 forward=world_vec(vec3(0,0,1));
            if (dot(org+dir*t-pivot()-forward*u.options.y,forward)<0.0) break;
        }
        // A visible light surface can appear in the glossy image. Clamp
        // isolated bright diffuse hits to keep low sample counts usable.
        if (bounce==0 && u.reuse.x>0.0) {
            vec3 x=org+dir*t+n*0.65;
            incoming+=pigment*pigment*direct_sample(x,n,fract(xi.x*3.0+xi.y*7.0))*0.72;
        }
        float fog=1.0/(1.0+t*t*(1.0/11000000.0));
        energy+=throughput*fog*min(incoming,vec3(glossy && bounce==0 ? 1.6 : 0.19));
        throughput*=fog*min(pigment*pigment*0.68,vec3(0.65));
        if (bounce==2 || u.options.w<=0.0 || max(throughput.x,max(throughput.y,throughput.z))<0.008) break;
        org+=dir*t+0.65*n;
        xi=fract(xi.yx*vec2(1.324718,1.754878)+vec2(0.56984,0.325));
        dir=hemisphere(n,xi);
    }
    return energy;
}

vec3 accumulate(vec3 pos,vec3 current) {
    if (u.path.z<=0.0) return current;
    vec4 world_pos=vec4(pos,1);
    vec3 q=vec3(dot(u.old_view[0],world_pos),dot(u.old_view[1],world_pos),
                dot(u.old_view[2],world_pos));
    if (q.z<1.0) return current;
    vec2 uv=(u.old_cam.xy+u.old_cam.zw*q.xy/q.z-u.old_rect.xy)/u.old_rect.zw;
    if (any(lessThan(uv,vec2(0))) || any(greaterThan(uv,vec2(1)))) return current;
    vec4 last=textureLod(history_tex,uv,0.0);
    float valid=1.0-smoothstep(0.003,0.025,abs(last.w-q.z)/q.z);
    float motion=length(uv-v_uv);
    // Do not drag a mirror highlight across a moving camera. Reprojection
    // tracks the receiver, not the reflected point beyond it.
    float weight=min(u.path.z,mix(0.94,0.34,smoothstep(0.0004,0.028,motion)));
    float diff=length(last.rgb-current);
    weight*=1.0-0.8*smoothstep(0.09,0.21,diff);
    return mix(current,last.rgb,weight*valid);
}

void main() {
    o_col=vec4(0);
    // Primary visibility comes from the original raster, including
    // animated meshes, masks, the wide view and PSX texture coordinates.
    vec2 page=u.rect.xy+v_uv*u.rect.zw;
    vec2 uv=page/vec2(384,240);
    vec4 s=textureLod(surface,uv,0.0);
    float finish=length(s.xyz);
    if (finish<0.1 || s.w<=0.0) return;
    vec3 eye=vec3((page-u.cam.xy)/u.cam.zw,1);
    vec3 n=s.xyz/finish;
    if (dot(n,eye)>0.0) n=-n;
    vec2 correction=(0.5-fract(uv*vec2(textureSize(surface,0))))/(2.0*u.cam.zw);
    float z=s.w*(1.0+clamp(dot(n.xy,correction)/min(-0.002,dot(n,eye)),-0.05,0.05));
    vec3 pos=pivot()+world_vec(eye*z);
    vec3 dir=normalize(world_vec(eye*z-vec3(0,0,u.options.y)));
    mat3 m=transpose(mat3(u.world[0].xyz,u.world[1].xyz,u.world[2].xyz));
    vec3 N=normalize(m*(n/vec3(dot(m[0],m[0]),dot(m[1],m[1]),dot(m[2],m[2]))));
    vec3 start=pos+0.85*N;
    float nv=clamp(-dot(N,dir),0.0,1.0);
    float seed=fract(52.982 * fract(dot(gl_FragCoord.xy,vec2(0.06711056,0.00583715))));
    vec2 xi=fract(vec2(seed,seed*17.0)+u.path.y*vec2(0.75487766,0.56984029));
    vec4 base=textureLod(scene_tex,uv,0.0);
    float pigment=clamp(base.a*2.0-1.0,0.0,1.0);
    vec3 radiance=vec3(0);
    if (u.options.w>0 && pigment>0.015) {
        vec3 li=transport(start,hemisphere(N,xi),xi,false);
        vec3 low=base.rgb+0.095;
        radiance=sqrt(low*low+li*pigment*0.78)-low;
    }
    float coat=smoothstep(0.26,0.86,finish);
    // A rough painted panel reflects a much wider cone than clean
    // metal. Reduce the coherent image on the former, especially
    // across shallow bevels. Leave the broad diffuse path intact.
    float polish=coat*coat;
    float weight=coat*(mix(0.048,0.145,polish)+0.65*pow(1.0-nv,5.0));
    if (u.options.z>0 && weight>0.004 && nv>0.012) {
        vec3 ray=reflect(dir,N);
        vec3 li=transport(start,ray,fract(xi+0.5),true);
        radiance+=weight*smoothstep(0.004,0.008,weight)*li/(mix(0.235,0.12,polish)+li);
    }
    o_col=vec4(accumulate(pos,radiance),z);
}
