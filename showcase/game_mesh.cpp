#include "game_mesh.h"
#include <cstring>

namespace reborn {
namespace {
// The hardware path already supports a full projection matrix for world
// draws. Use axes parallel to the facility and the camera as the origin.
constexpr float scale=100.f;
void xyz(float *out,Vec p){out[0]=p.x;out[1]=p.y;out[2]=p.z;}
void matrix(float *m,Camera c,float aspect,Vec origin,bool lamp){
    float k=1.f/tanf(c.fov*.00872664626f);
    Vec p=(c.eye-origin)*scale;
    Vec r=c.right()*(k/aspect),u=c.up()*(lamp?-k:k),d=c.forward;
    float values[]={r.x,u.x,0,d.x,r.y,u.y,0,d.y,r.z,u.z,0,d.z,-r.dot(p),-u.dot(p),3.5f,-d.dot(p)};
    memcpy(m,values,sizeof values);
}
}
void GameMesh::prepare(const Scene& s,const Mesh& fixed,const Mesh& moving,float aspect){
    const Vec eye=s.view.eye;
    vertex.use_view_proj=1;
    matrix(vertex.view_proj,s.view,aspect,eye,false);
    matrix(vertex.light_view_proj,{s.lamp,s.aim,82},1,eye,true);
    fragment.scale=fragment.metric_y=1;
    fragment.flags=STAGE6_F_ENABLE_LIGHTING|STAGE6_F_ENABLE_FOG|STAGE6_F_CONTRAST|
                   STAGE6_F_ENABLE_SHADOWS|STAGE6_F_ENABLE_SPECULAR|STAGE6_F_REFLECTIONS;
    fragment.lamp_tan_half=tanf(41*.017453293f);
    fragment.shadow_texel_size=1.f/2048;
    fragment.specular_strength=.46f;
    fragment.light_count=1;
    auto& beam=lights[0];
    xyz(beam.pos,(s.lamp-eye)*scale);xyz(beam.dir,s.aim);
    beam.radius=15*scale;beam.intensity=.67f*s.beam;
    xyz(beam.color,{1,.91f,.74f});beam.cos_inner=.96f;beam.cos_outer=.79f;
    beam.flags=STAGE6_LIGHT_ACTIVE|STAGE6_LIGHT_SPOT|STAGE6_LIGHT_CAST_SHADOW;
    for(const auto& source:s.lights){
        auto p=source.centerRadius,e=source.energy;
        auto& light=lights[fragment.light_count++];
        xyz(light.pos,(Vec{p.x,p.y,p.z}-eye)*scale);
        light.radius=p.w*scale;xyz(light.color,{e.x,e.y,e.z});
        light.flags=STAGE6_LIGHT_ACTIVE;
        light.intensity=e.w*.22f;
    }
    // Baked vertex illumination is the input expected by the original
    // renderer. Never inject disc VRAM or use guest pointers for this scene.
    vertices.resize(fixed.size()+moving.size());
    HwVertex *dst=vertices.data();
    auto emit=[&](const Mesh& mesh){
        for(const Vertex& v:mesh){
            auto& a=*dst++;
            xyz(a.view_pos,(v.p-eye)*scale);a.view_pos[3]=1;
            xyz(a.normal,v.n);a.w=1;
            const auto c=v.color;
            float intensity=c.w>0?std::min(1.53f,c.w):v.p.z>32?.35f:.30f;
            auto code=[&](float x){return Uint8(std::clamp(x*intensity*255.f,0.f,255.f));};
            a.r=code(c.x);a.g=code(c.y);a.b=code(c.z);a.a=255;
            // Raw emissives, normal opaque world polygons, wet receiver mask.
            a.info[0]=c.w< -1.5f ? (1024u<<16) : c.w>0 ? (2u<<16) : (((129u | (c.w<0?8u:0u))<<16)|0x2000u);
            a.info[3]=0xffff0000u;
            a.u=(fabsf(v.n.x)>.7f?v.p.z:v.p.x)*142.f+128;
            a.v=(fabsf(v.n.y)>.7f?v.p.z:v.p.y)*122.f+128;
        }
    };
    emit(fixed);emit(moving);
}
}
