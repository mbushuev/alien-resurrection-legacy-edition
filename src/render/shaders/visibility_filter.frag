#version 450
#ifdef VULKAN_VISIBILITY_FAST
#extension GL_EXT_control_flow_attributes : require
#define FILTER_LOOP [[unroll]]
#else
#define FILTER_LOOP
#endif
#extension GL_GOOGLE_include_directive : require
layout(set=2,binding=0) uniform sampler2D visibility;
layout(set=2,binding=1) uniform sampler2D surface;
layout(set=2,binding=2) uniform sampler2D previous;
layout(set=3,binding=0,std140) uniform Projection {
    vec4 world[3];
    vec4 rect, cam, grid, options, reuse;
    vec4 old_view[3];
    vec4 old_rect, old_cam, path;
} u;
layout(location=0) in vec2 v_uv;
layout(location=0) out vec4 o_col;
#include "receiver_tap.glsl"

// Filter only on this receiver. The source stores a quantised world
// normal above the three history bytes, so each neighbour costs one read.
vec4 decode(vec4 r) {
    uint age=uint(r.z)&255u;
    vec2 n=max(vec2(1),vec2(age&15u,age>>4u));
    vec2 vis=1.0-vec2(bitCount(uvec2(r.xy)&255u))*vec2(1.0,0.54)/n;
    return vec4(vis,n.x,abs(r.w));
}

void main() {
    ivec2 size=textureSize(visibility,0);
    ivec2 p=ivec2(gl_FragCoord.xy);
    vec4 raw=texelFetch(visibility,p,0);
    vec4 c=decode(raw);
    o_col=vec4(1,1,0,0);
    if(c.w<=0.0) return;
    vec2 shift;
    vec2 page=v_uv*vec2(384,240);
    vec3 n=receiver_tap(page,u.cam.zw,shift).xyz;
    if(dot(n,n)<0.0001) return;
    n=normalize(n);
    vec3 eye=vec3((page-u.cam.xy)/u.cam.zw,1);
    if(dot(n,eye)>0.0) n=-n;
    // Predict inverse depth at the tap from the real face plane.
    // Neighbours on a ramp need not have similar camera depths.
    vec2 slope=n.xy*vec2(384,240)/(vec2(size)*u.cam.zw*min(-0.002,dot(n,eye)));
    vec3 key=floor(raw.xyz/256.0);
    float edge=0.0;
    vec2 total=vec2(1.0);
    vec2 sum=c.xy;
    vec2 lo=c.xy, hi=c.xy;
    // A settled, fully lit or dark disk has a hard contact edge.
    // Transitional visibility is a penumbra and retains full support.
    bool moving=u.path.x>0.0 && u.path.z>0.0 && u.grid.w==0.0;
    vec2 disk=vec2(c.x,1.0);
    float agreement=0.0;
    // Signed depth encodes subpixel blocker separation without losing
    // any depth precision or using an additional render target.
    bool contacts=u.grid.z>0.0;
    bool closeBlocker=contacts && raw.w<0.0;
    float nearWeight=closeBlocker ? 1.0 : 0.0;
    float nearCore=nearWeight;
    float contact=contacts ? smoothstep(3.0,8.0,c.z)*abs(2.0*c.x-1.0) : 0.0;
    FILTER_LOOP for(int y=-3;y<=3;y++) FILTER_LOOP for(int x=-3;x<=3;x++) {
        int d=x*x+y*y;
        if(d==0 || d>10) continue;
        vec4 v=texelFetch(visibility,clamp(p+ivec2(x,y),ivec2(0),size-1),0);
        vec3 delta=floor(v.xyz/256.0)-key;
        float err=abs(abs(v.w)*(1.0+dot(slope,vec2(x,y)))-c.w)/c.w;
        float valid=(1.0-smoothstep(0.002,0.012,err))*(1.0-smoothstep(2.0,7.0,dot(delta,delta)));
        if(d<=2 && valid<0.7) edge=1.0;
        vec4 tap=decode(v);
        vec2 w=valid*exp2(-float(d)*vec2(0.51,0.076));
        // The extra ring gathers AO on the same plane. It cannot
        // spread a hard contact or a depth boundary into the beam.
        if (d>5) w.x=0.0;
        // An isolated binary sample does not establish a contact edge.
        // Count agreement on this plane before trusting a hard centre.
        if (contacts) {
            disk+=vec2(tap.x,1.0)*w.y;
            if(v.w<0.0) {
                nearWeight+=w.y;
                if(d<=2) nearCore+=w.x;
            }
            agreement+=w.x*(1.0-smoothstep(0.06,0.36,abs(c.x-tap.x)));
        }
        w.x*=1.0-0.85*smoothstep(0.48,0.94,abs(c.x-tap.x))*smoothstep(1.0,8.0,c.z);
        if (contacts) w.x*=1.0-0.74*contact*smoothstep(0.06,0.46,abs(c.x-tap.x));
        if (d<=2 && valid>0.7) {
            lo=min(lo,tap.xy);
            hi=max(hi,tap.xy);
        }
        total+=w;
        sum+=tap.xy*w;
    }
    // Reserve zero for the fast bilinear path. Only discontinuities
    // need a second, face-aware gather at full raster resolution.
    float code=1.0+dot(round(n*3.0)+3.0,vec3(1,8,64));
    vec2 result=sum/total;
    // The binary FIFO is exact at rest. In motion a nearest-texel
    // history jumps between different disk patterns. Stabilise only
    // matching surfaces, using the previous spatially integrated result.
    if (moving) {
        if (contacts) {
            float hard=smoothstep(1.75,4.50,agreement)*smoothstep(0.35,0.93,abs(2.0*c.x-1.0));
            // A hit on a close blocker stays sharp. On the lit side of a
            // narrow silhouette, keep some of that kernel while its same-plane
            // neighbours still see the blocker. This avoids jumping straight
            // to the wide disk when the last ray clears a rung.
            float nearSupport=smoothstep(0.025,0.26,nearWeight/disk.y);
            // One changing ray used to flip the support of the whole
            // kernel. Require agreement on the receiver's plane. Keep
            // the narrow filter across both sides of a stable contact.
            float core=smoothstep(0.0,1.42,nearCore);
            float contactWeight=mix(0.74*nearSupport,1.0,core);
            result.x=mix(disk.x/disk.y,result.x,max(contactWeight,hard));
        }
        vec4 v=vec4(eye*c.w,1);
        vec4 world=vec4(dot(u.world[0],v),dot(u.world[1],v),dot(u.world[2],v),1);
        vec3 q=vec3(dot(u.old_view[0],world),dot(u.old_view[1],world),dot(u.old_view[2],world));
        vec2 st=(u.old_cam.xy+u.old_cam.zw*q.xy/max(q.z,1.0))/vec2(384,240);
        if(q.z>1.0 && all(greaterThanEqual(st,vec2(0))) && all(lessThan(st,vec2(1)))) {
            vec4 last=textureLod(previous,st,0);
            float confidence=1.0-smoothstep(0.002,0.013,abs(last.w-q.z)/q.z);
            // One silhouette texel used to throw away the entire bilinear
            // footprint. Reconstruct the receiver in the old camera and
            // keep only the old taps on this side of the discontinuity.
            if(last.z>0.0) {
                mat3 m=transpose(mat3(u.world[0].xyz,u.world[1].xyz,u.world[2].xyz));
                vec3 normal=m*(n/vec3(dot(m[0],m[0]),dot(m[1],m[1]),dot(m[2],m[2])));
                vec3 old;
                for(int j=0;j<3;j++) {
                    vec3 row=u.old_view[j].xyz;
                    old[j]=dot(row,normal)/max(1e-8,dot(row,row));
                }
                old=normalize(old);
                vec2 scale=vec2(size);
                vec2 at=st*scale-0.5;
                vec2 f=fract(at);
                vec2 grad=old.xy*vec2(384,240)*q.z/(u.old_cam.zw*scale*min(-0.002,dot(q,old)));
                vec2 accum=vec2(0);
                float support=0.0;
                for(int i=0;i<4;i++) {
                    ivec2 ij=ivec2(i&1,i>>1);
                    ivec2 pos=clamp(ivec2(floor(at))+ij,ivec2(0),size-1);
                    vec4 tap=texelFetch(previous,pos,0);
                    vec2 kernel=mix(1.0-f,f,vec2(ij));
                    float err=abs(tap.w*(1.0+dot(grad,vec2(pos)-at))-q.z)/q.z;
                    float w=kernel.x*kernel.y*(1.0-smoothstep(0.002,0.013,err));
                    if(tap.z>0.0) {
                        uint word=uint(tap.z)-1u;
                        vec3 face=vec3(word&7u,(word>>3u)&7u,word>>6u)-3.0;
                        w*=smoothstep(0.82,0.96,dot(old,normalize(face)));
                    }
                    accum+=tap.xy*w;
                    support+=w;
                }
                last.xy=accum/max(0.0001,support);
                confidence=smoothstep(0.10,0.74,support);
            }
            // Clip to the new plane before reusing a moving penumbra.
            vec2 diff=abs(last.xy-result);
            // A fast sweep brings in newly exposed texels at the edge.
            // Avoid carrying their first noisy estimate across the image.
            float pan=smoothstep(0.011,0.021,length(st-v_uv));
            // Forward walking has large optical flow even on an already
            // converged surface. Use the camera's forward displacement
            // to distinguish that expansion from a lateral sweep.
            float travel=abs(dot(u.old_view[2],vec4(u.world[0].w,u.world[1].w,u.world[2].w,1)));
            float advance=smoothstep(8.0,48.0,travel);
            float history=mix(mix(0.998,0.76,pan),0.995,advance);
            float motion=smoothstep(0.6,4.3,u.old_rect.w);
            // Reuse a matching penumbra even when the light moves.
            // A real change in beam visibility still responds immediately
            // to the current disk, with no expansion of its clip bounds.
            float stable=1.0-smoothstep(0.03,0.18,diff.x);
            vec2 keep=vec2(mix(0.96,0.20+0.49*stable,motion)*u.path.w,history)*
                (1.0-smoothstep(vec2(0.25,0.18),vec2(0.50,0.36),diff));
            // Single-bit neighbours understate the variance on bright
            // surfaces. Allow sub-sample AO differences to converge,
            // but never broaden the interval of the moving beam.
            float margin=0.54/4.0;
            vec2 eps=vec2(0.0,margin);
            result=mix(result,clamp(last.xy,lo-eps,hi+eps),confidence*keep);
        }
    } else if (u.path.x>0.0 && u.grid.w>0.0 && u.grid.w<8.0) {
        // A stopped camera has exact texel correspondence. Bridge the
        // change from moving pairs to the stationary disk, without
        // retaining an obsolete receiver or a switched-off flashlight.
        vec4 last=texelFetch(previous,p,0);
        float valid=1.0-smoothstep(0.001,0.006,abs(last.w-c.w)/c.w);
        if (last.z>0.0 && last.z!=code) valid=0.0;
        vec2 keep=1.0-smoothstep(vec2(0.09,0.04),vec2(0.28,0.16),abs(result-last.xy));
        keep.x*=u.path.w*(1.0-smoothstep(0.1,1.0,u.old_rect.w));
        float fade=1.0-smoothstep(3.0,8.0,u.grid.w);
        result=mix(result,clamp(last.xy,lo-vec2(0,0.06),hi+vec2(0,0.06)),0.85*valid*fade*keep);
    }
    o_col=vec4(result,edge*code,c.w);
}
