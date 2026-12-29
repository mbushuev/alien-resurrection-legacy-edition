vec4 face_texel(int id, ivec2 p) {
#ifdef MAP_PAINT
    int i=int(DETAIL(id).tile[0].x)*256+p.x+16*p.y;
    return unpackUnorm4x8(tree.image_rgb[i>>2][i&3]);
#else
    int i=p.x+8*p.y;
    return unpackUnorm4x8(DETAIL(id).tile[i>>2][i&3]);
#endif
}
vec2 tile_uv(int id, vec3 w) {
    vec4 uv=GEO(id).uv01;
#ifdef MAP_PAINT
    const float side=16.0;
#else
    const float side=8.0;
#endif
    return clamp((uv.xy*w.x+uv.zw*w.y+DETAIL(id).uv2.xy*w.z)*side-0.5,0.0,side-1.001);
}
// Intersect the actual opaque triangles, including 64x64 cutout coverage.
// The interval is shortened after each hit. Escape indices skip subtrees
// without a private per-pixel traversal stack.
vec3 cast_tree(vec3 origin, vec3 dir, inout float range, out vec3 hit_normal, out vec3 albedo, out uint kind, uint omit) {
    vec3 inv=1.0/mix(vec3(1e-7),dir,greaterThan(abs(dir),vec3(1e-7)));
    int id=-1;
    vec3 bary=vec3(0);
    hit_normal=vec3(0);
    albedo=vec3(0);
    kind=0u;
    int end=int(NODE_COUNT);
    int node=0;
    while (node<end) {
        // Advance each active ray to its next intersected leaf before
        // entering the triangle loop. Internal nodes need only slab tests.
        Box b;
        do {
            b=tree.nodes[node++];
            vec3 t0=(b.lo.xyz-origin)*inv;
            vec3 t1=(b.hi.xyz-origin)*inv;
            vec3 lo=min(t0,t1), hi=max(t0,t1);
            float near_t=max(0.35,max(lo.x,max(lo.y,lo.z)));
            float far_t=min(range,min(hi.x,min(hi.y,hi.z)));
            if (near_t>far_t) {
                if (b.lo.w>0.0) node=int(b.lo.w);
                b.lo.w=0.0;
            } else if (b.lo.w<0.0) break;
        } while (node<end);
        if (b.lo.w>=0.0) break;
        int count=int(-b.lo.w);
        for (int j=0;j<count;++j) {
            int k=int(b.hi.w)-1+j;
            vec3 e=GEO(k).ab.xyz, f=GEO(k).ac.xyz;
            vec3 p=cross(dir,f);
            float det=dot(p,e);
            if (abs(det)<1e-6) continue;
            vec3 off=origin-GEO(k).a.xyz;
            float x=dot(off,p)/det;
            if (x<0.0 || x>1.0) continue;
            vec3 q=cross(off,e);
            float y=dot(q,dir)/det;
            if (y<0.0 || x+y>1.0) continue;
            float t=dot(q,f)/det;
            if (t<=0.35 || t>=range) continue;
            vec3 w=vec3(1.0-x-y,x,y);
            // The very same coverage flag used by binary rays.
            if (fract(b.hi.w)==0.0) {
                vec4 st=GEO(k).uv01;
                vec2 uv=st.xy*w.x+st.zw*x+DETAIL(k).uv2.xy*y;
                ivec2 ij=ivec2(clamp(uv*64.0,0.0,63.99));
                int bit=ij.y*64+ij.x;
                if ((DETAIL(k).cut[bit>>7][(bit>>5)&3]&(1u<<(bit&31)))==0u) continue;
            }
#if defined(SECTION_PATH) && !defined(tree)
            // Paired test: let the glossy ray reach the background.
            // Do not change any shadow or secondary diffuse query.
            if (omit!=0u && (uint(GEO(k).a.w)>>24)==1u &&
                ((omit&64u)!=0u || (uint(GEO(k).ab.w)>>24)==21u)) {
                vec3 forward=world_vec(vec3(0,0,1));
                if (dot(origin+dir*t-pivot()-forward*u.options.y,forward)<0.0) continue;
            }
#endif
            id=k;
            range=t;
            bary=w;
        }
    }
    if (id<0) return vec3(0);
    vec3 n=normalize(cross(GEO(id).ab.xyz,GEO(id).ac.xyz));
    hit_normal=dot(n,dir)>0.0 ? -n : n;
    vec2 st=tile_uv(id,bary);
    ivec2 a=ivec2(st);
    vec2 f=fract(st);
    vec4 sample_color=mix(mix(face_texel(id,a),face_texel(id,a+ivec2(1,0)),f.x),
               mix(face_texel(id,a+ivec2(0,1)),face_texel(id,a+ivec2(1)),f.x),f.y);
    vec3 c=sample_color.rgb;
    vec3 lit=hit_rgb(id,bary);
    albedo=c;
#ifdef MAP_PAINT
    kind=sample_color.a>0.5 ? 4u : 0u;
#else
    kind=uint(GEO(id).a.w)>>24;
#endif
    vec3 colour=min(c*lit,vec3(1.5));
    return colour*colour;
}

// Any-hit visibility. The accepted intersection is also a footprint
// estimate for the lens filter, not necessarily the nearest blocker.
// Preserve the opening in punched metal at 64x64.
float blocked_tree(vec3 origin,vec3 dir,float reach) {
    vec3 inv=1.0/mix(vec3(1e-7),dir,greaterThan(abs(dir),vec3(1e-7)));
    int end=int(NODE_COUNT), node=0;
    while(node<end) {
        // Advance each active ray to its next intersected leaf before
        // entering the triangle loop. Internal nodes need only slab tests.
        Box b;
        do {
            b=tree.nodes[node++];
            vec3 a=(b.lo.xyz-origin)*inv, h=(b.hi.xyz-origin)*inv;
            vec3 l=min(a,h), r=max(a,h);
#ifdef VULKAN_VISIBILITY_FAST
            // Select the escape index without branching around a leaf test.
            bool miss=max(0.18,max(l.x,max(l.y,l.z)))>min(reach,min(r.x,min(r.y,r.z)));
            node=(miss && b.lo.w>0.0) ? int(b.lo.w) : node;
            b.lo.w=miss ? 0.0 : b.lo.w;
            if (b.lo.w<0.0) break;
#else
            if (max(0.18,max(l.x,max(l.y,l.z)))>min(reach,min(r.x,min(r.y,r.z)))) {
                if (b.lo.w>0.0) node=int(b.lo.w);
                b.lo.w=0.0;
            } else if (b.lo.w<0.0) break;
#endif
        } while (node<end);
        if (b.lo.w>=0.0) break;
        int count=int(-b.lo.w);
        for(int j=0;j<count;++j) {
            int k=int(b.hi.w)-1+j;
            vec3 e=GEO(k).ab.xyz,f=GEO(k).ac.xyz;
            vec3 p=cross(dir,f);
            // Reject outside triangles with one branch. Do the
            // barycentric division only for a possible cutout hit.
            float det=dot(p,e);
            vec3 offset=origin-GEO(k).a.xyz;
            vec3 q=cross(offset,e);
            vec3 uvt=vec3(dot(offset,p),dot(q,dir),dot(q,f))*sign(det);
            float scale=abs(det);
            if(scale<1e-6 || min(uvt.x,uvt.y)<0.0 || uvt.x+uvt.y>scale ||
               uvt.z<=0.18*scale || uvt.z>=reach*scale) continue;
            // The fractional tag is present only if all triangles
            // in this leaf have full coverage at every cutout texel.
            if(fract(b.hi.w)>0.0) return uvt.z/scale;
            float x=uvt.x/scale, y=uvt.y/scale;
            vec4 st=GEO(k).uv01;
            vec2 uv=st.xy*(1.0-x-y)+st.zw*x+DETAIL(k).uv2.xy*y;
            ivec2 ij=ivec2(clamp(uv*64.0,0.0,63.99));
            int bit=ij.y*64+ij.x;
            if((DETAIL(k).cut[bit>>7][(bit>>5)&3]&(1u<<(bit&31)))!=0u) return uvt.z/scale;
        }
    }
    return 0.0;
}
