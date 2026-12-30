// Include the same coverage and material functions for each geometry.
#define testCoverage acceptsLive
#define shadeHit shadeLive
#include "rq_hit.glsl"
#undef testCoverage
#undef shadeHit
#define tree section_tree
#define face_texel section_tile
#define tile_uv section_uv
#define testCoverage acceptsMap
#define shadeHit shadeMap
#define hit_rgb section_rgb
#define MAP_PAINT
#include "rq_hit.glsl"
#undef testCoverage
#undef shadeHit
#undef MAP_PAINT
#undef hit_rgb
#undef tile_uv
#undef face_texel
#undef tree

bool intersectScene(vec3 org, vec3 dir, float minT, uint flags, inout float maxT, out int id, out vec3 bary, out bool moving) {
    id=-1;
    moving=false;
    if(maxT<=minT)return false;
    rayQueryEXT rq;
    rayQueryInitializeEXT(rq,accelerationStructureEXT(u.tlas.xy),flags,255,org,minT,dir,maxT);
    while(rayQueryProceedEXT(rq)) {
        int k=rayQueryGetIntersectionPrimitiveIndexEXT(rq,false);
        vec2 xy=rayQueryGetIntersectionBarycentricsEXT(rq,false);
        float t=rayQueryGetIntersectionTEXT(rq,false);
        bool live=rayQueryGetIntersectionInstanceCustomIndexEXT(rq,false)!=0;
        if (rayQueryGetIntersectionGeometryIndexEXT(rq,false)!=0)k+=int(live ? u.tlas.w : u.tlas.z);
        if(t>minT && t<maxT && (live ? acceptsLive(k,xy) : acceptsMap(k,xy))) rayQueryConfirmIntersectionEXT(rq);
    }
    if(rayQueryGetIntersectionTypeEXT(rq,true)==gl_RayQueryCommittedIntersectionNoneEXT)return false;
    vec2 xy=rayQueryGetIntersectionBarycentricsEXT(rq,true);
    bary=vec3(1.0-xy.x-xy.y,xy);
    maxT=rayQueryGetIntersectionTEXT(rq,true);
    id=rayQueryGetIntersectionPrimitiveIndexEXT(rq,true);
    moving=rayQueryGetIntersectionInstanceCustomIndexEXT(rq,true)!=0;
    if (rayQueryGetIntersectionGeometryIndexEXT(rq,true)!=0)id+=int(moving ? u.tlas.w : u.tlas.z);
    return true;
}
float scene_blocked(vec3 org,vec3 dir,float reach, bool distanceRequired) {
    // direct_rays and the section path pass both require a loaded MAP.
    // Avoid inlining the software BVH in every hardware visibility query.
    if (u.path.x <= 0.0) return 0.0;
    int id; vec3 bary; bool live;
    return intersectScene(org,dir,0.18,distanceRequired ? gl_RayFlagsNoneEXT : gl_RayFlagsTerminateOnFirstHitEXT,reach,id,bary,live) ? reach : 0.0;
}
