#version 450
#extension GL_GOOGLE_include_directive : require
#include "oled.glsl"
#include "display_color.glsl"
layout(location = 0) in vec2 screen_uv;
vec2 v_uv;
layout(location = 0) out vec4 o_col;
layout(set = 2, binding = 0) uniform sampler2D vram;
layout(set = 2, binding = 1) uniform sampler2D glow_near;
layout(set = 2, binding = 2) uniform sampler2D glow_wide;
layout(set = 2, binding = 3) uniform sampler2D optics;
layout(set = 2, binding = 4) uniform sampler2D weapon_mask;
layout(set = 2, binding = 5) uniform sampler2D reflections;
layout(set = 2, binding = 6) uniform sampler2D atmosphere;
layout(set = 3, binding = 0) uniform DUni {
    vec4 rect;
    float scale; uint rgb24; uint filter_id; uint downsample;
    vec2 output_size; float glow; uint fx;
    vec4 levels; // peak nits, paper white nits, knee, near black multiplier
    vec4 gain;   // manual linear exposure, normalized camera matte
    vec4 warp[32]; // original underwater offsets at four-line intervals
    vec4 water_ray; // page-space ray Y coefficients, signed camera depth
} u;
#include "common.glsl"

// Decode packed RGB24 before filtering. Keep every tap inside the visible
// rectangle so neither a neighboring framebuffer nor padding can bleed in.
vec3 pixel(ivec2 p, ivec2 extent) {
    p = clamp(p, ivec2(0), extent - ivec2(1));
    if (u.rgb24 == 0u)
        return texelFetch(vram, ivec2(u.rect.xy * u.scale) + p, 0).rgb;
    uint bo = uint(u.rect.x)*2u + uint(p.x)*3u;
    uint y = (uint(u.rect.y)+uint(p.y)) & 511u;
    uint lo = vram16(vram, uvec2((bo/2u)&1023u, y), u.scale);
    uint hi = vram16(vram, uvec2((bo/2u+1u)&1023u, y), u.scale);
    uint v = (lo | (hi << 16)) >> ((bo & 1u)*8u);
    return vec3(uvec3(v, v >> 8, v >> 16) & 255u)/255.0;
}

float kernel(float x, uint mode) {
    x = abs(x);
    if (mode == 1u) return max(0.0, 1.0-x);
    if (mode == 2u) {
        if (x < 1.0) return 1.0 + x*x*(1.5*x-2.5);
        return x < 2.0 ? 2.0 + x*(-4.0+x*(2.5-0.5*x)) : 0.0;
    }
    if (x < 0.0001) return 1.0;
    if (x >= 2.0) return 0.0;
    float a = x*3.14159265;
    return sin(a)*sin(a*0.5)*2.0/(a*a);
}

// Consecutive Lanczos-2 taps share a sine and a quadrature pair.
// Evaluate the nearer end first to avoid cancellation at f close to 1.
vec4 taps(float f, uint mode) {
    if (mode == 2u)
        return vec4(kernel(-1.0-f,mode),kernel(-f,mode),kernel(1.0-f,mode),kernel(2.0-f,mode));
    float t = min(f, 1.0-f);
    float a = t*3.14159265;
    vec2 h = vec2(cos(0.5*a),sin(0.5*a));
    vec4 x = vec4(1.0+t,t,1.0-t,2.0-t)*3.14159265;
    vec4 w = (2.0*sin(a))*vec4(-h.x,h.y,h.x,-h.y)/max(x*x,vec4(1e-10));
    if (t < 0.0001) w.y = 1.0;
    return f <= 0.5 ? w : w.wzyx;
}

// Displace only transmitted scene detail, never the surface highlights,
// bank, gun or HUD. The wet mask is tested at both ends of the offset.
vec2 transmitted_uv() {
    vec4 g=textureGather(optics,v_uv,3);
    if (any(lessThan(g,vec4(1.)))) return v_uv;
    vec2 size=vec2(textureSize(optics,0));
    vec2 f=fract(v_uv*size-.5);
    vec4 w=vec4((1.-f.x)*f.y,f.x*f.y,f.x*(1.-f.y),(1.-f.x)*(1.-f.y));
    g-=1.;
    vec2 shift=vec2(dot(mod(g,32.),w),dot(floor(g/32.),w))-15.;
    vec2 p=v_uv+shift*vec2(.31,.515)/size;
    if(any(lessThan(textureGather(optics,p,3),vec4(1.)))) return v_uv;
    if ((u.fx&2u)!=0u) {
        vec2 origin=vec2(mod(u.rect.x,384.),u.rect.y);
        vec2 scale=1./vec2(384,240);
        if(max(textureLod(weapon_mask,(origin+v_uv*u.rect.zw)*scale,0.).r,
               textureLod(weapon_mask,(origin+p*u.rect.zw)*scale,0.).r)>.01) return v_uv;
    }
    return clamp(p,vec2(0),vec2(.99999));
}

void resolve_scene() {
    vec2 size = u.rect.zw*(u.rgb24 != 0u ? 1.0 : u.scale);
    ivec2 extent = ivec2(size);
    vec2 pos = ((u.fx&65536u)!=0u ? transmitted_uv() : v_uv)*size;
    vec2 ratio = size / max(u.output_size, vec2(1));
    bool down = u.downsample != 0u && max(ratio.x, ratio.y) > 1.001;
    uint mode = down ? 3u : u.filter_id;
    if (mode == 0u) {
        o_col = vec4(pixel(ivec2(pos), extent), 1.0);
        return;
    }
    if (down && u.downsample == 1u) {
        ivec2 n = ivec2(clamp(ceil(ratio), vec2(1), vec2(8)));
        vec3 result = vec3(0);
        for (int j=0; j<n.y; j++)
            for (int i=0; i<n.x; i++) {
                vec2 d = ((vec2(i,j)+0.5)/vec2(n)-0.5)*ratio;
                result += pixel(ivec2(floor(pos+d)), extent);
            }
        o_col = vec4(result/float(n.x*n.y), 1.0);
        return;
    }
    // Factored 2D filter. Scale the support for high-resolution sources.
    vec2 width = down ? clamp(ratio, vec2(1), vec2(3)) : vec2(1);
    ivec2 radius = ivec2(ceil(width * (mode == 1u ? 1.0 : 2.0)));
    pos -= 0.5;
    ivec2 base = ivec2(floor(pos));
    vec2 f = fract(pos);
    // Factor the two adjacent positive lobes into one linear tap.
    // The two negative weights stay separate. All 16 source pixels
    // retain their weights, including at a clamped PSX page edge.
    if (!down && mode >= 2u && u.rgb24 == 0u) {
        vec4 x=taps(f.x,mode), y=taps(f.y,mode);
        vec3 wx=vec3(x.x,x.y+x.z,x.w);
        vec3 wy=vec3(y.x,y.y+y.z,y.w);
        vec2 mid=vec2(x.z/wx.y,y.z/wy.y);
        vec2 origin=u.rect.xy*u.scale+0.5;
        vec2 scale=1.0/vec2(textureSize(vram,0));
        vec3 px=(origin.x+clamp(vec3(-1,mid.x,2)+base.x,0.0,size.x-1.0))*scale.x;
        vec3 py=(origin.y+clamp(vec3(-1,mid.y,2)+base.y,0.0,size.y-1.0))*scale.y;
        vec3 s=vec3(0);
        for (int j=0;j<3;j++)
            for (int i=0;i<3;i++)
                s+=textureLod(vram,vec2(px[i],py[j]),0).rgb*(wx[i]*wy[j]);
        float norm=dot(wx,vec3(1))*dot(wy,vec3(1));
        o_col=vec4(clamp(s/max(norm,0.00001),0.0,1.0),1.0);
        return;
    }
    float wx[12];
    for (int x=1-radius.x; x<=radius.x; x++)
        wx[x+5] = kernel((float(x)-f.x)/width.x, mode);
    vec3 sum = vec3(0);
    float total = 0.0;
    for (int y=1-radius.y; y<=radius.y; y++) {
        float wy = kernel((float(y)-f.y)/width.y, mode);
        for (int x=1-radius.x; x<=radius.x; x++) {
            float weight = wx[x+5]*wy;
            sum += pixel(base+ivec2(x,y), extent)*weight;
            total += weight;
        }
    }
    o_col = vec4(clamp(sum/max(total,0.00001),0.0,1.0),1.0);
}

// Source colour has already passed through the material shoulder.
// Blend the lab's linear film response with the original signal to
// retain near-black navigation cues and bright texture gradations.
vec3 grade_scene(vec3 c, vec2 uv) {
    vec3 lin = pow(clamp(c,0.0,1.0), vec3(2.2));
    float luma = dot(lin,vec3(0.2126,0.7152,0.0722));
    float toe = luma / (luma + 0.01 + 0.065*LAB_BLACK);
    float shadow = mix(1.0,0.08 + 1.14*pow(toe,0.72+0.28*LAB_BLACK),LAB_BLACK);
    vec3 tint = vec3(1) + vec3(-0.70,0.05,0.85)*LAB_COOL*max(0.0,1.0-luma*5.2);
    float peak = max(lin.r,max(lin.g,lin.b));
    float sat = peak - min(lin.r,min(lin.g,lin.b));
    vec3 x = lin*shadow*tint;
    x *= LAB_EXPOSURE;
    vec3 curve = x*(2.51*x+0.03)/(x*(2.43*x+0.59)+0.14);
    float gain = max(curve.r,max(curve.g,curve.b))/max(1e-5,max(x.r,max(x.g,x.b)));
    curve = mix(curve,x*gain,0.28*smoothstep(0.05,0.45,sat));
    vec2 p = uv*2.0-1.0;
    float vig = 1.0 - LAB_VIGNETTE*clamp(dot(p*p,vec2(0.55,0.85))-0.22,0.0,1.0);
    vec3 result = pow(max(vec3(0),mix(lin,curve,0.76)*vig),vec3(1.0/2.2));
    // Static, bounded dither. Never raise true black or animate noise.
    float noise = fract(52.982 * fract(dot(gl_FragCoord.xy,vec2(0.06711056,0.00583715)))) - 0.5;
    return result + LAB_GRAIN*noise*smoothstep(0.0,0.014,peak)*(1.0-luma);
}

// PSX codes carry a compact highlight shoulder. Keep the existing OLED
// toe for diffuse detail. The scene-linear path has its own highlight
// branch and receives radiance before any SDR display clipping.
// RGB is scene-linear single scattering and alpha is the extinguished
// fraction of the original path. Exclude weapon coverage after filtering.
vec3 in_air(vec3 radiance,vec2 uv,float visible) {
    vec4 a=textureLod(atmosphere,uv,0.)*visible;
    return radiance*(1.-a.a)+a.rgb;
}

vec3 hdr_scene(vec3 code,vec2 uv) {
    float visible=1.;
    vec3 lighting=vec3(0),reflected=vec3(0);
    if ((u.fx&1u)!=0u) {

        if ((u.fx&2u)!=0u) {
            vec2 xy=vec2(mod(u.rect.x,384.0),u.rect.y)+uv*u.rect.zw;
            visible-=smoothstep(0.0,0.78,texture(weapon_mask,xy/vec2(384,240)).r);
        }
        float peak=max3(code);
        float sat=peak-min(code.r,min(code.g,code.b));
        vec3 glow=.70*texture(glow_near,uv).rgb+.50*texture(glow_wide,uv).rgb;
        float relief=mix(.13,1.,smoothstep(.015,.26,peak));
        lighting=visible*(glow*(1.65*LAB_BLOOM*u.glow)*(1.-.97*smoothstep(.1,.4,sat))
                  +((u.fx&262144u)!=0u ? texture(optics,uv).rgb : vec3(0))*mix(.58,1.,relief));
        if((u.fx&4u)!=0u) reflected=visible*texture(reflections,uv).rgb;
    }
    // Translate deltas authored in display codes into linear light at
    // their receiver. Diffuse fill and reflection do not amplify one
    // another. Limit saturated indirect energy on matt dark surfaces.
    float room=1.-max3(code);
    vec3 base=linear_srgb(code);
    vec3 halo=linear_srgb(max(vec3(0),code+lighting*room))-base;
    // Favour faint returns. Bright panels retain their existing limit.
    float energy=max3(reflected);
    float response=1.10-.14*smoothstep(.08,.30,energy);
    vec3 spec=linear_srgb(code+reflected*(response*room/(room+max(.23,energy))))-base;
    vec3 ambient=sane(base+halo+spec);
    if ((u.fx&524288u)!=0u) ambient=in_air(ambient,uv,visible);
    vec3 low=ambient;
    if((u.fx&8u)!=0u) {
        // The SDR artwork is authored for a dark viewing surround.
        // Decoding very low display codes with the linear sRGB toe
        // gave a visible grey pedestal on OLED. Scale all channels
        // together, retaining both hue and distinct near-black steps.
        vec3 graded=clamp(grade_scene(encode_srgb(ambient),uv),0.,1.);
        low=linear_srgb(graded);
        float p=max3(graded);
        float target=pow(p,2.29)*mix(.61,1.,smoothstep(.025,.46,p));
        low*=target/max(1e-7,max3(low));
    }
    vec3 hot=linear_srgb(unpack_light(code))+halo+max(vec3(0),spec);
    if ((u.fx&524288u)!=0u) hot=in_air(hot,uv,visible);
    // Blend by radiance rather than one saturated channel. Blue and red
    // paint should not trigger white emitter expansion in the shadows.
    float lum=dot(base,vec3(.2126,.7152,.0722));
    float source=smoothstep(.24,.63,lum);
    vec3 scene=mix(low,hot,source);
    scene=sane(scene*u.gain.x);
    scene*=mix(u.levels.w,1.,smoothstep(0.,.035,max3(scene)));
    return roll_peak(scene*u.levels.y,u.levels.x,min(u.levels.y*(.45+u.levels.z),.85*u.levels.x));
}

vec2 underwater_uv(vec2 uv) {
    float line=clamp((u.rect.y+uv.y*u.rect.w)*.25,0.,62.999);
    int i=int(line);
    vec4 a=u.warp[i/2];
    vec2 p=(i&1)==0 ? a.xy : a.zw;
    vec2 q=(i&1)==0 ? a.zw : u.warp[(i+1)/2].xy;
    vec2 shift=mix(p,q,fract(line));
    vec2 border=min(uv,1.-uv);
    float fade=smoothstep(.0,.034,min(border.x,border.y));
    // Only the short column in front of the lens contributes to
    // camera wobble. Dry rays through the sheet keep their own refraction.
    if (u.water_ray.w>0.) {
        vec2 page=vec2(mod(u.rect.x,384.),u.rect.y)+uv*u.rect.zw;
        float rise=dot(u.water_ray.xyz,vec3(page,1.));
        float wet=u.water_ray.w/max(.001,rise);
        fade*=smoothstep(0.,24.,u.water_ray.w)*smoothstep(0.,72.,wet);
    }
    vec2 sample_uv=uv-.68*shift*fade/u.rect.zw;
    if ((u.fx&2u)!=0u) {
        vec2 origin=vec2(mod(u.rect.x,384.),u.rect.y);
        vec2 scale=1./vec2(384,240);
        if(max(textureLod(weapon_mask,(origin+uv*u.rect.zw)*scale,0.).r,
               textureLod(weapon_mask,(origin+sample_uv*u.rect.zw)*scale,0.).r)>.01) return uv;
    }
    return sample_uv;
}

void main() {
    v_uv=(u.fx&131072u)!=0u ? underwater_uv(screen_uv) : screen_uv;
    resolve_scene();
    // Keep the native overlay (including subtitles) outside the aperture.
    // No scene glow, wet floor or highlight reconstruction in the bars.
    if (min(screen_uv.y,1.-screen_uv.y)<u.gain.y) {
        if ((u.fx&64u)!=0u) o_col.rgb=linear_srgb(o_col.rgb)*u.levels.y;
        return;
    }
    if ((u.fx&192u)==192u) {
        vec3 scene=hdr_scene(clamp(o_col.rgb,0.,1.),v_uv);
        if ((u.fx&32u)!=0u) scene*=pow(float((u.fx>>8u)&255u)/255.,2.2);
        o_col=vec4(sane(scene),1.);
        return;
    }
    if ((u.fx & 1u) != 0u) {
        vec3 original = o_col.rgb;
        vec4 lens = (u.fx&262144u)!=0u ? texture(optics, v_uv) : vec4(0);
        // Redistribute the same energy towards the emitter. Keep the wide
        // tail weak in shadows so a bright door preserves the dark corridor.
        vec3 halo = 0.70 * texture(glow_near, v_uv).rgb + 0.50 * texture(glow_wide, v_uv).rgb;
        // Keep the original hue of high-chroma safety paint and beacons.
        vec3 c = o_col.rgb;
        float peak = max(c.r, max(c.g, c.b));
        float sat = peak - min(c.r, min(c.g, c.b));
        float mask = 1.0 - 0.97 * smoothstep(0.10, 0.40, sat);
        // Keep the receiver's high-frequency detail through the contact
        // lighting, including edges of deck gratings and recessed seams.
        float relief = mix(0.13, 1.0, smoothstep(0.015, 0.26, peak));
        vec3 opticsLight = lens.rgb;
        vec3 light = halo * (1.65 * LAB_BLOOM * u.glow);
        // The coverage belongs to the displayed PSX page, including any
        // active-area crop. Mask the composite after filtering.
        float visible = 1.0;
        if ((u.fx & 2u) != 0u) {
            vec2 page = vec2(mod(u.rect.x, 384.0), u.rect.y) + v_uv * u.rect.zw;
            float covered = texture(weapon_mask, page / vec2(384.0, 240.0)).r;
            visible = 1.0 - smoothstep(0.0,0.78,covered);
        }
        // Reflected radiance already includes the material response.
        // Leave headroom without tinting it with the receiver's pigment.
        vec3 reflection = (u.fx & 4u) != 0u ? texture(reflections, v_uv).rgb : vec3(0);
        o_col.rgb += visible * (1.0 - peak) * light * mask;
        // Grade reflected and scattered light together with the source.
        o_col.rgb += visible * (1.0 - peak) * opticsLight * mix(0.58,1.0,relief);
        // A soft shoulder preserves the spacing between bright and dark
        // slats. Multiplying by (1 - peak) directly inverted their pattern
        // in the reflection, which looked like a second set of bands.
        float room = max(0.0, 1.0 - max(o_col.r, max(o_col.g, o_col.b)));
        float energy = max(reflection.r, max(reflection.g, reflection.b));
        o_col.rgb += visible * reflection * (0.96 * room / (room + max(0.23,energy)));
        if ((u.fx&524288u)!=0u)
            o_col.rgb=encode_srgb(min(vec3(1),in_air(linear_srgb(o_col.rgb),v_uv,visible)));
        if ((u.fx & 8u) != 0u) {
            o_col.rgb = grade_scene(o_col.rgb, v_uv);
        }
        if ((u.fx & 16u) != 0u)
            o_col.rgb=mix(original,o_col.rgb,smoothstep(0.27,0.30,min(v_uv.y,1.0-v_uv.y)));
    }
    if ((u.fx&128u)!=0u && (u.gain.x!=1.0 || u.levels.w!=1.0)) {
        vec3 lin=linear_srgb(o_col.rgb)*u.gain.x;
        lin*=mix(u.levels.w,1.0,smoothstep(0.0,0.035,max3(lin)));
        o_col.rgb=encode_srgb(clamp(lin,0.0,1.0));
    }
    // Title, menu, legacy and unlit backgrounds retain their SDR appearance.
    if ((u.fx&64u)!=0u) o_col.rgb=linear_srgb(o_col.rgb)*u.levels.y;
    // Transition opacity only. Colour and contrast are shared with gameplay.
    if ((u.fx&32u)!=0u) o_col.rgb*=float((u.fx>>8u)&255u)/255.;
}
