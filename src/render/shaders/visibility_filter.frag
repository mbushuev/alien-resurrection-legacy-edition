#version 450
layout(set=2,binding=0) uniform sampler2D visibility;
layout(location=0) in vec2 v_uv;
layout(location=0) out vec4 o_col;

// Filter the soft terms before the high resolution lighting pass.
// Never feed the filtered image back into history, or repeated frames
// would progressively widen silhouettes. Room bit masks stay exact.
vec4 decode(ivec2 pixel) {
    vec4 r=texelFetch(visibility,pixel,0);
    uint age=uint(r.z);
    vec2 n=max(vec2(1),vec2(age&15u,age>>4u));
    vec2 visibility2=1.0-vec2(bitCount(uvec2(r.xy)))*vec2(1.0,0.54)/n;
    return vec4(visibility2,n.x,r.w);
}

void main() {
    ivec2 size=textureSize(visibility,0);
    ivec2 p=ivec2(gl_FragCoord.xy);
    vec4 c=decode(p);
    o_col=c;
    if(c.w<=0.0) return;
    vec2 total=vec2(1.0);
    vec2 sum=c.xy;
    for(int y=-2;y<=2;y++) for(int x=-2;x<=2;x++) {
        if(x==0 && y==0) continue;
        vec4 tap=decode(clamp(p+ivec2(x,y),ivec2(0),size-1));
        float d=float(x*x+y*y);
        float valid=1.0-smoothstep(0.006,0.032,abs(tap.w-c.w)/c.w);
        vec2 w=valid*exp2(-d*vec2(0.64,0.34));
        // Preserve the umbra. A moving receiver has less history and
        // needs a wider estimate than a settled surface.
        w.x*=1.0-0.85*smoothstep(0.48,0.94,abs(c.x-tap.x))*smoothstep(1.0,8.0,c.z);
        total+=w;
        sum+=tap.xy*w;
    }
    o_col.xy=sum/total;
}
