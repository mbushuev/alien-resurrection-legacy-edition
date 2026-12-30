#version 450
#extension GL_GOOGLE_include_directive : require
layout(set=2,binding=0) uniform sampler2D surface;
layout(set=2,binding=1) uniform sampler2D fresh;
layout(set=2,binding=2) uniform sampler2D history_tex;
layout(location=0) in vec2 v_uv;
layout(location=0) out vec4 o_col;
layout(set=3,binding=0,std140) uniform Resolve {
    vec4 world[3];
    vec4 rect, cam, grid, options, reuse;
    vec4 old_view[3];
    vec4 old_rect, old_cam, path;
} u;

// The full resolution primary and direct visibility passes run every
// frame. Secondary paths alternate across a checkerboard. Reconstruct
// missing samples at the new surface before consulting the old image.
#include "receiver_tap.glsl"
#include "history_plane.glsl"

void main() {
    o_col=vec4(0);
    vec2 page=u.rect.xy+v_uv*u.rect.zw;
    vec2 uv=page/vec2(384,240);
    vec2 delta;
    vec4 s=receiver_tap(page,u.cam.zw,delta);
    if(length(s.xyz)<0.1 || s.w<=0.0) return;
    vec3 n=normalize(s.xyz);
    vec3 eye=vec3((page-u.cam.xy)/u.cam.zw,1);
    if(dot(n,eye)>0.0) n=-n;
    float z=s.w*(1.0+clamp(dot(n.xy,delta)/min(-0.002,dot(n,eye)),-0.05,0.05));
    ivec2 pixel=ivec2(gl_FragCoord.xy);
    // Evaluate the same reconstruction kernel on BOTH parities. The
    // old one-versus-four footprint made moving highlights alternate
    // between a sharp point and a cross. Compare against the local
    // plane, so grazing decks are not rejected just for having slope.
    float total=0.0, actor=0.0;
    vec3 current=vec3(0), moment=vec3(0);
    ivec2 size=textureSize(fresh,0);
    vec2 step_eye=u.rect.zw/(vec2(size)*vec2(2,1)*u.cam.zw);
    vec2 slope=n.xy*step_eye/min(-0.002,dot(n,eye));
    // Broaden only the initial reconstruction while history is short.
    float kernel=mix(0.27,0.63,smoothstep(0.90,0.965,u.path.z));
    for(int y=-2;y<=2;y++) {
        int row=pixel.y+y;
        int phase=(row+int(u.path.y))&1;
        if(row<0 || row>=size.y) continue;
        for(int i=-1;i<=1;i++) {
            int col=(pixel.x>>1)+i;
            int x=col*2+phase-pixel.x;
            if(col<0 || col>=size.x || abs(x)>2) continue;
            vec4 tap=texelFetch(fresh,ivec2(col,row),0);
            vec2 d=vec2(x,y);
            float err=abs(abs(tap.w)*(1.0+dot(slope,d))-z)/z;
            float w=exp2(-kernel*dot(d,d))*(1.0-smoothstep(0.005,0.038,err));
            current+=w*tap.rgb;
            moment+=w*tap.rgb*tap.rgb;
            total+=w;
            if(tap.w<0.0) actor+=w;
        }
    }
    current/=max(0.0001,total);
    float moving=smoothstep(0.06,0.43,actor/max(0.0001,total));
    if(u.path.z>0.0) {
        vec4 v=vec4(eye*z,1);
        vec4 x=vec4(dot(u.world[0],v),dot(u.world[1],v),dot(u.world[2],v),1);
        vec3 q=vec3(dot(u.old_view[0],x),dot(u.old_view[1],x),dot(u.old_view[2],x));
        vec2 st=(u.old_cam.xy+u.old_cam.zw*q.xy/max(q.z,1.0)-u.old_rect.xy)/u.old_rect.zw;
        // Static points map exactly to their own pixel. Round-tripping
        // through two quantised matrices would advect the history.
        if (u.grid.w>0.0) { st=v_uv; q.z=z; }
        if(q.z>1.0 && all(greaterThanEqual(st,vec2(0))) && all(lessThanEqual(st,vec2(1)))) {
            vec4 last;
            float match, turn=0.0;
            if(u.grid.w>0.0) {
                last=texelFetch(history_tex,pixel,0);
                match=1.0-smoothstep(0.003,0.025,abs(abs(last.w)-q.z)/q.z);
            } else {
                // A rotation can move the pixel a long way with no change
                // to the world reflection vector. Measure eye translation
                // relative to range separately from displacement on screen.
                mat3 m=transpose(mat3(u.world[0].xyz,u.world[1].xyz,u.world[2].xyz));
                vec3 N=m*(n/vec3(dot(m[0],m[0]),dot(m[1],m[1]),dot(m[2],m[2])));
                vec3 axis=vec3(0,0,u.options.y);
                vec3 ray=m*(v.xyz-axis);
                vec3 shift=q-axis-vec3(dot(u.old_view[0].xyz,ray),
                    dot(u.old_view[1].xyz,ray),dot(u.old_view[2].xyz,ray));
                float motion=length(st-v_uv);
                turn=max(smoothstep(0.048,0.15,motion),
                         smoothstep(0.002,0.055,length(shift)/max(1.0,length(q-axis))));
                // Filter only matching depths. The sign stores actor state,
                // so hardware linear sampling of depth can cancel to zero.
                vec2 scale=vec2(textureSize(history_tex,0));
                vec2 at=st*scale-0.5;
                vec2 f=fract(at);
                vec2 grad=old_slope(N,q)*u.old_rect.zw/scale;
                last=vec4(0);
                float support=0.0;
                for(int k=0;k<4;k++) {
                    ivec2 d=ivec2(k&1,k>>1);
                    ivec2 p=clamp(ivec2(floor(at))+d,ivec2(0),ivec2(scale)-1);
                    vec4 tap=texelFetch(history_tex,p,0);
                    vec2 w=mix(1.0-f,f,vec2(d));
                    float err=abs(abs(tap.w)*(1.0+dot(grad,vec2(p)-at))-q.z)/q.z;
                    float a=w.x*w.y*(1.0-smoothstep(0.003,0.021,err));
                    last+=a*vec4(tap.rgb,sign(tap.w));
                    support+=a;
                }
                last/=max(0.0001,support);
                match=smoothstep(0.10,0.84,support);
            }
            // Reject coherent disocclusion, not a lone hot sample.
            // A noisy neighbourhood tolerates wider radiance history.
            vec3 sigma=sqrt(max(vec3(0),moment/max(total,0.0001)-current*current));
            vec3 radius=mix(2.5,1.45,turn)*sigma+mix(0.028,0.012,turn);
            vec3 clipped=clamp(last.rgb,current-radius,current+radius);
            float change=smoothstep(0.022,0.10,length(last.rgb-clipped));
            // Quiet surfaces integrate for longer. A coherent lighting
            // change must not wait for a long history to decay.
            float still=smoothstep(12.0,48.0,u.reuse.z);
            float agreement=1.0-smoothstep(0.005,0.036,length(last.rgb-clipped));
            float blend=min(u.path.z,mix(0.977,0.40,turn));
            if(u.grid.w==0.0) blend=min(blend,0.94);
            // Once settled, suppress sub-code oscillations within the
            // estimated envelope. Moving silhouettes override this below.
            blend=mix(blend,0.9985,still*agreement);
            if(u.reuse.w>0.0) blend=min(blend,0.84);
            // A ripple changes the reflected direction even at rest.
            if(dot(s.xyz,s.xyz)>1.56) blend=min(blend,.53);
            // Depth alone cannot detect an enemy entering or leaving a
            // mirror. Shorten history locally, never for the whole wall.
            float previous=last.w<0.0 ? 1.0 : 0.0;
            blend=min(blend,1.0-0.60*abs(moving-previous)-0.25*min(moving,previous));
            vec3 prior=mix(last.rgb,clipped,max(change,turn));
            current=mix(current,prior,(total>0.0 ? blend : 0.7)*match);
        }
    }
    o_col=vec4(current,moving>=0.5 ? -z : z);
}
