// Append-only interval in the live buffer. Its nodes and leaf offsets
// are relative to the end of the solid nodes and faces. These surfaces
// never claim a primary depth or an opaque shadow. Evaluate a billboard
// in the reflected frame, including when its centre is behind the eye.
vec3 layers(vec3 origin,vec3 dir,float reach,vec3 rgb,out vec3 emission,inout bool moving) {
    emission=vec3(0);
    vec3 inv=1.0/mix(vec3(1e-7),dir,greaterThan(abs(dir),vec3(1e-7)));
    vec3 right=normalize(cross(abs(dir.y)<0.999 ? vec3(0,1,0) : vec3(0,0,1),dir));
    vec3 down=cross(dir,right);
    vec3 delta=vec3(0);
    float trans=1.0;
    int node=0;
    while(node<int(u.grid.x)) {
        Box b=tree.nodes[int(u.options.x)+node++];
        vec3 a=(b.lo.xyz-origin)*inv,h=(b.hi.xyz-origin)*inv;
        vec3 l=min(a,h), r=max(a,h);
        if(max(0.35,max(l.x,max(l.y,l.z)))>min(reach,min(r.x,min(r.y,r.z)))) {
            if(b.lo.w>0.0) node=int(b.lo.w);
            continue;
        }
        int count=int(-b.lo.w);
        for(int j=0;j<count;j++) {
            int k=int(u.grid.y)+int(b.hi.w)-1+j;
            vec3 off=origin-GEO(k).a.xyz;
            uvec2 flags=DETAIL(k).mask;
            if (flags.y==0u && flags.x==4u) continue; // liquid has its own interface
            bool sprite=flags.y==1u;
            bool effect=flags.y!=0u;
            if((uint(u.reuse.y)&(effect ? 16u : 8u))!=0u) continue;
            vec4 st=GEO(k).uv01;
            vec2 uv;
            vec3 tint=modulation(GEO(k).a.w);
            if(flags.y==3u) {
                // Shortest separation of the glossy ray and a finite
                // luminous segment. Bound by the first real surface.
                vec3 across=st.xyz-dir*dot(dir,st.xyz);
                float t=clamp(dot(off,across)/max(1e-6,dot(across,across)),0.0,1.0);
                vec3 v=t*st.xyz-off;
                float z=dot(dir,v);
                if (z<=0.35 || z>=reach) continue;
                vec3 miss=v-z*dir;
                float a=max(0.0,1.0-dot(miss,miss)*st.w);
                if (a<=0.0) continue;
                vec3 spark=mix(tint,modulation(GEO(k).ab.w),t)*(0.32*a*a);
                delta+=spark;
                emission+=spark;
                if (a>0.15) moving=true;
                continue;
            }
            if(sprite) {
                float t=-dot(off,dir);
                if(t<=0.35 || t>=reach) continue;
                vec2 p=vec2(dot(off,right),dot(off,down));
                vec2 cs=DETAIL(k).uv2;
                uv=vec2(dot(p,cs),dot(p,vec2(-cs.y,cs.x)))*st.xy+st.zw;
                if(any(lessThan(uv,vec2(0))) || any(greaterThanEqual(uv,vec2(1)))) continue;
            } else {
                vec3 e=GEO(k).ab.xyz,f=GEO(k).ac.xyz;
                vec3 p=cross(dir,f);
                float det=dot(p,e);
                if(abs(det)<1e-6) continue;
                float x=dot(off,p)/det;
                if(x<0.0 || x>1.0) continue;
                vec3 q=cross(off,e);
                float y=dot(q,dir)/det;
                float t=dot(q,f)/det;
                if(y<0.0 || x+y>1.0 || t<=0.35 || t>=reach) continue;
                uv=st.xy*(1.0-x-y)+st.zw*x+DETAIL(k).uv2*y;
                ivec2 ij=ivec2(clamp(uv*64.0,0.0,63.99));
                int bit=ij.y*64+ij.x;
                if((DETAIL(k).cut[bit>>7][(bit>>5)&3]&(1u<<(bit&31)))==0u) continue;
                tint=tint*(1.0-x-y)+modulation(GEO(k).ab.w)*x+modulation(GEO(k).ac.w)*y;
            }
            vec2 pos=clamp(uv*8.0-0.5,0.0,6.999);
            ivec2 cell=ivec2(pos);
            vec2 s=fract(pos);
            vec4 c=mix(mix(face_texel(k,cell),face_texel(k,cell+ivec2(1,0)),s.x),
                       mix(face_texel(k,cell+ivec2(0,1)),face_texel(k,cell+ivec2(1)),s.x),s.y);
            // ABR modes use display-space sums. Accumulate signed
            // contributions independently of BVH visitation order.
            float alpha=sprite ? c.a : 1.0;
            float gain=flags.x==3u ? 0.25 : flags.x==2u ? -1.0 : flags.x==0u ? 0.5 : 1.0;
            vec3 radiance=c.rgb*tint*(alpha*gain);
            delta+=radiance;
            // Keep the colour of additive sparks and flame independently
            // of diffuse radiance compression. Smoke and darkening modes
            // do not emit. The same ray already bounds this by opaque hits.
            // A discharge may exist for one flip. Reuse the dynamic
            // history tag only on rays that saw the luminous strip.
            if (flags.y==2u && max(radiance.x,max(radiance.y,radiance.z))>0.015)
                moving=true;
            // Thin strips cover a small fraction of a rough reflection
            // footprint. Lift the core before applying the shared shoulder.
            if (effect && (flags.x==1u || flags.x==3u))
                emission+=radiance*(sprite ? 1.0 : 3.25);
            if(flags.x==0u) trans*=1.0-0.5*alpha;
        }
    }
    emission*=trans;
    if(trans==1.0 && all(equal(delta,vec3(0)))) return rgb;
    vec3 value=clamp(sqrt(max(rgb,vec3(0)))*trans+delta,0.0,1.26);
    return value*value;
}
