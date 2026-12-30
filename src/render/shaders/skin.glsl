// Octahedral normal shared by the forward and reflection passes.
// skin_normals packs it above the guest CLUT index.
vec3 coating_normal(uvec4 info, vec3 plane) {
    if ((info.x & 512u)==0u) return plane;
    vec2 p=(vec2((info.y>>16)&255u,info.y>>24)-128.)/127.;
    vec3 n=vec3(p,1.-abs(p.x)-abs(p.y));
    n.xy-=clamp(-n.z,0.,1.)*mix(vec2(-1),vec2(1),greaterThanEqual(p,vec2(0)));
    return normalize(n);
}
