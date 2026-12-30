/* Launcher only. Each candidate gets the same disc boot, camera, actors
 * and particles. No guest RAM or renderer state leaks between trials. */
#pragma once
#include "graphics_tune.h"

struct GraphicsRun {
    enum Phase { Intro, Busy, Done, Error } phase = Intro;
    GraphicsSearch search = {};
    SDL_Process *child = nullptr;
    Uint64 started = 0;
    int width = 0, height = 0, trials = 0, scene = -1;
    float fraction = 0;
    bool wide = false;
    std::string scratch, buffer, device;

    void stop() {
        if (child) {
            int status;
            if (!SDL_WaitProcess(child, false, &status)) {
                SDL_KillProcess(child, true);
                SDL_WaitProcess(child, true, &status);
            }
            SDL_DestroyProcess(child);
            child = nullptr;
        }
        // Remove only an empty directory. Never traverse the profile.
        if (!scratch.empty()) SDL_RemovePath(scratch.c_str());
        scratch.clear();
    }

    void launch(const Settings &cfg) {
        phase = Error;
        const char *base = SDL_GetBasePath();
        if (!base) { stop(); return; }
        std::string exe = std::string(base) +
#if defined(_WIN32)
            ARLE_ID ".exe";
#elif defined(__APPLE__)
            "../MacOS/Alien Resurrection Reborn";
#else
            ARLE_ID;
#endif
#ifdef __APPLE__
        SDL_PathInfo info;
        if (!SDL_GetPathInfo(exe.c_str(),&info)) exe = std::string(base) + ARLE_ID;
#endif
        char shape[48], aspect[32], distance[16], fov[16];
        snprintf(shape,sizeof shape,"%d:%dx%d:%d",graphics_next(&search),width,height,wide ? 1 : 0);
        snprintf(aspect,sizeof aspect,"%d:%d",cfg.widescreen ? cfg.aspect_w : 4,cfg.widescreen ? cfg.aspect_h : 3);
        snprintf(distance,sizeof distance,"%d",cfg.view_distance);
        snprintf(fov,sizeof fov,"%d",cfg.fov);
        const char *argv[] = {exe.c_str(), "--headless", "--renderer", "hw",
            "--auriga-stress", "--graphics-sample", shape, "--disc", cfg.disc,
            "--save-dir", scratch.c_str(), "--gpu-driver", cfg.gpu_driver,
            "--rt-backend", cfg.rt_software ? "software" : "auto", "--aspect", aspect,
            "--view-distance", distance, "--fov", fov,
            "--scaler", scaler_names[cfg.video.scaler], "--downsample", downsample_names[cfg.video.downsample],
            "--audio-mode", cfg.audio_mode==2 ? "2" : cfg.audio_mode==1 ? "1" : "0",
            cfg.color_grading ? "--color-grading" : "--no-color-grading",
            cfg.lens_flares ? "--lens-flares" : "--no-lens-flares",
            cfg.hd_textures ? "--hd-textures" : nullptr, nullptr};
        SDL_PropertiesID props = SDL_CreateProperties();
        if (props && SDL_SetPointerProperty(props,SDL_PROP_PROCESS_CREATE_ARGS_POINTER,argv) &&
            SDL_SetNumberProperty(props,SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER,SDL_PROCESS_STDIO_APP) &&
            SDL_SetNumberProperty(props,SDL_PROP_PROCESS_CREATE_STDERR_NUMBER,SDL_PROCESS_STDIO_NULL))
            child = SDL_CreateProcessWithProperties(props);
        SDL_DestroyProperties(props);
        if (!child) { stop(); return; }
        ++trials;
        started = SDL_GetTicks();
        fraction = 0;
        scene = -1;
        buffer.clear();
        phase = Busy;
        SDL_Log("Graphics test %s", shape);
    }

    void begin(SDL_Window *window, const Settings &cfg, const char *path) {
        phase = Error;
        const SDL_DisplayMode *dm = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
        if (!dm) return;
        width = SDL_max(320,(int)SDL_roundf(dm->w * dm->pixel_density));
        height = SDL_max(200,(int)SDL_roundf(dm->h * dm->pixel_density));
        wide = cfg.color.mode != COLOR_SDR &&
            SDL_GetBooleanProperty(SDL_GetWindowProperties(window),SDL_PROP_WINDOW_HDR_ENABLED_BOOLEAN,false);
        int last = graphics_limit(width, height, cfg.widescreen ? cfg.aspect_w : 4,
                                              cfg.widescreen ? cfg.aspect_h : 3);
        search = {-1,last + 1,{}};
        std::string dir = std::string(path) + ".probe-" + std::to_string(SDL_GetTicksNS());
        SDL_PathInfo info;
        if (dir.size() >= 1000 || SDL_GetPathInfo(dir.c_str(),&info) || !SDL_CreateDirectory(dir.c_str())) return;
        scratch = dir;
        launch(cfg);
    }

    void read_output() {
        SDL_IOStream *pipe = SDL_GetProcessOutput(child);
        char bytes[256];
        while (pipe && buffer.size() < 4096) {
            size_t n = SDL_ReadIO(pipe,bytes,sizeof bytes);
            if (!n) break;
            buffer.append(bytes,n);
        }
        if (device.empty() && buffer.compare(0,7,"DEVICE ") == 0) {
            size_t end = buffer.find_first_of("\r\n");
            if (end != std::string::npos) device = buffer.substr(7,end-7);
        }
        size_t pos = buffer.rfind("SCENE ");
        int part, frame, duration;
        if (pos != std::string::npos && sscanf(buffer.c_str()+pos,"SCENE %d %d %d",&part,&frame,&duration)==3 &&
            (part==0 || part==1) && frame>0 && duration>=frame) {
            scene = part;
            fraction = (part + (float)frame/duration) * 0.5f;
        }
    }

    void poll(const Settings &cfg) {
        if (!child) return;
        read_output();
        int status;
        if (!SDL_WaitProcess(child,false,&status)) {
            if (SDL_GetTicks() - started > 180000 || buffer.size() >= 4096) {
                stop();
                phase = Error;
            }
            return;
        }
        read_output();
        SDL_DestroyProcess(child);
        child = nullptr;
        GraphicsResult r = {};
        size_t pos = buffer.rfind("RESULT ");
        if (status || pos == std::string::npos ||
            sscanf(buffer.c_str()+pos,"RESULT %d %d %d %d %d %d %d",
                   &r.tier,&r.msaa,&r.hardware,&r.frames,&r.mean_us,&r.p95_us,&r.worst_us)!=7 ||
            !graphics_record(&search,r)) {
            SDL_Log("Graphics test failed (%d)",status);
            stop();
            phase = Error;
            return;
        }
        SDL_Log("Graphics test tier %d MSAA %d HW %d frames %d mean %d p95 %d worst %d us",
                r.tier,r.msaa,r.hardware,r.frames,r.mean_us,r.p95_us,r.worst_us);
        if (graphics_next(&search) >= 0) launch(cfg);
        else {
            stop();
            phase = Done;
        }
    }
};
