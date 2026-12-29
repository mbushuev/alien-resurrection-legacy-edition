#include "facility.h"
#include "imgui_impl_sdl3.h"
#include <cstdio>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <cstdlib>
#include <memory>
#include <cstring>

namespace {
using namespace meridian;
namespace fs=std::filesystem;
struct Options {
    int w=1280,h=720,fps=30;
    float start=0,end=duration;
    bool reverse=false,explore=false,once=false,benchmark=false,fullscreen=false,mute=false,stills=false,test=false,run=false;
    Overlay hud;
    fs::path capture;
};
const char *usage=R"(Reborn Engine / MERIDIAN
RebornShowcase [--showcase | --explore] [--once] [--start S] [--size 1920x1080] [--fullscreen]
               [--labels] [--performance] [--compare] [--mute] [--native]
               [--look-back] [--dry] [--clear-air]
               [--capture NEW_DIR --fps 30 --end S | --stills NEW_DIR]
RebornShowcase --benchmark [--size 1280x720]
RebornShowcase --self-test
Space pause | Tab explore / rejoin | WASD + mouse + QE | F light | O gate | R restart
Left / right seek | L labels | P metrics | C compare | U native | F11 fullscreen | F12 PNG | H help | Esc exit
)";
void require(bool ok,const char *why){
    if(!ok)throw std::runtime_error(why);
}
float number(const char *v){
    char *tail=nullptr;
    float n=strtof(v,&tail);
    require(tail!=v && !*tail && std::isfinite(n),"Invalid numeric argument");
    return n;
}
int integer(const char *v,int lo,int hi){
    float n=number(v);require(n>=lo && n<=hi && n==floorf(n),"Integer argument out of range");return int(n);
}
Options options(int argc,char **argv) {
    Options o;
    for(int i=1;i<argc;i++){
        std::string a=argv[i];
        auto value=[&](){require(i+1<argc,"Missing option value");return argv[++i];};
        if(a=="--benchmark")o.benchmark=true;
        else if(a=="--self-test")o.test=true;
        else if(a=="--size"){
            std::string s=value();auto x=s.find('x');require(x!=s.npos,"Expected WIDTHxHEIGHT");
            o.w=integer(s.substr(0,x).c_str(),320,8192);o.h=integer(s.substr(x+1).c_str(),180,8192);
        }else{
            o.run=true;
            if(a=="--showcase")continue;
            if(a=="--explore"){o.explore=true;continue;}
            if(a=="--once"){o.once=true;continue;}
            if(a=="--capture" || a=="--stills"){
                require(o.capture.empty(),"Choose one capture mode");
                o.capture=fs::u8path(value());o.stills=a=="--stills";
                require(!o.capture.empty(),"Empty capture path");
            }else if(a=="--start")o.start=number(value());
            else if(a=="--end")o.end=number(value());
            else if(a=="--fps")o.fps=integer(value(),1,120);
            else if(a=="--fullscreen")o.fullscreen=true;
            else if(a=="--native")o.hud.native=true;
            else if(a=="--look-back")o.reverse=true;
            else if(a=="--dry")o.hud.dry=true;
            else if(a=="--clear-air")o.hud.clear=true;
            else if(a=="--mute")o.mute=true;
            else if(a=="--compare")o.hud.compare=true;
            else if(a=="--labels")o.hud.label="";
            else if(a=="--performance")o.hud.fps=1;
            else if(a=="--help"){puts(usage);std::exit(0);}
            else throw std::runtime_error("Unknown option: "+a);
        }
    }
    require(!o.benchmark || !(o.run||o.test),"Benchmark accepts only --size");
    require(!o.explore || o.capture.empty(),"Capture requires the directed camera");
    require(o.start>=0 && o.start<o.end && o.end<=duration,"Range must be within 0..120 seconds");
    return o;
}
struct Playback {
    bool paused=false,free=false,torch=true;
    float open=0;
    int overrideGate=-1;
    float gate() const {return overrideGate<0?environment(float(world),camera).door:open;}
    void trigger(){
        if(!free)return;
        open=gate();
        overrideGate=open<.5f?1:0;
    }
    double t=0,world=0;
    Camera camera{};
    void seek(double time){
        overrideGate=-1;
        world=t=std::clamp(time,0.,double(duration));camera=track(float(t));
    }
    void toggle(){
        free=!free;
        if(free){
            torch=environment(float(world),camera).beam>.01f;
            paused=false;
        }else seek(t);
    }
    void turn(float x,float y){
        if(!free||paused)return;
        float yaw=atan2f(camera.forward.x,camera.forward.z)+x*.0023f;
        float pitch=std::clamp(asinf(camera.forward.y)-y*.0023f,-1.51f,1.51f);
        camera.forward={sinf(yaw)*cosf(pitch),sinf(pitch),cosf(yaw)*cosf(pitch)};
    }
    void step(double dt,const bool *keys){
        if(paused)return;
        if(!free){seek(t+dt);return;}
        world+=dt;
        if(overrideGate>=0){
            float step=float(dt)*.34f;
            open=std::clamp(open+(overrideGate?step:-step),0.f,1.f);
            if(fabsf(camera.eye.z-32.f)<.65f)
                open=std::max(open,std::min(1.f,(fabsf(camera.eye.x)+.26f)/2.24f));
        }
        auto axis=[&](SDL_Scancode a,SDL_Scancode b){return float(int(keys[a])-int(keys[b]));};
        Vec move=camera.forward*axis(SDL_SCANCODE_W,SDL_SCANCODE_S)+
            camera.right()*axis(SDL_SCANCODE_D,SDL_SCANCODE_A)+Vec{0,axis(SDL_SCANCODE_E,SDL_SCANCODE_Q),0};
        Vec p=camera.eye+move.unit()*float(std::min(.06,dt)*(keys[SDL_SCANCODE_LSHIFT]?5:2.4));
        p.z=std::clamp(p.z,-3.4f,51.25f);
        float bound=p.z<32.7f?2.66f:7.1f;
        p.x=std::clamp(p.x,-bound,bound);
        p.y=std::clamp(p.y,.18f,p.z<32.7f?4.03f:10.f);
        if(fabsf(p.z-32)<.65f && fabsf(p.x)+.24f>2.24f*gate())
            p.z=camera.eye.z;
        camera.eye=p;
    }
    Scene state()const{
        auto s=environment(float(world),camera);
        if(free){
            s.beam=torch?1.f:0.f;s.aim=camera.forward;
            if(overrideGate>=0)s.door=open;
        }else{
            float fade=std::clamp(float(std::min(t/1.45,(duration-t)/2.45)),0.f,1.f);
            s.fade=fade*fade*(3-2*fade);
        }
        return s;
    }
};
int selfTest(){
    bool keys[SDL_SCANCODE_COUNT]{};
    Playback player; player.seek(36);
    const auto original=player.camera;
    player.paused=true; player.step(3,keys);player.turn(35,12);
    require(player.t==36 && player.world==36 && (player.camera.eye-original.eye).length()==0,"Pause drift");
    player.toggle();
    require(player.free && (player.camera.forward-original.forward).length()==0,"Entry cut");
    keys[SDL_SCANCODE_W]=true;player.turn(35,12);player.step(.04,keys);
    require((player.camera.eye-original.eye).length()>.05f && player.t==36 && player.world>36,"Explore");
    player.trigger();
    player.step(.45,keys);
    require(player.state().door>.1f,"Manual gate");
    player.toggle();
    require(!player.free && player.world==36 && (player.camera.eye-original.eye).length()==0,"Rejoin");
    require(environment(84,original).door==0 && environment(94,original).door==1,"Door timing");
    require(burst(62.1f)>0.99f && burst(61.8f)<.01f,"Arc timing");
    auto last=track(0);
    float speed=0,angular=0;
    for(int i=0;i<=int(duration*120);i++){
        auto c=track(i/120.f);
        auto s=environment(i/120.f,c);
        require(std::isfinite(c.eye.x+c.eye.y+c.eye.z) && fabsf(c.forward.length()-1)<.0001f,"Invalid pose");
        require(c.eye.y>.32f && c.eye.y<4 && fabsf(c.eye.x)<1.9f,"Outside path");
        if(fabsf(c.eye.z-32)<.9f)require(s.door>.99f,"Camera inside gate");
        require(s.lights.size()<=16,"Lighting overflow");
        speed=std::max(speed,(c.eye-last.eye).length()*120);
        angular=std::max(angular,(c.forward-last.forward).length()*120);
        last=c;
    }
    require(speed<1.8f && angular<1.6f,"Discontinuous camera");
    for(int i=0;i<benchmarkFrames;i++){
        auto a=benchmark(i);
        track(float(i%120));environment(86.1f,last);
        auto b=benchmark(i);
        require(a.view.eye.x==b.view.eye.x && a.time==b.time && a.arc==b.arc &&
                a.view.forward.x==b.view.forward.x && a.lights.size()==b.lights.size(),"State leaked into benchmark");
    }
    printf("14401 poses / peak %.3f m/s, %.3f rad/s / %d benchmark samples OK\n",speed,angular,benchmarkFrames);
    return 0;
}
double now(){return SDL_GetTicksNS()*1.e-9;}
int run(const Options& o,SDL_Window *win){
    bool batch=!o.capture.empty(),off=batch||o.benchmark;
    Mesh fixed,moving;architecture(fixed);
    NativeScene renderer(win,fixed,off);
    if(o.benchmark){
        // Fixed world samples and resolution only. Finish setup before timing.
        for(int i=0;i<12;i++){
            auto s=benchmark(i);
            machinery(moving,s);renderer.draw(s,moving,{},nullptr);
        }
        renderer.wait();
        double start=now();
        for(int i=0;i<benchmarkFrames;i++){
            SDL_Event e;
            while(SDL_PollEvent(&e))if(e.type==SDL_EVENT_QUIT)return 2;
            auto s=benchmark(i);
            machinery(moving,s);renderer.draw(s,moving,{},nullptr);
        }
        renderer.wait();
        double elapsed=now()-start;
        printf("Benchmark: %d frames in %.3f s, %.2f fps at %dx%d\n",
               benchmarkFrames,elapsed,benchmarkFrames/elapsed,o.w,o.h);
        return 0;
    }
    Soundscape sound;if(!o.mute&&!off)sound.open();
    if(batch)require(fs::create_directories(o.capture),"Capture needs a new directory");
    Playback playback;playback.seek(o.start);
    if(o.explore){playback.toggle();playback.torch=true;SDL_SetWindowRelativeMouseMode(win,true);}
    constexpr float stills[]={4,13,18,27,34,38,46,50,55.4f,62.2f,65.58f,73,79,84,89,94,101,108,111.32f,119};
    int count=o.stills?int(std::size(stills)):int(ceil((double(o.end)-o.start)*o.fps-1.e-5));
    Overlay ui=o.hud;
    bool labels=ui.label!=nullptr,perf=ui.fps>0,first=true;
    double begin=now(),last=begin,report=begin;
    int sample=0,frame=0;float fps=0;
    while(true){
        bool shot=false;
        SDL_Event e;
        while(SDL_PollEvent(&e)){
            if(e.type==SDL_EVENT_QUIT)return off?2:0;
            if(off)continue;
            ImGui_ImplSDL3_ProcessEvent(&e);
            if(e.type==SDL_EVENT_MOUSE_MOTION)playback.turn(e.motion.xrel,e.motion.yrel);
            if(e.type!=SDL_EVENT_KEY_DOWN||e.key.repeat)continue;
            switch(e.key.key){
            case SDLK_ESCAPE:return 0;
            case SDLK_H:ui.help=!ui.help;break;
            case SDLK_P:perf=!perf;break;
            case SDLK_C:ui.compare=!ui.compare;break;
            case SDLK_L:labels=!labels;break;
            case SDLK_R:playback={};playback.seek(0);break;
            case SDLK_TAB:playback.toggle();break;
            case SDLK_O:playback.trigger();break;
            case SDLK_F:playback.torch=!playback.torch;break;
            case SDLK_SPACE:playback.paused=!playback.paused;break;
            case SDLK_LEFT:case SDLK_RIGHT:
                playback.free=false;playback.seek(playback.t+(e.key.key==SDLK_LEFT?-5:5));break;
            case SDLK_U:ui.native=!ui.native;break;
            case SDLK_F11:SDL_SetWindowFullscreen(win,!(SDL_GetWindowFlags(win)&SDL_WINDOW_FULLSCREEN));break;
            case SDLK_F12:shot=true;break;
            }
            SDL_SetWindowRelativeMouseMode(win,playback.free&&!playback.paused);
        }
        double current=now(),dt=current-last;last=current;
        if(current-report>=.35){fps=float(sample/(current-report));report=current;sample=0;}
        if(batch)playback.seek(o.stills?stills[frame]:double(o.start)+frame/double(o.fps));
        else if(!off){
            playback.step(first?0:dt,SDL_GetKeyboardState(nullptr));
            if(playback.t>=o.end && !playback.free&&!playback.paused){
                if(o.once)break;
                playback.seek(o.start);
            }
        }
        Scene s=playback.state();
        if(o.reverse && !playback.free){
            s.view.forward=s.view.forward*(-1.f);
            s.lamp=s.view.eye;s.aim=s.view.forward;s.beam=1;
        }
        const auto& beat=chapter(float(playback.t));
        if(o.once && (!frame || playback.t-dt<beat.start)) {
            SDL_Log("t=%.2f  %s  frame=%d",playback.t,beat.label,frame);
        }
        ui.label=labels?(playback.free?"FREE CAMERA":beat.label):nullptr;
        ui.detail=playback.free?"WASD   /   QE   /   F lamp   /   O gate":beat.detail;
        ui.explore=playback.free;ui.paused=playback.paused;
        ui.fps=perf?(fps>0?fps:-1.f):0;ui.frameMs=fps>0?1000.f/fps:0;
        machinery(moving,s);
        std::string path;
        if(shot||batch){
            char name[120];
            if(batch)snprintf(name,sizeof name,"frame_%06d.png",frame);
            else snprintf(name,sizeof name,"Meridian_%llu.png",(unsigned long long)SDL_GetTicksNS());
            auto dest=o.capture/name;
            require(!fs::exists(dest),"Capture already exists");
            auto space=fs::space(batch?o.capture:fs::current_path());
            require(space.available>512ull*1024*1024,"Stopped capture with less than 512 MiB free");
            auto utf=dest.u8string();
            path.assign(utf.begin(),utf.end());
            if(o.stills||shot)printf("%s %.3fs\n",name,s.time);
        }
        sound.pump(s,playback.paused);
        renderer.draw(s,moving,ui,path.empty()?nullptr:path.c_str());
        if(first && !off)last=report=now();
        first=false;sample++;frame++;
        if(off && frame>=count)break;
    }
    renderer.wait();
    double elapsed=now()-begin;
    SDL_SetWindowRelativeMouseMode(win,false);
    printf("%d frames in %.3f s, %.2f fps (%s)\n",frame,elapsed,frame/elapsed,batch?"capture":"showcase");
    return 0;
}
}

#ifdef REBORN_GAME_FACILITY
extern "C" int facility_run(int argc,char **argv){
#else
int main(int argc,char **argv){
#endif
    try {
        auto o=options(argc,argv);
        if(o.test)return selfTest();
        if(!SDL_Init(SDL_INIT_VIDEO))throw std::runtime_error(SDL_GetError());
        Uint64 flags=(o.benchmark||!o.capture.empty())?SDL_WINDOW_HIDDEN:SDL_WINDOW_RESIZABLE;
        if(o.fullscreen && o.capture.empty())flags|=SDL_WINDOW_FULLSCREEN;
#ifdef REBORN_GAME_FACILITY
        const char *caption="Alien Resurrection: Reborn  /  MERIDIAN     [H] controls";
#else
        const char *caption="Reborn Engine  /  MERIDIAN     [H] controls";
#endif
        SDL_Window *w=SDL_CreateWindow(caption,o.w,o.h,flags);
        require(w!=nullptr,SDL_GetError());
        int rc=run(o,w);
        SDL_DestroyWindow(w); SDL_Quit();return rc;
    }catch(const std::exception& e){fprintf(stderr,"MERIDIAN: %s\n",e.what());SDL_Quit();return 1;}
}
