#version 450
#extension GL_GOOGLE_include_directive : require
#define RAY_BINDING 3
#include "room_ray.glsl"
layout(location=0) in vec2 v_uv;
layout(location=0) out vec4 o_col;
layout(set = 2, binding = 0) uniform sampler2D surface;
layout(set = 2, binding = 1) uniform sampler2D scene_tex;
layout(set = 2, binding = 2) uniform sampler2D probes;

vec4 lobe(ivec3 cell,int axis,float sign_dir) {
    int face=axis*2+(sign_dir<0.0 ? 1 : 0);
    return texelFetch(probes,ivec2(cell.x*6+face,cell.y+cell.z*9),0);
}

// Interpolate only probes on the receiving side. A wall between a
// probe and the surface attenuates its contribution.
vec3 indirect(vec3 pos,vec3 normal) {
    vec3 cp=(pos-u.grid.xyz)/u.grid.w;
    vec3 dim=vec3(14,8,14);
    vec3 margin=min(cp,dim-cp);
    float fade=smoothstep(0.0,1.0,min(margin.x,min(margin.y,margin.z)));
    if (fade==0.0) return vec3(0);
    vec3 cell=floor(cp), cell_f=fract(cp);
    float total=0;
    vec3 sum=vec3(0);
    for (int i=0;i<8;i++) {
        vec3 off=vec3(i&1,(i>>1)&1,(i>>2)&1);
        ivec3 idx=ivec3(cell+off);
        vec3 delta=(cell_f-off)*u.grid.w;
        vec3 d=abs(delta);
        int k=d.x>d.y ? (d.x>d.z ? 0 : 2) : (d.y>d.z ? 1 : 2);
        float clear_dist=lobe(idx,k,delta[k]).a;
        vec3 w=mix(1.0-cell_f,cell_f,off);
        float weight=w.x*w.y*w.z*(1.0-smoothstep(0.0,18.0,dot(normal,delta)))*
                     (1.0-smoothstep(1.5,32.0,d[k]-clear_dist));
        if (weight<=0.0) continue;
        vec3 e=vec3(0);
        for (int j=0;j<3;++j) e+=normal[j]*normal[j]*lobe(idx,j,normal[j]).rgb;
        total+=weight;
        sum+=e*weight;
    }
    return fade*sum/max(total,0.14);
}
#include "receiver_tap.glsl"

void main() {
    o_col=vec4(0);
    vec2 page=u.rect.xy+v_uv*u.rect.zw;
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
    // A covector transforms by inverse transpose. The three inverse
    // columns carry the independent PSX view scales.
    mat3 m=transpose(mat3(u.world[0].xyz,u.world[1].xyz,u.world[2].xyz));
    vec3 N=normalize(m*(n/vec3(dot(m[0],m[0]),dot(m[1],m[1]),dot(m[2],m[2]))));
    vec4 base=textureLod(scene_tex,uv,0.0);
    float pigment=clamp(base.a*2.0-1.0,0.0,1.0);
    vec3 bounce=vec3(0), spec=vec3(0);
    if (u.options.w>0.0) {
        vec3 irradiance=indirect(pos,N);
        vec3 pedestal=base.rgb+0.065;
        bounce=sqrt(pedestal*pedestal+irradiance*(pigment*.40))-pedestal;
    }
    float coat=smoothstep(.32,.95,finish);
    float nv=clamp(-dot(N,dir),0.0,1.0);
    float fresnel=.026+.135*pow(1.0-nv,5.0);
    // Skip rays whose maximum contribution is below display precision.
    float response=finish<.20 ? .021+.23*pow(1.-nv,5.) : coat*fresnel;
    if (u.options.z>0.0 && response>0.004 && nv>0.012) {
        vec3 ray=reflect(dir,N);
        float t=1650;
        vec3 hit_n;
        vec3 li=cast_room(pos+0.55*N,ray,t,hit_n);
        if (t<1650) {
            if (u.options.w>0.0)
                li+=indirect(pos+ray*t,hit_n)*sqrt(li)*0.45;
            float weight=response*smoothstep(0.004,0.008,response)*(1.0-smoothstep(780.0,1650.0,t));
            spec=weight*li/(.46+li);
        }
    }
    o_col=vec4(bounce+spec,z);
}
