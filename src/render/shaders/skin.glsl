// Material codes use bits 9, 11 and 12. Preserve water (bit 10),
// TPAGE and the cached alpha / panel classification in the same word.
// Match the semantic tags in reborn_scene.h.
const uint TISSUE_MASK=0x1a00u;
const uint RIDGED_SHELL=0x0200u, MEMBRANE=0x0800u, FLEXIBLE_SHELL=0x0a00u, SOFT_LARVAL=0x1000u;
const uint HEAVY_SHELL=0x1200u, PALE_TISSUE=0x1800u, SOFT_TISSUE=0x1a00u;

// Gloss of the outer fluid, independent of direct light and exposure.
// Less coherent images on soft tissue. Egg lips and raised tendons
// retain more fluid than the surrounding dry membrane.
float skin_gloss(uint tissue,float ridge) {
    if (tissue==MEMBRANE) return mix(.66,1.04,ridge);
    if (tissue==FLEXIBLE_SHELL) return mix(.87,1.12,ridge);
    if (tissue==SOFT_LARVAL) return 1.11;
    if (tissue==HEAVY_SHELL) return 1.08;
    if (tissue==PALE_TISSUE) return mix(.78,.52,ridge);
    if (tissue==SOFT_TISSUE) return mix(.72,.60,ridge);
    return 1.;
}

// Surface groups from shell_zone. Smooth domes and polished
// talons return a sharper image than ribs and articulated tail plates.
float shell_gloss(float zone) {
    int k=int(zone+.5);
    return k>=5 ? 1.085 : k==3 ? 1.12 : k==4 ? .90 : k==2 ? .97 : 1.;
}

// Store gloss in the existing organic interval (.10,.20) of the
// FP16 receiver. A small dead band keeps the old .16 adult response
// exact after packing and normalisation.
float skin_finish(float gloss) { return .16+.08*(gloss-1.); }
float receiver_gloss(float finish) {
    float delta=finish-.16;
    return abs(delta)<.0005 ? 1. : clamp(1.+12.5*delta,.48,1.16);
}

// Octahedral normal shared by the forward and reflection passes.
// skin_normals packs it above the guest CLUT index.
vec3 coating_normal(uvec4 info, vec3 plane) {
    if ((info.x & TISSUE_MASK)==0u) return plane;
    vec2 p=(vec2((info.y>>16)&255u,info.y>>24)-128.)/127.;
    vec3 n=vec3(p,1.-abs(p.x)-abs(p.y));
    n.xy-=clamp(-n.z,0.,1.)*mix(vec2(-1),vec2(1),greaterThanEqual(p,vec2(0)));
    return normalize(n);
}
