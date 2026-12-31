#version 450
layout(set=2,binding=0) uniform sampler2D surface;
layout(set=2,binding=1) uniform sampler2D volume;
layout(set=2,binding=2) uniform sampler2D depth_tex;
layout(set=3,binding=0,std140) uniform Resolve { vec4 rect; vec4 cam; } u;
layout(location=0) in vec2 v_uv;
layout(location=0) out vec4 o_col;

void main() {
    o_col=vec4(0);
    vec2 page=u.rect.xy+v_uv*u.rect.zw;
    vec4 hit=textureLod(surface,page/vec2(384,240),0.);
    if (hit.w<=0.) return;
    vec2 size=vec2(textureSize(volume,0));
    vec2 pixel=v_uv*size-.5;
    vec2 f=fract(pixel);
    vec3 eye=vec3((page-u.cam.xy)/u.cam.zw,1.);
    float facing=dot(hit.xyz,eye);
    vec2 slope=hit.xy*u.rect.zw/(size*u.cam.zw);
    slope*=abs(facing)>.0001 ? 1./facing : 0.;
    vec4 sum=vec4(0);
    vec4 nearest=vec4(0);
    float total=0.,best=1.;
    // Compare depths in the receiver plane. A sloping floor is not an edge.
    for (int j=0;j<4;j++) {
        vec2 q=vec2(j&1,j>>1);
        ivec2 cell=ivec2(clamp(floor(pixel)+q,vec2(0),size-1.));
        float z=texelFetch(depth_tex,cell,0).r;
        float err=abs(z*(1.+clamp(dot(slope,q-f),-.16,.16))-hit.w)/hit.w;
        vec2 b=mix(1.-f,f,q);
        float w=b.x*b.y*(1.-smoothstep(.015,.095,err));
        vec4 sample_air=texelFetch(volume,cell,0);
        if (z>0. && err<best) {
            best=err;
            nearest=sample_air*min(1.,hit.w/z);
        }
        sum+=w*sample_air;
        total+=w;
    }
    // Thin surfaces may reject all four taps. Prefer the closest plane,
    // attenuating genuine disocclusions instead of drawing a dark outline.
    nearest*=1.-smoothstep(.20,.85,best);
    o_col=mix(nearest,sum/max(.001,total),smoothstep(.001,.10,total));
}
