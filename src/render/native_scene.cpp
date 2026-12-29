#include "native_scene.h"
#include "render.h"
#ifdef REBORN_GAME_FACILITY
#include "../../showcase/game_mesh.h"
#endif
#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlgpu3.h"
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>

namespace reborn {
namespace {
constexpr auto depthFormat=SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
constexpr auto colorFormat=SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
constexpr auto hdrFormat=SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
constexpr int shadowSize=2048;
using Texture=SDL_GPUTexture;
using Pipeline=SDL_GPUGraphicsPipeline;
struct Lens { V4 eye,right,up,forward; };
struct Frame {
    Lens camera,lamp,shaft;
    V4 event,circuit,filter;
    Light sources[16];
};
static_assert(sizeof(Frame)==752 && sizeof(Vertex)==40);
struct Display {
    V4 rect;
    float scale=1; Uint32 rgb=0,filter=0,down=0;
    float w,h,glow; Uint32 fx;
};
struct Batch { SDL_GPUBuffer *gpu=nullptr; Uint32 count=0,capacity=0; };
Lens lens(Camera camera,float aspect,bool reflection=false,bool light=false){
    Vec p=camera.eye,r=camera.right(),v=camera.up(),f=camera.forward;
    if(reflection){p.y=-p.y;r.y=-r.y;v.y=-v.y;f.y=-f.y;}
    float k=1.f/tanf(camera.fov*0.00872664626f);
    return {{p,reflection?-1.f:1.f},{r*(k/aspect),0},{v*(light?-k:k),0},{f,0}};
}
template<typename T> T check(T value,const char *where) {
    if(!value)throw std::runtime_error(std::string(where)+" / "+SDL_GetError());
    return value;
}
}
struct NativeScene::Impl {
    SDL_GPUDevice *dev=nullptr;
    SDL_Window *window=nullptr;
    SDL_GPUCommandBuffer *cmd=nullptr;
    SDL_GPUSampler *linear=nullptr,*nearest=nullptr;
    Batch fixed,moving;
#ifdef REBORN_GAME_FACILITY
    FacilityHost host{};
    Texture *plate=nullptr;
    SDL_GPUSampler *tile=nullptr;
    GameMesh world;
    const Mesh *worldStatic=nullptr;
    Batch gameBatch;
#endif
    std::vector<Pipeline*> pipelines;
    Pipeline *shadowPass,*worldPass,*fogPass,*volumePass,*glowPass,*displayPass,*finishPass;
    std::vector<Texture*> images;
    Texture *shadow,*shaft,*mirror,*mirrorZ,*scene,*depth,*volume,*exposed,*graded,*final,*zero,*halo[3];
    Uint32 w=0,h=0,outW=0,outH=0;
    SDL_GPUFence *queued[2]{};
    unsigned next=0;
    void retire(SDL_GPUFence *&f){
        if(!f)return;
        check(SDL_WaitForGPUFences(dev,true,&f,1),"GPU completion");
        SDL_ReleaseGPUFence(dev,f);f=nullptr;
    }
    bool offline=false,claimed=false,ui=false;
    ~Impl(){
        if(!dev)return;
        if(cmd)SDL_SubmitGPUCommandBuffer(cmd);
        SDL_WaitForGPUIdle(dev);
        for(auto f:queued)if(f)SDL_ReleaseGPUFence(dev,f);
        if(ui){ImGui_ImplSDLGPU3_Shutdown(); ImGui_ImplSDL3_Shutdown(); ImGui::DestroyContext();}
        for(auto t:images)SDL_ReleaseGPUTexture(dev,t);
        for(auto p:pipelines)SDL_ReleaseGPUGraphicsPipeline(dev,p);
        for(auto b:{fixed.gpu,moving.gpu})if(b)SDL_ReleaseGPUBuffer(dev,b);
        for(auto s:{linear,nearest})if(s)SDL_ReleaseGPUSampler(dev,s);
        if(claimed)SDL_ReleaseWindowFromGPUDevice(dev,window);
#ifdef REBORN_GAME_FACILITY
        if(plate)SDL_ReleaseGPUTexture(dev,plate);
        if(tile)SDL_ReleaseGPUSampler(dev,tile);
        if(gameBatch.gpu)SDL_ReleaseGPUBuffer(dev,gameBatch.gpu);
        render_shutdown();
#else
        SDL_DestroyGPUDevice(dev);
#endif
    }
    SDL_GPUShader *shader(const char *file,bool vertex,int samplers,int uniforms){
#ifdef REBORN_GAME_FACILITY
        const Uint32 *bytes=nullptr;
        size_t size=0;
        static const Uint32 data0[] =
#include "disp.vert.inc"
        ;
        if(strcmp(file,"disp.vert")==0){bytes=data0;size=sizeof data0;}
        static const Uint32 data1[] =
#include "native.vert.inc"
        ;
        if(strcmp(file,"native.vert")==0){bytes=data1;size=sizeof data1;}
        static const Uint32 data2[] =
#include "native.frag.inc"
        ;
        if(strcmp(file,"native.frag")==0){bytes=data2;size=sizeof data2;}
        static const Uint32 data3[] =
#include "native_depth.vert.inc"
        ;
        if(strcmp(file,"native_depth.vert")==0){bytes=data3;size=sizeof data3;}
        static const Uint32 data4[] =
#include "native_depth.frag.inc"
        ;
        if(strcmp(file,"native_depth.frag")==0){bytes=data4;size=sizeof data4;}
        static const Uint32 data5[] =
#include "native_air.frag.inc"
        ;
        if(strcmp(file,"native_air.frag")==0){bytes=data5;size=sizeof data5;}
        static const Uint32 data6[] =
#include "native_finish.frag.inc"
        ;
        if(strcmp(file,"native_finish.frag")==0){bytes=data6;size=sizeof data6;}
        static const Uint32 volumeData[] =
#include "native_volume.frag.inc"
        ;
        if(strcmp(file,"native_volume.frag")==0){bytes=volumeData;size=sizeof volumeData;}
        if(!bytes)throw std::runtime_error(file);
        ShaderBlob b{reinterpret_cast<const Uint8*>(bytes),size,nullptr,nullptr};
#else
        std::string path=std::string(SDL_GetBasePath())+"shaders/"+file+".spv";
        size_t size=0;
        auto bytes=static_cast<Uint8*>(check(SDL_LoadFile(path.c_str(),&size),path.c_str()));
        ShaderBlob b{bytes,size,nullptr,nullptr};
#endif
        auto s=render_create_shader(dev,&b,vertex?SDL_GPU_SHADERSTAGE_VERTEX:SDL_GPU_SHADERSTAGE_FRAGMENT,
                                    samplers,uniforms);
#ifndef REBORN_GAME_FACILITY
        SDL_free(bytes);
#endif
        return check(s,file);
    }
    Pipeline *pipeline(const char *frag,int samplers,SDL_GPUTextureFormat fmt,bool geometry=false) {
        bool zonly=fmt==depthFormat;
        auto vs=shader(geometry?(zonly?"native_depth.vert":"native.vert"):"disp.vert",true,0,geometry);
        auto fs=shader(frag,false,samplers,!zonly);
        SDL_GPUColorTargetDescription color{}; color.format=fmt;
        SDL_GPUGraphicsPipelineCreateInfo ci{};
        ci.vertex_shader=vs; ci.fragment_shader=fs;
        ci.primitive_type=SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        SDL_GPUVertexBufferDescription buf{0,sizeof(Vertex),SDL_GPU_VERTEXINPUTRATE_VERTEX,0};
        SDL_GPUVertexAttribute attrs[]={{0,0,SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,0},
            {1,0,SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,12},{2,0,SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4,24}};
        if(geometry){
            ci.vertex_input_state.vertex_buffer_descriptions=&buf;
            ci.vertex_input_state.num_vertex_buffers=1;
            ci.vertex_input_state.vertex_attributes=attrs;
            ci.vertex_input_state.num_vertex_attributes=zonly?1:3;
            ci.target_info.has_depth_stencil_target=true;
            ci.target_info.depth_stencil_format=depthFormat;
            ci.depth_stencil_state.compare_op=SDL_GPU_COMPAREOP_GREATER;
            ci.depth_stencil_state.enable_depth_test=true;
            ci.depth_stencil_state.enable_depth_write=true;
        }
        if(!zonly){
            ci.target_info.color_target_descriptions=&color;
            ci.target_info.num_color_targets=1;
        }
        auto p=SDL_CreateGPUGraphicsPipeline(dev,&ci);
        SDL_ReleaseGPUShader(dev,vs); SDL_ReleaseGPUShader(dev,fs);
        pipelines.push_back(check(p,frag));
        return p;
    }
    Texture *image(Uint32 x,Uint32 y,SDL_GPUTextureFormat fmt=colorFormat){
        SDL_GPUTextureCreateInfo t{};
        t.type=SDL_GPU_TEXTURETYPE_2D;t.format=fmt;
        t.width=x;t.height=y;t.num_levels=t.layer_count_or_depth=1;
        t.usage=SDL_GPU_TEXTUREUSAGE_SAMPLER|(fmt==depthFormat?
            SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET:SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
        auto p=check(SDL_CreateGPUTexture(dev,&t),"texture");
        images.push_back(p);return p;
    }
    void resize(Uint32 x,Uint32 y,Uint32 ox,Uint32 oy){
        for(auto t:images)SDL_ReleaseGPUTexture(dev,t);
        images.clear();
        w=x;h=y;outW=ox;outH=oy;
#ifdef REBORN_GAME_FACILITY
        shadow=host.lamp;
        auto glowFormat=host.glow_format;
        scene=image(w,h);
#else
        shadow=image(shadowSize,shadowSize,depthFormat);
        auto glowFormat=colorFormat;
        scene=image(w,h,hdrFormat);
#endif
        shaft=image(shadowSize,shadowSize,depthFormat);
        mirror=image((w+1)/2,(h+1)/2,hdrFormat);
        mirrorZ=image((w+1)/2,(h+1)/2,depthFormat);
        depth=image(w,h,depthFormat);
        // Scattering varies slowly across the screen. Keep the full 32
        // samples along the ray, then upsample across compatible depths.
        Uint32 step=std::max(2u,(h+599)/600);
        volume=image((w+step-1)/step,(h+step-1)/step,hdrFormat);
        exposed=image(w,h);graded=image(w,h);final=image(outW,outH);
        for(int i=0;i<3;i++)halo[i]=image(std::max(1u,w>>(i+2)),std::max(1u,h>>(i+2)),glowFormat);
        zero=image(1,1);
    }
    template<class V> void upload(Batch& dest,const std::vector<V>& m){
        dest.count=Uint32(m.size());
        if(m.empty())return;
        Uint32 size=Uint32(m.size()*sizeof(V));
        if(dest.capacity<size){
            if(dest.gpu)SDL_ReleaseGPUBuffer(dev,dest.gpu);
            dest.capacity=size;
            SDL_GPUBufferCreateInfo ci{SDL_GPU_BUFFERUSAGE_VERTEX,size,0};
            dest.gpu=check(SDL_CreateGPUBuffer(dev,&ci),"mesh");
        }
        SDL_GPUTransferBufferCreateInfo bi{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,size,0};
        auto t=check(SDL_CreateGPUTransferBuffer(dev,&bi),"upload");
        memcpy(check(SDL_MapGPUTransferBuffer(dev,t,false),"map"),m.data(),size);
        SDL_UnmapGPUTransferBuffer(dev,t);
        auto cp=SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTransferBufferLocation from{t,0}; SDL_GPUBufferRegion to{dest.gpu,0,size};
        SDL_UploadToGPUBuffer(cp,&from,&to,true);
        SDL_EndGPUCopyPass(cp); SDL_ReleaseGPUTransferBuffer(dev,t);
    }
    void init(SDL_Window *win,const Mesh& mesh,bool off){
        window=win;offline=off;
#ifdef REBORN_GAME_FACILITY
        check(render_facility_init(window,off,&host),"game renderer");
        dev=render_gpu_device();
        claimed=!off;
        worldStatic=&mesh;
#else
        dev=check(render_create_device(),"Reborn GPU");
        if(!offline)claimed=check(SDL_ClaimWindowForGPUDevice(dev,window),"claim window");
#endif
        SDL_Log("Reborn renderer: %s / %s",SDL_GetGPUDeviceDriver(dev),
            SDL_GetStringProperty(SDL_GetGPUDeviceProperties(dev),SDL_PROP_GPU_DEVICE_NAME_STRING,"GPU"));
        SDL_GPUSamplerCreateInfo si{};
        si.address_mode_u=si.address_mode_v=si.address_mode_w=SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        nearest=check(SDL_CreateGPUSampler(dev,&si),"sampler");
        si.min_filter=si.mag_filter=SDL_GPU_FILTER_LINEAR;
        linear=check(SDL_CreateGPUSampler(dev,&si),"sampler");
        shadowPass=pipeline("native_depth.frag",0,depthFormat,true);
        worldPass=pipeline("native.frag",2,hdrFormat,true);
        volumePass=pipeline("native_volume.frag",3,hdrFormat);
        fogPass=pipeline("native_air.frag",4,colorFormat);
#ifdef REBORN_GAME_FACILITY
        glowPass=host.glow;
        displayPass=host.display;
#else
        glowPass=pipeline("glow.frag",3,colorFormat);
        displayPass=pipeline("disp.frag",6,colorFormat);
#endif
        finishPass=pipeline("native_finish.frag",2,colorFormat);
        cmd=check(SDL_AcquireGPUCommandBuffer(dev),"static command");
#ifdef REBORN_GAME_FACILITY
        makePanel();
#endif
        upload(fixed,mesh);check(SDL_SubmitGPUCommandBuffer(cmd),"static upload");cmd=nullptr;
        ImGui::CreateContext(); ImGui::GetIO().IniFilename=nullptr;
        ImGui::GetIO().LogFilename=nullptr;
        check(ImGui_ImplSDL3_InitForSDLGPU(window),"SDL UI");
        ImGui_ImplSDLGPU3_InitInfo info{};
        info.Device=dev;info.ColorTargetFormat=colorFormat;info.MSAASamples=SDL_GPU_SAMPLECOUNT_1;
        ui=check(ImGui_ImplSDLGPU3_Init(&info),"GPU UI");
    }
    SDL_GPURenderPass *begin(Texture *target,Texture *z=nullptr,bool load=false){
        SDL_GPUColorTargetInfo ct{};ct.texture=target;
        ct.load_op=load?SDL_GPU_LOADOP_LOAD:SDL_GPU_LOADOP_CLEAR;ct.store_op=SDL_GPU_STOREOP_STORE;
        SDL_GPUDepthStencilTargetInfo dt{};dt.texture=z;
        dt.load_op=SDL_GPU_LOADOP_CLEAR; dt.store_op=SDL_GPU_STOREOP_STORE;
        return check(SDL_BeginGPURenderPass(cmd,target?&ct:nullptr,target?1:0,z?&dt:nullptr),"render pass");
    }
    void bind(SDL_GPURenderPass *pass,std::initializer_list<Texture*> src){
        SDL_GPUTextureSamplerBinding b[6]{};
        int n=0;
        for(auto t:src)b[n++]={t,(t==shadow||t==shaft||t==depth)?nearest:linear};
        SDL_BindGPUFragmentSamplers(pass,0,b,n);
    }

#ifdef REBORN_GAME_FACILITY

    // A tileable decoded texture exercises the game's textured-world and
    // shadow alpha paths. No VRAM page from the game is needed.
    void makePanel(){
        SDL_GPUTextureCreateInfo ci{};
        ci.type=SDL_GPU_TEXTURETYPE_2D;ci.width=ci.height=256;
        ci.num_levels=ci.layer_count_or_depth=1;ci.format=colorFormat;
        ci.usage=SDL_GPU_TEXTUREUSAGE_SAMPLER;
        plate=check(SDL_CreateGPUTexture(dev,&ci),"plate");
        SDL_GPUSamplerCreateInfo sampler{};
        sampler.mag_filter=sampler.min_filter=SDL_GPU_FILTER_LINEAR;
        sampler.address_mode_u=sampler.address_mode_v=SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
        tile=check(SDL_CreateGPUSampler(dev,&sampler),"plate sampler");
        SDL_GPUTransferBufferCreateInfo bi{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,256*256*4,0};
        auto t=check(SDL_CreateGPUTransferBuffer(dev,&bi),"plate transfer");
        auto p=static_cast<Uint8*>(check(SDL_MapGPUTransferBuffer(dev,t,false),"plate map"));
        uint32_t seed=37;
        for(int j=0;j<256;++j)for(int i=0;i<256;++i){
            seed=1664525u*seed+1013904223u;
            int x=std::min(i,255-i),y=std::min(j,255-j);
            int edge=std::min(x,y),bolt=(x-11)*(x-11)+(y-11)*(y-11);
            // A quiet micrograin. Directional waves tile visibly under the lamp.
            float shade=185+int(seed>>30);
            if(edge==0)shade*=.28f;
            else if(edge==1)shade*=1.18f;
            if(bolt<13)shade*=bolt<5?.56f:.27f;
            p[0]=Uint8(shade*.96f);p[1]=Uint8(shade*.99f);p[2]=Uint8(shade);p[3]=255;p+=4;
        }
        SDL_UnmapGPUTransferBuffer(dev,t);
        auto cp=SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTextureTransferInfo src{t,0,256,256};
        SDL_GPUTextureRegion dest{};dest.texture=plate;dest.w=dest.h=256;dest.d=1;
        SDL_UploadToGPUTexture(cp,&src,&dest,false);
        SDL_EndGPUCopyPass(cp);SDL_ReleaseGPUTransferBuffer(dev,t);
    }
    // Route the actual world through the game's vertex ABI, light SSBO,
    // lamp pipeline and Stage 6 opaque batch. No parallel scene device.
    void gameWorld(const Scene& s,const Mesh& movingMesh){
        world.prepare(s,*worldStatic,movingMesh,float(w)/h);
        upload(gameBatch,world.vertices);
        const Uint32 size=sizeof(world.lights);
        memcpy(check(SDL_MapGPUTransferBuffer(dev,host.upload,true),"light upload"),world.lights,size);
        SDL_UnmapGPUTransferBuffer(dev,host.upload);
        auto cp=SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTransferBufferLocation src{host.upload,0};
        SDL_GPUBufferRegion dst{host.lights,0,size};
        SDL_UploadToGPUBuffer(cp,&src,&dst,true);
        SDL_EndGPUCopyPass(cp);
        SDL_GPUBufferBinding vb{gameBatch.gpu,0};
        auto rp=begin(nullptr,host.lamp);
        SDL_BindGPUGraphicsPipeline(rp,host.shadow);
        SDL_BindGPUVertexBuffers(rp,0,&vb,1);
        bind(rp,{plate});
        SDL_PushGPUVertexUniformData(cmd,0,world.vertex.light_view_proj,sizeof(world.vertex.light_view_proj));
        V4 params{1,0,0,0};
        SDL_PushGPUFragmentUniformData(cmd,0,&params,sizeof params);
        SDL_DrawGPUPrimitives(rp,gameBatch.count,1,0,0);
        SDL_EndGPURenderPass(rp);
        rp=begin(scene,depth);
        SDL_BindGPUVertexBuffers(rp,0,&vb,1);
        SDL_GPUTextureSamplerBinding samplers[]={{zero,nearest},{plate,tile},{host.lamp,nearest},
                                                {shaft,nearest},{zero,nearest},{zero,nearest}};
        // The intake, pipes and cable runs overlap many times. Use the
        // same VRAM mask and coverage rules as the game's depth prefill.
        if(host.prefill){
            SDL_BindGPUGraphicsPipeline(rp,host.prefill);
            SDL_BindGPUFragmentSamplers(rp,0,samplers,2);
            SDL_PushGPUVertexUniformData(cmd,0,&world.vertex,sizeof world.vertex);
            SDL_DrawGPUPrimitives(rp,gameBatch.count,1,0,0);
        }
        SDL_BindGPUGraphicsPipeline(rp,host.opaque);
        SDL_BindGPUFragmentSamplers(rp,0,samplers,6);
        SDL_BindGPUFragmentStorageBuffers(rp,0,&host.lights,1);
        SDL_PushGPUVertexUniformData(cmd,0,&world.vertex,sizeof world.vertex);
        SDL_PushGPUFragmentUniformData(cmd,0,&world.fragment,sizeof world.fragment);
        SDL_DrawGPUPrimitives(rp,gameBatch.count,1,0,0);
        SDL_EndGPURenderPass(rp);
    }
#endif
    void geometry(const Frame& f,Texture *target,Texture *z){
        auto pass=begin(target,z);
        SDL_BindGPUGraphicsPipeline(pass,target?worldPass:shadowPass);
        SDL_PushGPUVertexUniformData(cmd,0,&f,sizeof(f));
        if(target){
            bind(pass,{shadow,shaft});
            SDL_PushGPUFragmentUniformData(cmd,0,&f,sizeof(f));
        }
        for(auto b:{fixed,moving})if(b.count){
            SDL_GPUBufferBinding binding{b.gpu,0};
            SDL_BindGPUVertexBuffers(pass,0,&binding,1);
            SDL_DrawGPUPrimitives(pass,b.count,1,0,0);
        }
        SDL_EndGPURenderPass(pass);
    }
    template<typename Uniform>
    void screen(Pipeline *p,Texture *target,std::initializer_list<Texture*> src,const Uniform& uniforms){
        auto pass=begin(target);
        SDL_BindGPUGraphicsPipeline(pass,p);
        bind(pass,src);
        SDL_PushGPUFragmentUniformData(cmd,0,&uniforms,sizeof(uniforms));
        SDL_DrawGPUPrimitives(pass,3,1,0,0);
        SDL_EndGPURenderPass(pass);
    }

    void overlay(const Overlay& o) {
        const Uint32 w=outW,h=outH;
        if(!o.label && !o.fps && !o.help && !o.compare)return;
        ImGui_ImplSDLGPU3_NewFrame();ImGui_ImplSDL3_NewFrame();
        ImGui::GetIO().DisplaySize=ImVec2(float(w),float(h));
        ImGui::GetIO().DisplayFramebufferScale=ImVec2(1,1);
        ImGui::NewFrame();
        auto d=ImGui::GetForegroundDrawList();
        float k=std::clamp(h/720.f,.62f,3.f);
        const auto white=IM_COL32(238,246,244,255),ice=IM_COL32(124,225,221,255);
        auto card=[&](float x,float y,float width,float height){
            d->AddRectFilled({x,y},{x+width*k,y+height*k},IM_COL32(5,14,20,210),2*k);
            d->AddRectFilled({x,y},{x+2*k,y+height*k},ice);
        };
        auto text=[&](float x,float y,float size,const char *s,ImU32 color){
            d->AddText(ImGui::GetFont(),size*k,{x,y},color,s);
        };
        if(o.label){
            card(26*k,h-103*k,410,76);
            text(40*k,h-93*k,13,"REBORN ENGINE   /   MERIDIAN",ice);
            text(40*k,h-75*k,21,o.label,white);
            text(40*k,h-49*k,14,o.detail,white);
        }
        if(o.fps!=0){
            char line[100];
            card(w-254*k,26*k,228,54);
            if(o.fps<0)snprintf(line,sizeof line,"MEASURING");
            else snprintf(line,sizeof line,"%.1f FPS   %.2f ms",o.fps,o.frameMs);
            text(w-240*k,34*k,17,line,white);
            snprintf(line,sizeof line,"VULKAN   %ux%u / %ux%u",this->w,this->h,w,h);
            text(w-240*k,57*k,13,line,ice);
        }
        if(o.compare){
#ifdef REBORN_GAME_FACILITY
            text(w*.5f-100*k,30*k,16,"STAGE 6",white);
#else
            text(w*.5f-100*k,30*k,16,"DIRECT",white);
#endif
            text(w*.5f+20*k,30*k,16,"REBORN",ice);
        }
        if(o.help){
            card(26*k,26*k,318,220);
            text(40*k,37*k,17,o.explore?"FREE CAMERA":o.paused?"PAUSED":"SHOWCASE",ice);
            text(40*k,66*k,15,"TAB     Explore / rejoin\nWASD    Move     Q E   Height\nMOUSE   Look     F     Flashlight\nO       Operate gate in free camera\nSPACE   Pause    R     Restart\n< >     Seek     C     Compare\nL       Labels   P     Performance\nU       Native resolution\nF11     Screen   F12   Save PNG\nH       Help     ESC   Exit",white);
        }
        ImGui::Render();
        auto data=ImGui::GetDrawData();
        ImGui_ImplSDLGPU3_PrepareDrawData(data,cmd);
        auto pass=begin(final,nullptr,true);
        ImGui_ImplSDLGPU3_RenderDrawData(data,cmd,pass);
        SDL_EndGPURenderPass(pass);
    }
    void capture(const char *path){
        SDL_GPUTransferBufferCreateInfo bi{SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD,w*h*4,0};
        auto tb=check(SDL_CreateGPUTransferBuffer(dev,&bi),"capture buffer");
        SDL_GPUTextureRegion region{};region.texture=final;region.w=w;region.h=h;region.d=1;
        SDL_GPUTextureTransferInfo dest{tb,0,w,h};
        auto cp=SDL_BeginGPUCopyPass(cmd);
        SDL_DownloadFromGPUTexture(cp,&region,&dest);
        SDL_EndGPUCopyPass(cp);
        auto fence=SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);cmd=nullptr;
        check(fence,"capture fence");
        check(SDL_WaitForGPUFences(dev,true,&fence,1),"capture wait");
        SDL_ReleaseGPUFence(dev,fence);
        auto pixels=check(SDL_MapGPUTransferBuffer(dev,tb,false),"capture map");
        auto surf=check(SDL_CreateSurfaceFrom(w,h,SDL_PIXELFORMAT_RGBA32,pixels,w*4),"capture surface");
        bool ok=SDL_SavePNG(surf,path);
        SDL_DestroySurface(surf);
        SDL_UnmapGPUTransferBuffer(dev,tb);SDL_ReleaseGPUTransferBuffer(dev,tb);
        check(ok,"PNG write");
    }
    void draw(const Scene& s,const Mesh& mesh,const Overlay& o,const char *path){
        if(offline)retire(queued[next]);
        cmd=check(SDL_AcquireGPUCommandBuffer(dev),"frame command");
        Uint32 x,y;Texture *swap=nullptr;
        if(!offline){
            check(SDL_WaitAndAcquireGPUSwapchainTexture(cmd,window,&swap,&x,&y),"swapchain");
            if(!swap){SDL_SubmitGPUCommandBuffer(cmd);cmd=nullptr;return;}
        }else{
            int width,height;
            check(SDL_GetWindowSizeInPixels(window,&width,&height),"window pixels");
            x=width;y=height;
        }
        // Presentation and the UI always use the window's pixel grid.
        // Bound interactive shading on high DPI displays. Offline captures
        // and benchmark runs keep the requested size, even when animated.
        float scale=(!offline && !o.native && !path)
            ? std::min(1.f,sqrtf((1920.f*1080.f)/(float(x)*y))) : 1.f;
        Uint32 sw=std::max(1u,Uint32(lroundf(x*scale))),sh=std::max(1u,Uint32(lroundf(y*scale)));
        if(x!=outW||y!=outH||sw!=w||sh!=h){
            resize(sw,sh,x,y);
            SDL_Log("MERIDIAN scene %ux%u / display %ux%u",w,h,x,y);
        }
        upload(moving,mesh);
        Frame f{};
        f.lamp=lens({s.lamp,s.aim,82},1,false,true);
        f.shaft=lens({s.shaft,s.shaftAim,88},1,false,true);
        f.event={s.time,s.beam,s.steam,s.finale};
        float split=o.compare?w*.5f:0;
        if(s.lights.size()>16)throw std::runtime_error("Native light capacity exceeded");
        f.circuit={float(s.lights.size()),split,s.door,s.emergency};
        f.filter={0,1.f/shadowSize,tanf(41*.017453293f),0};
        std::copy(s.lights.begin(),s.lights.end(),f.sources);
        SDL_EndGPURenderPass(begin(zero));
        f.camera=f.shaft;geometry(f,nullptr,shaft);
#ifdef REBORN_GAME_FACILITY
        f.filter.w=1;
        gameWorld(s,mesh);
#else
        f.camera=f.lamp;geometry(f,nullptr,shadow);
#endif
        f.camera=lens(s.view,float(w)/h,true);geometry(f,mirror,mirrorZ);
        f.camera=lens(s.view,float(w)/h);
#ifndef REBORN_GAME_FACILITY
        geometry(f,scene,depth);
#endif
        f.circuit.w=float(int(o.dry)+2*int(o.clear));
        screen(volumePass,volume,{depth,shadow,shaft},f);
        screen(fogPass,exposed,{scene,depth,mirror,volume},f);
        V4 rect{0,0,float(w),float(h)};
        struct Glow {V4 rect,page;};
        screen(glowPass,halo[0],{exposed,zero,zero},Glow{rect,{}});
        screen(glowPass,halo[1],{halo[0],zero,zero},Glow{});
        screen(glowPass,halo[2],{halo[1],zero,zero},Glow{});
        screen(displayPass,graded,{exposed,halo[0],halo[2],zero,zero,zero},
               Display{rect,1,0,0,0,float(w),float(h),2.35f,9});
        screen(finishPass,final,{graded,exposed},V4{o.compare?outW*.5f:0,s.fade,0,0});
        overlay(o);
        if(swap){
            SDL_GPUBlitInfo blit{};
            blit.source.texture=final;blit.destination.texture=swap;
            blit.source.w=blit.destination.w=outW;blit.source.h=blit.destination.h=outH;
            blit.load_op=SDL_GPU_LOADOP_DONT_CARE;blit.filter=SDL_GPU_FILTER_NEAREST;
            SDL_BlitGPUTexture(cmd,&blit);
        }
        if(path)capture(path);
        else if(offline){
            queued[next]=SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);cmd=nullptr;
            check(queued[next],"GPU fence"); next^=1;
        }else {bool ok=SDL_SubmitGPUCommandBuffer(cmd);cmd=nullptr;check(ok,"submit");}
    }
};

NativeScene::NativeScene(SDL_Window *w,const Mesh& fixed,bool off):r(new Impl) {
    try {r->init(w,fixed,off);} catch(...){delete r; throw;}
}
NativeScene::~NativeScene(){delete r;}
void NativeScene::wait(){for(auto& f:r->queued)r->retire(f);}
void NativeScene::draw(const Scene& scene,const Mesh& m,const Overlay& o,const char *path){
    r->draw(scene,m,o,path);
}
}
