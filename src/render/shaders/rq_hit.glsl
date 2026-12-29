// Validate each non-opaque hardware candidate against the 64x64
// coverage test. The BLAS and the original SSBO share primitive order.
bool testCoverage(int k, vec2 xy) {
    vec4 st=GEO(k).uv01;
    vec2 uv=st.xy*(1.0-xy.x-xy.y)+st.zw*xy.x+DETAIL(k).uv2.xy*xy.y;
    ivec2 ij=ivec2(clamp(uv*64.0,0.0,63.99));
    int bit=ij.y*64+ij.x;
    return (DETAIL(k).cut[bit>>7][(bit>>5)&3]&(1u<<(bit&31)))!=0u;
}
vec3 shadeHit(int id, vec3 bary, vec3 dir,out vec3 hit_normal,out vec3 albedo,out uint kind){
    if (id<0) return vec3(0);
    vec3 n=normalize(cross(GEO(id).ab.xyz,GEO(id).ac.xyz));
    hit_normal=dot(n,dir)>0.0 ? -n : n;
    vec2 st=tile_uv(id,bary);
    ivec2 a=ivec2(st);
    vec2 f=fract(st);
    vec3 c=mix(mix(face_texel(id,a),face_texel(id,a+ivec2(1,0)),f.x),
               mix(face_texel(id,a+ivec2(0,1)),face_texel(id,a+ivec2(1)),f.x),f.y).rgb;
    vec3 lit=modulation(GEO(id).a.w)*bary.x+
             modulation(GEO(id).ab.w)*bary.y+
             modulation(GEO(id).ac.w)*bary.z;
    albedo=c;
    kind=uint(GEO(id).a.w)>>24;
    vec3 colour=min(c*lit,vec3(1.5));
    return colour*colour;
}
