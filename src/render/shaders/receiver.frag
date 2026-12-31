#version 450
#extension GL_GOOGLE_include_directive : require
layout(set = 2, binding = 0) uniform sampler2D source_tex;
layout(set = 2, binding = 1) uniform sampler2D material_map;
layout(location = 2) in vec3 v_normal;
layout(location = 3) in float v_depth;
layout(location = 4) noperspective in vec3 v_color;
layout(location = 5) flat in float v_zone;
layout(location = 0) out vec4 o_col;
layout(location = 1) out vec4 o_scene;
#include "shadow_surface.glsl"
#include "skin.glsl"

void main() {
    // Also retain the guest's vertex-lit surface behind the gun. This
    // avoids a second full multisample resolve of the entire VRAM atlas.
    if ((v_info.x&1024u)!=0u) {
        // The STP portion is the water film. Mark it outside the
        // [0,1] finish range, leaving the normal and depth undistorted.
        if ((v_info.x & (128u<<16))!=0u) {
            vec4 b=vec4((v_info.wwww >> uvec4(0,8,16,24))&255u);
            vec2 uv=(v_uv-b.xy)/(b.zw-b.xy+1.);
            ivec2 size=textureSize(source_tex,0);
            if (texelFetch(source_tex,clamp(ivec2(uv*size),ivec2(0),size-1),0).a<=.75) discard;
        } else if ((world_texel(source_tex,v_uv,v_info,u.scale)&0x8000u)==0u) discard;
        o_col=vec4(v_normal*1.5,v_depth);
        o_scene=vec4(0,0,0,.5);
        return;
    }
    vec3 base = shadow_surface();
    float finish_scale=1.0;
    uint flags = v_info.x >> 16;
    vec3 shade = (flags & 2u) != 0u ? vec3(1.0) : v_color * (255.0 / 128.0);
    o_scene = vec4((flags & 1u) != 0u ? base * shade : v_color, 1.0);
    // Estimate a panel finish from a wider footprint than the alpha
    // test. Single dark texels in a metal grating must not switch a
    // crossing ray on/off when the camera moves by a subpixel.
    if ((flags & 128u) != 0u) {
        vec4 bounds = vec4((v_info.wwww >> uvec4(0u, 8u, 16u, 24u)) & 255u);
        vec2 uv = (v_uv - bounds.xy) / (bounds.zw - bounds.xy + 1.0);
        // Filter pigment separately from the visible colour. The old
        // fixed mip was still a single source texel with MMPX 4x.
        // Leave the actual albedo and cutout untouched above.
        vec2 scale = vec2(textureSize(source_tex,0)) / (bounds.zw - bounds.xy + 1.0);
        float lod = log2(max(1.0, max(scale.x,scale.y)));
        vec4 material = mix(textureLod(source_tex,uv,lod+1.25),
                            textureLod(source_tex,uv,lod+2.55),0.68);
        base = material.rgb / max(material.a, 0.001);
        if ((flags & 512u)!=0u) {
            // Integrate small normal deviations into the GGX cone on
            // this footprint. Do not bend the plane used by visibility.
            vec4 m=textureLod(material_map,uv,1.0);
            vec2 slope=(m.rg*255.0-128.0)/128.0;
            finish_scale=m.a*m.a*mix(0.87,1.0,m.b)/(1.0+0.32*dot(slope,slope));
        }
    }
    // Keep a low-frequency reflectance estimate separate from the
    // vertex-lit RGB. A dark patch of steel can be lit by a new lamp
    // without treating the existing shadow as black paint. Zero alpha
    // remains reserved for missing geometry.
    float pigment = dot(base,vec3(0.26,0.61,0.13));
    o_scene.a = 0.5 + 0.5*pigment;
    float high = max(base.r, max(base.g, base.b));
    float low = min(base.r, min(base.g, base.b));
    float neutral = 1.0 - smoothstep(0.08, 0.32, high-low);
    float metal = mix(0.065, 1.0, smoothstep(0.0, 0.42, low)) * neutral;
    if ((flags & 3u) != 1u) metal = 0.0;
    // Use the gap between decals (.0625) and dry paint (.25).
    // Keep actual depth for the origin of the glossy ray.
    uint tissue=v_info.x&TISSUE_MASK;
    if (tissue!=0u && dot(v_normal,v_normal)>1e-6) {
        float gloss=skin_gloss(tissue,smoothstep(.065,.39,pigment));
        if (tissue==RIDGED_SHELL) gloss*=shell_gloss(v_zone);
        o_col=vec4(skin_finish(gloss)*normalize(v_normal),v_depth);
        return;
    }
    // Keep the receiver plane on thin painted strips for direct shadows.
    // The short vector stays below the indirect and glossy cutoff.
    bool marking = (flags & (1024u | 2048u)) != 0u;
    o_col = vec4(v_normal * (marking ? 0.0625 : 0.25 + 0.75 * metal * finish_scale), v_depth);
}
