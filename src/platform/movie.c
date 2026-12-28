/* Optional, local-only FMV presentation. The guest continues to run its own
 * MDEC, XA, events and skip handlers. No replacement can hold up a scene
 * change or supply code, paths or control messages to the game. */
#include "movie.h"
#include "psx.h"
#include "iso.h"
#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

static struct Clip { int id; Uint32 start, count; } clips[] = {
    {0,0,0}, {1,0,0}, {2,0,0}, {3,0,0}, {20,0,0}, {30,0,0}, {40,0,0}
};
static int current = -1;
static bool ready;

enum { RING = 4, AUDIO_RATE = 48000, SAMPLES = AUDIO_RATE / 60,
       MAX_QUEUE_BYTES = AUDIO_RATE * 2 * sizeof(Sint16) / 5,
       START_TIMEOUT_MS = 3000 };
typedef struct {
    Uint8 *pixels;
    Sint16 pcm[SAMPLES*2];
} Frame;
static struct {
    SDL_Process *video, *sound;
#ifdef _WIN32
    HANDLE video_pipe;
#endif
    SDL_Thread *reader;
    SDL_AtomicInt quit, eof;
    SDL_Semaphore *space, *data;
    SDL_GPUDevice *dev;
    SDL_GPUTexture *texture;
    SDL_GPUTransferBuffer *upload;
    SDL_AudioStream *audio;
    Frame ring[RING];
    int w,h;
    unsigned frames, fields, skipped_audio;
    Uint64 start_ms;
    bool active;
} player;

void movie_init(void) {
    for (size_t i = 0; i < SDL_arraysize(clips); ++i) {
        char name[32];
        Uint32 size;
        SDL_snprintf(name,sizeof name,"MOVIE/%d.STR",clips[i].id);
        if (iso_find(name,&clips[i].start,&size))
            clips[i].count = (size+2047)/2048;
    }
    ready = true;
    atexit(movie_stop);
}

bool movie_wide(void) {
    return current == 1 || current == 2 || current == 3 || current == 30 || current == 40;
}
bool movie_inset(void) { return current == 20; }
bool movie_external(void) { return player.active; }

static size_t read_up_to(SDL_IOStream *s, void *dst, size_t count) {
    Uint8 *p = dst;
    while (count && !SDL_GetAtomicInt(&player.quit)) {
#ifdef _WIN32
        if (!s) {
            DWORD avail, got;
            if (!PeekNamedPipe(player.video_pipe,NULL,0,NULL,&avail,NULL)) break;
            if (!avail) { SDL_Delay(1); continue; }
            if (!ReadFile(player.video_pipe,p,SDL_min(avail,count),&got,NULL) || !got) break;
            p += got;
            count -= got;
            continue;
        }
#endif
        size_t n = SDL_ReadIO(s,p,count);
        if (!n) {
            if (SDL_GetIOStatus(s) != SDL_IO_STATUS_NOT_READY) break;
            SDL_Delay(0);
        }
        p += n;
        count -= n;
    }
    return (size_t)(p - (Uint8 *)dst);
}

static bool read_bytes(SDL_IOStream *s, void *dst, size_t count) {
    return read_up_to(s,dst,count) == count;
}

/* The video pipe owns the timeline. Keep complete stereo samples in a
 * short final packet, then replace the rest with silence on every reuse. */
static bool read_audio(SDL_IOStream *stream, Frame *f) {
    size_t n = stream ? read_up_to(stream,f->pcm,sizeof f->pcm) : 0;
    if (n == sizeof f->pcm) return true;
    n -= n % (2 * sizeof(Sint16));
    SDL_memset((Uint8 *)f->pcm+n,0,sizeof f->pcm-n);
    return false;
}

static bool line(SDL_IOStream *s, char *buf, int cap) {
    for (int i = 0; i < cap-1; ++i) {
        if (!read_bytes(s,buf+i,1)) return false;
        if (buf[i] == '\n') { buf[i] = 0; return true; }
    }
    return false;
}

/* YUV4MPEG carries dimensions and frame boundaries with ~38% of RGBA's
 * pipe bandwidth. Never queue more than four A/V pairs. */
static int SDLCALL decode(void *unused) {
    (void)unused;
#ifdef _WIN32
    SDL_IOStream *v = NULL; /* large native video pipe */
#else
    SDL_IOStream *v = SDL_GetProcessOutput(player.video);
    if (!v) { SDL_SetAtomicInt(&player.eof,1); return 0; }
#endif
    SDL_IOStream *a = SDL_GetProcessOutput(player.sound);
    char header[512];
    int w,h;
    Uint8 *yuv = NULL;
    if (!line(v,header,sizeof header) ||
        sscanf(header,"YUV4MPEG2 W%d H%d",&w,&h) != 2 || w < 2 || h < 2 ||
        (w|h)&1 || w > 3840 || h > 2160) goto done;
    player.w = w;
    player.h = h;
    yuv = SDL_malloc(w*h*3/2);
    for (unsigned i = 0; yuv; ++i) {
        SDL_WaitSemaphore(player.space);
        if (SDL_GetAtomicInt(&player.quit)) break;
        Frame *f = &player.ring[i%RING];
        if (!f->pixels) f->pixels = SDL_malloc(w*h*4);
        if (!f->pixels || !line(v,header,sizeof header) || strncmp(header,"FRAME",5) ||
            !read_bytes(v,yuv,w*h*3/2) ||
            !SDL_ConvertPixels(w,h,SDL_PIXELFORMAT_IYUV,yuv,w,SDL_PIXELFORMAT_RGBA32,f->pixels,w*4))
            break;
        if (!read_audio(a,f) && a) {
            if (!SDL_GetAtomicInt(&player.quit))
                LOGI("movie","Audio ended at packet %u, padding with silence",i);
            a = NULL;
        }
        if (SDL_GetAtomicInt(&player.quit)) break;
        SDL_SignalSemaphore(player.data);
    }
done:
    SDL_free(yuv);
    SDL_SetAtomicInt(&player.eof,1);
    return 0;
}

static void close_clip(void);

/* The loader ignores START before its minimum logo duration. Request its
 * normal exit path (SLUS GP+64) on a fresh PC skip, only in that player. */
void movie_skip_intro(void) {
    const Module *m = module_current();
    if (g_region != REGION_USA || current < 0 || current > 2 || !m ||
        strcmp(m->name,"SLUS_006.33") || mem_r32(0x11684)!=0xa3820064u) return;
    mem_w8(0x205cc,1);
    LOGI("movie","skip %d",current);
    if (player.active) close_clip();
}

static void end_decoder(SDL_Process *proc) {
    if (!proc) return;
    if (!SDL_WaitProcess(proc,false,NULL)) {
        SDL_KillProcess(proc,true);
        SDL_WaitProcess(proc,true,NULL);
    }
    SDL_DestroyProcess(proc);
}

static void close_clip(void) {
    if (player.active) {
        LOGI("movie","%d external frames %u, %llu ms",current,player.frames,
             (unsigned long long)(SDL_GetTicks()-player.start_ms));
        if (player.skipped_audio)
            LOGI("movie","%d skipped %u audio packets at queue limit",current,player.skipped_audio);
        if (player.audio) {
            SDL_AudioSpec spec = {SDL_AUDIO_S16,2,44100};
            SDL_ClearAudioStream(player.audio);
            SDL_SetAudioStreamFormat(player.audio,&spec,NULL);
        }
    }
    SDL_SetAtomicInt(&player.quit,1);
    if (player.space) SDL_SignalSemaphore(player.space);
    if (player.reader) SDL_WaitThread(player.reader,NULL);
#ifdef _WIN32
    if (player.video_pipe) CloseHandle(player.video_pipe);
#endif
    end_decoder(player.video);
    end_decoder(player.sound);
    if (player.space) SDL_DestroySemaphore(player.space);
    if (player.data) SDL_DestroySemaphore(player.data);
    for (int i=0; i<RING; ++i) SDL_free(player.ring[i].pixels);
    if (player.texture) SDL_ReleaseGPUTexture(player.dev,player.texture);
    if (player.upload) SDL_ReleaseGPUTransferBuffer(player.dev,player.upload);
    SDL_zero(player);
}

void movie_stop(void) {
    if (player.active) close_clip();
    current = -1;
}

static SDL_Process *spawn(const char *tool,const char *path,bool audio) {
    const char *args[] = {tool,"-nostdin","-v","error","-protocol_whitelist","file,pipe",
        "-threads","4","-i",path,"-map",audio?"0:a:0":"0:v:0",
        audio?"-ac":"-vf",audio?"2":"fps=60",
        audio?"-ar":"-pix_fmt",audio?"48000":"yuv420p",
        "-f",audio?"s16le":"yuv4mpegpipe","pipe:1",NULL};
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props,SDL_PROP_PROCESS_CREATE_ARGS_POINTER,(void *)args);
    SDL_SetNumberProperty(props,SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER,SDL_PROCESS_STDIO_APP);
    SDL_SetNumberProperty(props,SDL_PROP_PROCESS_CREATE_STDERR_NUMBER,SDL_PROCESS_STDIO_NULL);
#ifdef _WIN32
    /* Small default process pipes spend most of a 2K frame switching
     * threads on Windows. SDL accepts a redirected native HANDLE. */
    SDL_IOStream *redirect = NULL;
    HANDLE writer = NULL;
    if (!audio) {
        if (!CreatePipe(&player.video_pipe,&writer,NULL,8*1024*1024) ||
            !(redirect=SDL_IOFromDynamicMem()) ||
            !SDL_SetPointerProperty(SDL_GetIOProperties(redirect),SDL_PROP_IOSTREAM_WINDOWS_HANDLE_POINTER,writer)) {
            if (writer) CloseHandle(writer);
            if (redirect) SDL_CloseIO(redirect);
            SDL_DestroyProperties(props);
            return NULL;
        }
        SDL_SetNumberProperty(props,SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER,SDL_PROCESS_STDIO_REDIRECT);
        SDL_SetPointerProperty(props,SDL_PROP_PROCESS_CREATE_STDOUT_POINTER,redirect);
    }
#endif
    SDL_Process *proc = SDL_CreateProcessWithProperties(props);
#ifdef _WIN32
    if (redirect) SDL_CloseIO(redirect);
    if (writer) CloseHandle(writer);
#endif
    SDL_DestroyProperties(props);
    return proc;
}

static bool next_frame(int timeout) {
    Uint64 until = SDL_GetTicks()+timeout;
    do {
        if (SDL_WaitSemaphoreTimeout(player.data,3)) return true;
    } while (!SDL_GetAtomicInt(&player.eof) && SDL_GetTicks()<until);
    return SDL_TryWaitSemaphore(player.data);
}

static bool open_clip(SDL_GPUDevice *dev, SDL_AudioStream *audio, const char *path) {
    char tool[2048];
    const char *exe = SDL_getenv("REBORN_FFMPEG");
    if (!exe || !*exe) {
#ifdef _WIN32
        SDL_snprintf(tool,sizeof tool,"%stools/ffmpeg.exe",SDL_GetBasePath());
#else
        SDL_snprintf(tool,sizeof tool,"%stools/ffmpeg",SDL_GetBasePath());
#ifdef __linux__
        if (!SDL_GetPathInfo(tool,NULL))
            SDL_strlcpy(tool,"/usr/bin/ffmpeg",sizeof tool);
#endif
#endif
        exe = tool;
    }
    if (!SDL_GetPathInfo(exe,NULL)) return false;
    player.dev = dev;
    player.audio = audio;
    player.space = SDL_CreateSemaphore(RING);
    player.data = SDL_CreateSemaphore(0);
    if (!player.space || !player.data ||
        !(player.video = spawn(exe,path,false)) || !(player.sound = spawn(exe,path,true)) ||
        !(player.reader = SDL_CreateThread(decode,"FMV",NULL)) || !next_frame(START_TIMEOUT_MS)) return false;
    SDL_GPUTextureCreateInfo tex = {.type=SDL_GPU_TEXTURETYPE_2D,
        .format=SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, .usage=SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width=player.w, .height=player.h, .layer_count_or_depth=1, .num_levels=1};
    SDL_GPUTransferBufferCreateInfo buf = {.usage=SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
                                           .size=player.w*player.h*4};
    player.texture = SDL_CreateGPUTexture(dev,&tex);
    player.upload = SDL_CreateGPUTransferBuffer(dev,&buf);
    if (!player.texture || !player.upload) return false;
    if (audio) {
        SDL_AudioSpec spec = {SDL_AUDIO_S16LE,2,AUDIO_RATE};
        SDL_ClearAudioStream(audio);
        if (!SDL_SetAudioStreamFormat(audio,&spec,NULL)) return false;
    }
    player.active = true;
    player.start_ms = SDL_GetTicks();
    LOGI("movie","%d external %dx%d 60 Hz stereo 48000",current,player.w,player.h);
    return true;
}

static bool submit(void) {
    if (player.frames && !next_frame(100)) return false;
    Frame *f = &player.ring[player.frames%RING];
    void *p = SDL_MapGPUTransferBuffer(player.dev,player.upload,true);
    if (!p) return false;
    SDL_memcpy(p,f->pixels,player.w*player.h*4);
    SDL_UnmapGPUTransferBuffer(player.dev,player.upload);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(player.dev);
    if (!cmd) return false;
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureTransferInfo src = {.transfer_buffer=player.upload};
    SDL_GPUTextureRegion dst = {.texture=player.texture,.w=player.w,.h=player.h,.d=1};
    SDL_UploadToGPUTexture(pass,&src,&dst,true);
    SDL_EndGPUCopyPass(pass);
    if (!SDL_SubmitGPUCommandBuffer(cmd)) return false;
    if (player.audio) {
        int queued = SDL_GetAudioStreamQueued(player.audio);
        if (queued < 0) return false;
        /* A temporary device backlog must not tear down the video. Drop
         * only this packet and keep consuming the paired frames in order. */
        if (queued > MAX_QUEUE_BYTES - (int)sizeof f->pcm)
            player.skipped_audio++;
        else if (!SDL_PutAudioStreamData(player.audio,f->pcm,sizeof f->pcm))
            return false;
    }
    SDL_SignalSemaphore(player.space);
    player.frames++;
    return true;
}

void movie_tick(SDL_GPUDevice *dev, SDL_AudioStream *audio, bool enabled, bool inset, bool turbo) {
    if (!ready || !dev || !enabled) { movie_stop(); return; }
    if (current >= 0 && movie_inset() != inset) movie_stop();
    Uint32 sector = cdrom_last_sector();
    for (size_t i=0; i<SDL_arraysize(clips); ++i) {
        Uint32 offset = sector-clips[i].start;
        if (offset >= clips[i].count || (clips[i].id==20) != inset) continue;
        if (current != clips[i].id) {
            movie_stop();
            current = clips[i].id;
            LOGI("movie","%d sector %u offset %u",current,sector,offset);
            /* A mid-movie state load keeps the original stream. */
            if (offset >= 24 || turbo || !SDL_GetBasePath()) break;
            for (int k=0; k<2; ++k) {
                char path[2048];
                SDL_snprintf(path,sizeof path,"%smovies/%d.%s",SDL_GetBasePath(),current,k?"mkv":"mp4");
                if (!SDL_GetPathInfo(path,NULL)) continue;
                if (open_clip(dev,audio,path)) break;
                close_clip();
                LOGW("movie","Cannot open %s, continuing with disc",path);
            }
        }
        break;
    }
    if (!player.active) return;
    /* The guest fields run at 59.83 Hz. Consume 60 evenly paired packets
     * per second without accumulating a multi-frame A/V offset. */
    unsigned due = 1u+(unsigned)((Uint64)player.fields++*PSX_NTSC_FRAME_CYCLES*60/PSX_CPU_HZ);
    while (player.frames < due) {
        if (turbo || !submit()) {
            LOGI("movie","%d returning to disc",current);
            close_clip();
            break;
        }
    }
}

bool movie_present(SDL_GPUCommandBuffer *cmd, SDL_GPUTexture *target, int width, int height) {
    if (!player.active || !player.frames) return false;
    int w = SDL_min(width,height*player.w/player.h);
    int h = SDL_min(height,width*player.h/player.w);
    bool inset = movie_inset();
    int sw=player.w, sh=player.h;
    if (inset) {
        /* Accept both native and centered pillarboxed scan files. */
        sw=SDL_min(player.w,player.h*6/5);
        sh=SDL_min(player.h,player.w*5/6);
        h=SDL_min(height,width*3/4)*2/3;
        w=h*6/5;
    }
    SDL_GPUBlitInfo blit = {
        .source={.texture=player.texture,.x=(player.w-sw)/2,.y=(player.h-sh)/2,.w=sw,.h=sh},
        .destination={.texture=target,.x=(width-w)/2,.y=(height-h)/2,.w=w,.h=h},
        .load_op=inset?SDL_GPU_LOADOP_LOAD:SDL_GPU_LOADOP_CLEAR,.clear_color={0,0,0,1},.filter=SDL_GPU_FILTER_LINEAR};
    SDL_BlitGPUTexture(cmd,&blit);
    return true;
}
