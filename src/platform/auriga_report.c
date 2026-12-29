// Record the normal paced game loop. No waits, readbacks, sorting, file
// operations or allocations on the measured path. Rendering a contact sheet
// is a separate invocation, keyed to guest ticks rather than elapsed time.
#include "auriga_report.h"
#include "../runtime/auriga.h"
#include "../runtime/psx.h"
#include "../render/stage6_gpu.h"
#include "identity.h"
#include <inttypes.h>
#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int png_write_rgb(const char *, const uint8_t *, int, int);
const char *auriga_report_dir;
bool auriga_capture;

typedef struct {
    const char *shot;
    unsigned section, tick, lights, host_frame;
    uint64_t end, period, interval, submission_interval, work, present, thread;
    RenderPerf perf;
} Sample;

static Sample *frames;
static unsigned count, capacity, captured;
static uint64_t last_submit, launch;
static bool missing;

static FILE *report_file(const char *leaf) {
    char path[1400];
    if (snprintf(path,sizeof path,"%s/%s",auriga_report_dir,leaf)>=(int)sizeof path)
        fatal("AURIGA output path too long");
    FILE *stream=fopen(path,"w");
    if (!stream) fatal("AURIGA cannot create %s",path);
    return stream;
}
static void close_report(FILE *file) {
    if (ferror(file) || fclose(file)) fatal("AURIGA report write failed");
}
void auriga_report_start(void) {
    // Claim a fresh leaf directory exclusively. MinGW/MSVCRT does not
    // implement C11 exclusive-create mode in fopen.
#ifdef _WIN32
    if (_mkdir(auriga_report_dir)!=0)
#else
    if (mkdir(auriga_report_dir,0755)!=0)
#endif
        fatal("AURIGA needs a new output directory: %s",auriga_report_dir);
    capacity=auriga_total_ticks();
    if (!auriga_capture) {
        frames=calloc(capacity,sizeof *frames);
        if (!frames) fatal("AURIGA telemetry allocation failed");
    }
    launch=SDL_GetTicksNS();
}

void auriga_report_frame(long frame, uint64_t previous, uint64_t ready,
                         uint64_t submitted, uint64_t end, uint64_t period,
                         uint64_t thread_us, RenderPerf perf) {
    if (!auriga_shot || !previous) { last_submit=0; return; }
    if (count>=capacity) fatal("AURIGA exceeded replay length");
    Sample *f=&frames[count++];
    *f=(Sample){
        .shot=auriga_name(), .tick=auriga_ticks, .section=auriga_section(),
        .lights=stage6_get_frame()->light_count, .host_frame=(unsigned)frame,
        .period=period, .end=end-launch, .interval=end-previous,
        .submission_interval=last_submit && perf.width ? submitted-last_submit : 0,
        .work=ready-previous, .present=submitted-ready,
        .thread=thread_us*1000, .perf=perf
    };
    last_submit=perf.width ? submitted : 0;
    if (!perf.width || (count>1 && (perf.width!=frames[0].perf.width ||
                                    perf.height!=frames[0].perf.height))) missing=true;
}

void auriga_report_snapshot(void) {
    if (!auriga_shot || !auriga_capture || !auriga_mark()) return;
    char path[1400];
    if (snprintf(path,sizeof path,"%s/%04x-%s-%04u.png",auriga_report_dir,auriga_section(),
                 auriga_name(),auriga_ticks)>=(int)sizeof path) fatal("AURIGA output path too long");
    uint8_t *pixels=NULL;
    int w=0,h=0;
    if (!render_capture(&pixels,&w,&h)) fatal("AURIGA readback failed");
    if(!render_write_hdr(path)) fatal("AURIGA HDR capture failed: %s",path);
    int result=png_write_rgb(path,pixels,w,h);
    free(pixels);
    if (result) fatal("AURIGA image write failed: %s",path);
    ++captured;
}

static int compare_ns(const void *a,const void *b) {
    uint64_t x=*(const uint64_t *)a, y=*(const uint64_t *)b;
    return (x>y)-(x<y);
}
static double quantile(const uint64_t *ns, unsigned n, double q) {
    return ns[(unsigned)ceil(q*n)-1]/1e6;
}

static void summary(FILE *out,FILE *text,const char *name,unsigned start,unsigned stop) {
    unsigned n=stop-start;
    uint64_t *sorted=malloc(sizeof *sorted*n);
    if (!sorted) fatal("AURIGA cannot allocate quantiles");
    unsigned misses=0,streak=0,longest=0,uploads=0,peak=0,slow=0,worst=start;
    uint64_t span=0,work=0,submit=0,thread=0;
    for(unsigned i=start;i<stop;i++) {
        const Sample *s=frames+i;
        if (i==start || s->section!=frames[i-1].section) streak=0;
        sorted[i-start]=s->interval;
        span+=s->interval;
        work+=s->work; submit+=s->present; thread+=s->thread;
        uploads+=s->perf.uploads;
        if (s->perf.cache_kb>peak) peak=s->perf.cache_kb;
        if (s->interval>frames[worst].interval) worst=i;
        if (s->work+s->present>s->period) ++slow;
        // Allow ordinary timer noise. Keep raw values for stricter tests.
        if (s->interval>s->period+1000000) {++misses;++streak;}
        else streak=0;
        if (streak>longest) longest=streak;
    }
    qsort(sorted,n,sizeof *sorted,compare_ns);
    double fps=n*1e9/span;
    fprintf(out,"{\"scene\":\"%s\",\"samples\":%u,\"fps\":%.3f,\"p50_ms\":%.4f,"
                "\"p90_ms\":%.4f,\"p95_ms\":%.4f,\"p99_ms\":%.4f,\"p999_ms\":%.4f,"
                "\"worst_ms\":%.4f,\"worst_frame\":%u,\"over_budget_work\":%u,"
                "\"over_period_plus_1ms\":%u,\"longest_streak\":%u,\"mean_host_ms\":%.4f,"
                "\"mean_present_ms\":%.4f,\"mean_main_thread_ms\":%.4f,"
                "\"uploads\":%u,\"peak_cache_kib\":%u}",
            name,n,fps,quantile(sorted,n,.50),quantile(sorted,n,.90),quantile(sorted,n,.95),
            quantile(sorted,n,.99),quantile(sorted,n,.999),sorted[n-1]/1e6,frames[worst].host_frame,
            slow,misses,longest,work/1e6/n,submit/1e6/n,thread/1e6/n,uploads,peak);
    fprintf(text,"%-18s %5u %6.2f %7.2f %7.2f %7.2f %7.2f %7u %6u %6u\n",
            name,n,fps,quantile(sorted,n,.5),quantile(sorted,n,.95),quantile(sorted,n,.99),
            sorted[n-1]/1e6,frames[worst].host_frame,misses,longest);
    free(sorted);
}

static void json_string(FILE *out,const char *s) {
    fputc('"',out);
    for(;s && *s;s++){
        if(*s=='"' || *s=='\\') fputc('\\',out);
        if((unsigned char)*s>=32) fputc(*s,out);
    }
    fputc('"',out);
}
void auriga_report_finish(SDL_Window *window,const Settings *s,double target,bool vsync,bool complete) {
    if (!auriga_report_dir) return;
    FILE *out=report_file("report.json");
    const char *route=auriga_displays?"auriga-displays-v1":auriga_study?"auriga-study-v1":auriga_stress_v1?"auriga-stress-v1":
                      auriga_stress?"auriga-stress-v3":"auriga-v5";
    fprintf(out,"{\n\"route\":\"%s\",\"build\":",route);
    json_string(out,ARLE_BUILD);
    fprintf(out,",\"platform\":"); json_string(out,SDL_GetPlatform());
    fprintf(out,",\"device\":");
#if SDL_VERSION_ATLEAST(3,4,0)
    SDL_PropertiesID gpu=SDL_GetGPUDeviceProperties(render_gpu_device());
    json_string(out,SDL_GetStringProperty(gpu,SDL_PROP_GPU_DEVICE_NAME_STRING,"unknown"));
    fprintf(out,",\"gpu_driver_version\":");
    json_string(out,SDL_GetStringProperty(gpu,SDL_PROP_GPU_DEVICE_DRIVER_VERSION_STRING,"unknown"));
#else
    json_string(out,"unknown");
#endif
    const SDL_DisplayMode *mode=window ? SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window)) : NULL;
    bool fullscreen=window && (SDL_GetWindowFlags(window)&SDL_WINDOW_FULLSCREEN);
    fprintf(out,",\"fullscreen\":%s",fullscreen?"true":"false");
    // Query after the measured loop. OS HDR, window-system support for
    // an output encoding and the chosen swapchain are independent.
    SDL_GPUTextureFormat format=render_window_format();
    if (window && format!=SDL_GPU_TEXTUREFORMAT_INVALID) {
        SDL_PropertiesID props=SDL_GetWindowProperties(window);
        SDL_GPUDevice *dev=render_gpu_device();
        bool linear=SDL_WindowSupportsGPUSwapchainComposition(dev,window,SDL_GPU_SWAPCHAINCOMPOSITION_HDR_EXTENDED_LINEAR);
        bool pq=SDL_WindowSupportsGPUSwapchainComposition(dev,window,SDL_GPU_SWAPCHAINCOMPOSITION_HDR10_ST2084);
        fprintf(out,",\"output\":{\"composition\":\"%s\",\"sdl_format\":%u,"
                    "\"supports_hdr_linear\":%s,\"supports_hdr10_pq\":%s,\"window_hdr\":",
                render_output_name(),(unsigned)format,linear?"true":"false",pq?"true":"false");
        if (SDL_HasProperty(props,SDL_PROP_WINDOW_HDR_ENABLED_BOOLEAN))
            fputs(SDL_GetBooleanProperty(props,SDL_PROP_WINDOW_HDR_ENABLED_BOOLEAN,false)?"true":"false",out);
        else fputs("null",out);
        float white=SDL_GetFloatProperty(props,SDL_PROP_WINDOW_SDR_WHITE_LEVEL_FLOAT,0);
        float headroom=SDL_GetFloatProperty(props,SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT,0);
        if (isfinite(white) && white>0) fprintf(out,",\"sdr_white\":%.4f",white);
        if (isfinite(headroom) && headroom>0) fprintf(out,",\"headroom\":%.4f",headroom);
        fputc('}',out);
    } else fputs(",\"output\":null",out);
    fprintf(out,",\"color\":{\"requested\":%d,\"peak_nits\":%d,\"paper_white\":%d,"
                "\"hud_nits\":%d,\"highlight_knee\":%d,\"near_black\":%d,\"exposure_tenths\":%d}",
            s->color.mode,s->color.peak,s->color.paper,s->color.hud,s->color.knee,s->color.black,s->color.exposure);
    fprintf(out,",\"driver\":"); json_string(out,SDL_GetGPUDeviceDriver(render_gpu_device()));
    fprintf(out,",\"mode\":\"%s\",\"view\":\"%s\",\"complete\":%s,\"consistent_output\":%s,"
                "\"target_hz\":%.6f,\"refresh_hz\":%.3f,\"vsync\":%d,\"scale\":%d,\"msaa\":%d,"
                "\"af\":%d,\"texture_filter\":%d,\"path_tracing\":%d,\"reflections\":%d,"
                "\"shadows\":%d,\"path_shadows\":%d,\"backend\":\"%s\",\"extra_lights\":%d,"
                "\"flashlight_cues\":%d,\"lens_flares\":%d,\"contrast\":%d,\"captures\":%u,\"elapsed_s\":%.3f,\"gpu_time_ms\":null",
        auriga_capture?"capture":"paced",auriga_view_name(),complete?"true":"false",
        missing?"false":"true",target,mode?mode->refresh_rate:0,vsync,s->internal_scale,
        s->video.msaa,s->video.anisotropy,s->video.texture_filter,s->path_tracing,s->reflections,
        s->dynamic_shadows,s->path_shadows,g_rt_hardware?"Vulkan Ray Query":"software",
        auriga_study && !auriga_reference,!auriga_study && !auriga_reference,
        s->lens_flares,s->contrast_lighting,captured,(SDL_GetTicksNS()-launch)/1e9);
    if(count)fprintf(out,",\"paced_hz\":%.6f",1e9/frames[0].period);
    if(count) {
        FILE *csv=report_file("frames.csv"), *text=report_file("summary.txt");
        fprintf(csv,"frame,section,scene,tick,end_us,interval_us,submit_interval_us,period_us,host_us,main_thread_us,present_us,prepare_us,light_us,scene_us,acquire_us,display_us,submit_us,fence_us,draws,passes,uploads,evictions,deferred,cache_kib,lights,width,height\n");
        for(unsigned i=0;i<count;i++) {
            const Sample *f=frames+i;
            const RenderPerf *p=&f->perf;
            fprintf(csv,"%u,%04x,%s,%u,%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u\n",
                    f->host_frame,f->section,f->shot,f->tick,f->end/1000,f->interval/1000,
                    f->submission_interval/1000,f->period/1000,f->work/1000,f->thread/1000,f->present/1000,
                    p->prepare_us,p->light_us,p->scene_us,p->acquire_us,p->display_us,p->submit_us,p->fence_us,
                    p->draws,p->passes,p->uploads,p->evictions,p->deferred,p->cache_kb,f->lights,p->width,p->height);
        }
        close_report(csv);
        fprintf(text,"%s   %s   %s   %s %ux%u   %s\n%s\n\n",route,ARLE_BUILD,auriga_view_name(),
                fullscreen?"fullscreen":"window",
                frames[0].perf.width,frames[0].perf.height,g_rt_hardware?"Vulkan Ray Query":"software",
                complete && !missing ? "Complete" : "INCOMPLETE OR RESIZED - do not compare");
        fprintf(text,"Paced frame intervals in ms. Late = period + 1 ms. Load gaps excluded.\n"
                     "Scene              Count    FPS     P50     P95     P99     Max   Frame   Late Streak\n");
        fprintf(out,",\"width\":%u,\"height\":%u,\n\"results\":[",frames[0].perf.width,frames[0].perf.height);
        summary(out,text,"total",0,count);
        for(unsigned i=0,j;i<count;i=j) {
            j=i+1;
            while (j<count && frames[i].shot==frames[j].shot) ++j;
            fprintf(out,",\n");
            summary(out,text,frames[i].shot,i,j);
        }
        fprintf(out,"]");
        close_report(text);
    }
    fprintf(out,"\n}\n");
    close_report(out);
    free(frames);
    frames=NULL;
    auriga_report_dir=NULL;
}
