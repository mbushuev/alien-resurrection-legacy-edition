#version 450
#extension GL_GOOGLE_include_directive : require
#include "display_color.glsl"
layout(location=0) in vec2 v_uv;
layout(location=0) out vec4 o_col;
layout(set=2,binding=0) uniform sampler2D scene;
layout(set=2,binding=1) uniform sampler2D ui;
layout(set=3,binding=0) uniform Output {
    vec4 levels;  // peak, paper, interface and linear unit in nits
    uvec4 flags;  // output, premultiplied overlay, calibration, SDR scene
    vec4 trim;    // black gain, manual exposure, highlight knee
} u;

// Black surround. Each row is bounded to avoid a full-field peak flash.
vec3 chart(vec2 screen) {
    vec2 p=(screen-vec2(.10,.12))/vec2(.8,.76);
    if(any(lessThan(p,vec2(0))) || any(greaterThanEqual(p,vec2(1))))return vec3(0);
    float x=p.x;
    int row=int(p.y*7.0);
    if(fract(p.y*7.0)>.65)return vec3(0);
    float peak=u.levels.x, white=u.levels.y, steps=floor(x*10.0);
    if(row==0)return vec3(steps==0.?0.:exp2(steps-1.0)*.005)*u.trim.x;
    if(row==1)return vec3(white*pow(x,3.0));
    if(row==2)return vec3(x<.25?white*.18:x<.5?white:x<.75?u.levels.z:0.);
    if(row==3) {
        // Keep an absolute reference above a scene-referred response strip.
        if(fract(p.y*7.0)<.28)return vec3(mix(white,peak,x));
        return roll_peak(vec3(white*u.trim.y*exp2(9.*x-4.)),peak,
                         min(white*(.45+u.trim.z),.85*peak));
    }
    if(row==4)return vec3(peak*min(1.0,0.60+steps*.05));
    vec3 primary=x<1./3.?vec3(1,0,0):x<2./3.?vec3(0,1,0):vec3(0,0,1);
    return primary*(row==5 ? peak*fract(3.*x) : .025*white*pow(fract(3.*x),2.0));
}

void main() {
    vec3 c=texture(scene,v_uv).rgb;
    if (u.flags.w!=0u) c=linear_srgb(c)*u.levels.y;
    if (u.flags.z!=0u) c=chart(v_uv);
    if (u.flags.y!=0u) {
        vec4 label=texture(ui,v_uv);
        // Glyph atlases and ImGui store premultiplied display codes.
        vec3 ink=linear_srgb(label.rgb/max(label.a,1e-5));
        c=mix(c,ink*u.levels.z,label.a);
    }
    c=clamp(sane(c),vec3(0),vec3(u.levels.x));
    if (u.flags.x==3u) c=pq2020(c);
    else if(u.flags.x==2u) c/=u.levels.w;
    else if(u.flags.x==1u) {
        vec3 preview=c/u.levels.y;
        // Show a compressed proof of the bright rows on SDR monitors.
        // Keep near-black, grey and paper samples at their relative values.
        bool reference=u.flags.z!=0u && v_uv.y<.12+.76*3./7.;
        c=encode_srgb(reference ? min(vec3(1),preview) : roll_peak(preview,1.0,0.65));
    } // mode 0 writes diagnostic linear nits
    o_col=vec4(c,1.0);
}
