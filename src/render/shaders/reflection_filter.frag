#version 450
#extension GL_GOOGLE_include_directive : require
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_col;
layout(set = 2, binding = 0) uniform sampler2D rays;
layout(set = 2, binding = 1) uniform sampler2D surface;
layout(set = 3, binding = 0, std140) uniform Projection { vec4 rect, cam; } u;
#include "receiver_tap.glsl"

void main() {
    vec4 c=textureLod(rays,v_uv,0.0);
    o_col=vec4(0);
    if(c.w==0.0) return;
    bool resolved=c.w<0.0;
    vec2 px=1.0/vec2(textureSize(rays,0));
    vec2 page=u.rect.xy+v_uv*u.rect.zw;
    vec2 shift;
    vec3 n=receiver_tap(page,u.cam.zw,shift).xyz;
    if(dot(n,n)<0.0001) return;
    float finish=length(n);
    float polish=smoothstep(0.36,0.86,finish);
    n=normalize(n);
    vec3 eye=vec3((page-u.cam.xy)/u.cam.zw,1);
    if(dot(n,eye)>0.0) n=-n;
    vec2 slope=n.xy*(px*u.rect.zw)/(u.cam.zw*min(-0.002,dot(n,eye)));
    // Two faces can have equal depth at a crease. Check normals in
    // the inner ring and require a tight plane fit further out.
    vec3 sum=c.rgb;
    float total=1.0;
    // Keep detail which survived temporal integration. Glossy edges
    // require a narrow support, while diffuse fill remains broader.
    int radius=resolved ? 1 : 2;
    float kernel=resolved ? mix(0.46,1.36,polish) : mix(0.33,0.55,polish);
    for(int y=-radius;y<=radius;y++) for(int x=-radius;x<=radius;x++) {
        int d2=x*x+y*y;
        if(d2==0) continue;
        vec2 d=vec2(x,y);
        vec4 tap=textureLod(rays,v_uv+d*px,0.0);
        float error=abs(tap.w*(1.0+dot(slope,d))-c.w)/abs(c.w);
        float w=exp2(-kernel*float(d2));
        if(d2<=2) {
            vec3 face=receiver_tap(page+d*px*u.rect.zw,u.cam.zw,shift).xyz;
            // Coplanar metal and paint can have identical depth and normal.
            // Preserve large finish changes without amplifying fine albedo noise.
            float magnitude=max(dot(face,face),0.0001);
            float inv=inversesqrt(magnitude);
            float similarity=abs(dot(n,face))*inv;
            w*=1.0-smoothstep(0.13,0.46,abs(magnitude*inv-finish));
            w*=smoothstep(0.78,0.97,similarity)*(1.0-smoothstep(0.003,0.017,error));
        } else {
            w*=1.0-smoothstep(0.0015,0.005,error);
        }
        total+=w;
        sum+=w*tap.rgb;
    }
    o_col=vec4(sum/total,1);
}
