// Threaded world BVH shared by the irradiance grid and glossy pass.
// See ray_scene.h. The SSBO follows the sampled images in set two.
#define RAY_SET 2
#include "room_mesh.glsl"
layout(set=3,binding=0,std140) uniform TraceView {
    vec4 world[3];
    vec4 rect;
    vec4 cam;
    vec4 grid;
    vec4 options; // node count, eye offset, glossy, diffuse
    vec4 reuse;   // offset into preceding grid, phase or -1 on invalidation
} u;

vec3 pivot() {
    return vec3(u.world[0].w,u.world[1].w,u.world[2].w);
}
vec3 world_vec(vec3 v) {
    return vec3(dot(u.world[0].xyz,v),dot(u.world[1].xyz,v),dot(u.world[2].xyz,v));
}
vec4 tile(int id, ivec2 p) {
    int i=p.x+8*p.y;
    return unpackUnorm4x8(tree.faces[id].tile[i>>2][i&3]);
}
vec2 tile_uv(int id, vec3 w) {
    vec4 uv=tree.faces[id].uv01;
    return clamp((uv.xy*w.x+uv.zw*w.y+tree.faces[id].uv2.xy*w.z)*8.0-0.5,0.0,6.999);
}
vec3 modulation(float rgb) {
    return unpackUnorm4x8(uint(rgb)).rgb*(255.0/128.0);
}

// Intersect the actual opaque triangles, including a coarse cutout test.
// The interval is shortened after each hit. Escape indices skip subtrees
// without a private per-pixel traversal stack.
vec3 cast_room(vec3 origin, vec3 dir, inout float range, out vec3 hit_normal) {
    vec3 inv=1.0/mix(vec3(1e-7),dir,greaterThan(abs(dir),vec3(1e-7)));
    int id=-1;
    vec3 bary=vec3(0);
    hit_normal=vec3(0);
    int end=int(u.options.x);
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
            if (tile(k,ivec2(tile_uv(k,w)+0.5)).a<0.45) continue;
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
    vec3 c=mix(mix(tile(id,a),tile(id,a+ivec2(1,0)),f.x),
               mix(tile(id,a+ivec2(0,1)),tile(id,a+ivec2(1)),f.x),f.y).rgb;
    vec3 lit=modulation(tree.faces[id].a.w)*bary.x+
             modulation(tree.faces[id].ab.w)*bary.y+
             modulation(tree.faces[id].ac.w)*bary.z;
    vec3 colour=min(c*lit,vec3(1.5));
    return colour*colour;
}
