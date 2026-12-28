vec4 face_texel(int id, ivec2 p) {
    int i=p.x+8*p.y;
    return unpackUnorm4x8(tree.faces[id].tile[i>>2][i&3]);
}
vec2 tile_uv(int id, vec3 w) {
    vec4 uv=tree.faces[id].uv01;
    return clamp((uv.xy*w.x+uv.zw*w.y+tree.faces[id].uv2.xy*w.z)*8.0-0.5,0.0,6.999);
}
// Intersect the actual opaque triangles, including a coarse cutout test.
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
        Box b=tree.nodes[node++];
        vec3 t0=(b.lo.xyz-origin)*inv;
        vec3 t1=(b.hi.xyz-origin)*inv;
        vec3 lo=min(t0,t1), hi=max(t0,t1);
        float near_t=max(0.35,max(lo.x,max(lo.y,lo.z)));
        float far_t=min(range,min(hi.x,min(hi.y,hi.z)));
        if (near_t>far_t) {
            if (b.lo.w>0.0) node=int(b.lo.w);
            continue;
        }
        int count=int(-b.lo.w);
        for (int j=0;j<count;++j) {
            int k=int(b.hi.w)-1+j;
            vec3 e=tree.faces[k].ab.xyz, f=tree.faces[k].ac.xyz;
            vec3 p=cross(dir,f);
            float det=dot(p,e);
            if (abs(det)<1e-6) continue;
            vec3 off=origin-tree.faces[k].a.xyz;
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
                vec4 st=tree.faces[k].uv01;
                vec2 uv=st.xy*w.x+st.zw*x+tree.faces[k].uv2.xy*y;
                ivec2 ij=ivec2(clamp(uv*16.0,0.0,15.99));
                int bit=ij.y*16+ij.x;
                if ((tree.faces[k].cut[bit>>7][(bit>>5)&3]&(1u<<(bit&31)))==0u) continue;
            }
#if defined(SECTION_PATH) && !defined(tree)
            // Paired test: let the glossy ray reach the background.
            // Do not change any shadow or secondary diffuse query.
            if (omit!=0u && (uint(tree.faces[k].a.w)>>24)==1u &&
                ((omit&64u)!=0u || (uint(tree.faces[k].ab.w)>>24)==21u)) {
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
    vec3 n=normalize(cross(tree.faces[id].ab.xyz,tree.faces[id].ac.xyz));
    hit_normal=dot(n,dir)>0.0 ? -n : n;
    vec2 st=tile_uv(id,bary);
    ivec2 a=ivec2(st);
    vec2 f=fract(st);
    vec3 c=mix(mix(face_texel(id,a),face_texel(id,a+ivec2(1,0)),f.x),
               mix(face_texel(id,a+ivec2(0,1)),face_texel(id,a+ivec2(1)),f.x),f.y).rgb;
    vec3 lit=modulation(tree.faces[id].a.w)*bary.x+
             modulation(tree.faces[id].ab.w)*bary.y+
             modulation(tree.faces[id].ac.w)*bary.z;
    albedo=c;
    kind=uint(tree.faces[id].a.w)>>24;
    vec3 colour=min(c*lit,vec3(1.5));
    return colour*colour;
}

// Early binary visibility. Use the same triangle tests for local and
// section meshes and preserve the opening in punched metal at 16x16.
bool blocked_tree(vec3 origin,vec3 dir,float reach) {
    vec3 inv=1.0/mix(vec3(1e-7),dir,greaterThan(abs(dir),vec3(1e-7)));
    int end=int(NODE_COUNT), node=0;
    while(node<end) {
        Box b=tree.nodes[node++];
        vec3 a=(b.lo.xyz-origin)*inv, h=(b.hi.xyz-origin)*inv;
        vec3 l=min(a,h), r=max(a,h);
        if (max(0.18,max(l.x,max(l.y,l.z)))>min(reach,min(r.x,min(r.y,r.z)))) {
            if (b.lo.w>0.0) node=int(b.lo.w);
            continue;
        }
        int count=int(-b.lo.w);
        for(int j=0;j<count;++j) {
            int k=int(b.hi.w)-1+j;
            vec3 e=tree.faces[k].ab.xyz,f=tree.faces[k].ac.xyz;
            vec3 p=cross(dir,f);
            // Reject outside triangles with one branch. Do the
            // barycentric division only for a possible cutout hit.
            float det=dot(p,e);
            vec3 offset=origin-tree.faces[k].a.xyz;
            vec3 q=cross(offset,e);
            vec3 uvt=vec3(dot(offset,p),dot(q,dir),dot(q,f))*sign(det);
            float scale=abs(det);
            if(scale<1e-6 || min(uvt.x,uvt.y)<0.0 || uvt.x+uvt.y>scale ||
               uvt.z<=0.18*scale || uvt.z>=reach*scale) continue;
            // The fractional tag is present only if all triangles
            // in this leaf have full coverage at every cutout texel.
            if(fract(b.hi.w)>0.0) return true;
            float x=uvt.x/scale, y=uvt.y/scale;
            vec4 st=tree.faces[k].uv01;
            vec2 uv=st.xy*(1.0-x-y)+st.zw*x+tree.faces[k].uv2.xy*y;
            ivec2 ij=ivec2(clamp(uv*16.0,0.0,15.99));
            int bit=ij.y*16+ij.x;
            if((tree.faces[k].cut[bit>>7][(bit>>5)&3]&(1u<<(bit&31)))!=0u) return true;
        }
    }
    return false;
}
