/* SDL3 + local FFmpeg integration test. See check_external_movies.py.
 * Use the real decoder and GPU upload, with an unbound audio stream so
 * the test can simulate a stalled device without playing anything. */
#include <stdarg.h>
#include "../../src/platform/movie.c"

GameRegion g_region;
const Module *module_current(void) { return NULL; }
uint32_t cdrom_last_sector(void) { return 0; }
bool iso_find(const char *p, uint32_t *l, uint32_t *s) {
    (void)p; (void)l; (void)s;
    return false;
}
void log_msg(int level, const char *tag, const char *fmt, ...) {
    (void)level; (void)tag;
    va_list ap;
    va_start(ap,fmt);
    vprintf(fmt,ap);
    va_end(ap);
    puts("");
}
#define CHECK(t) do { if (!(t)) { fprintf(stderr,"line %d: %s (%s)\n", \
    __LINE__, #t, SDL_GetError()); close_clip(); exit(1); } } while (0)

static int SDLCALL cold(void *unused) {
    (void)unused;
    SDL_Delay(1500);
    SDL_SignalSemaphore(player.data);
    return 0;
}

static void test_packets(void) {
    Frame f={0};
    Uint8 pcm[]={1,2,3,4,5,6,7};
    SDL_IOStream *s=SDL_IOFromConstMem(pcm,sizeof pcm);
    CHECK(s && !read_audio(s,&f));
    CHECK(!memcmp(f.pcm,pcm,4));
    for (size_t i=4;i<sizeof f.pcm;i++) CHECK(!((Uint8 *)f.pcm)[i]);
    CHECK(!read_audio(NULL,&f));
    for (size_t i=0;i<sizeof f.pcm;i++) CHECK(!((Uint8 *)f.pcm)[i]);
    SDL_CloseIO(s);
    player.data=SDL_CreateSemaphore(0);
    CHECK(player.data);
    player.reader=SDL_CreateThread(cold,"cold",NULL);
    CHECK(player.reader && next_frame(START_TIMEOUT_MS));
    close_clip();
    puts("Short packet, reused silence and delayed first packet OK");
}

static void frames(SDL_GPUDevice *dev, SDL_AudioStream *audio, const char *file,
                   int width, int height, unsigned count, int audible, bool stall) {
    CHECK(open_clip(dev,audio,file));
    CHECK(player.w==width && player.h==height);
    unsigned nonzero=0;
    for (unsigned i=0;i<count;i++) {
        CHECK(submit());
        int queued=SDL_GetAudioStreamQueued(audio);
        CHECK(queued>=0 && queued<=MAX_QUEUE_BYTES);
        if (stall && i<15) continue;
        if (stall && i==15) {
            CHECK(player.skipped_audio==4);
            CHECK(SDL_ClearAudioStream(audio));
            continue;
        }
        Sint16 pcm[SAMPLES*2];
        CHECK(SDL_GetAudioStreamData(audio,pcm,sizeof pcm)==sizeof pcm);
        for (unsigned j=0;j<SAMPLES;j++) {
            bool signal=pcm[j*2]!=0 || pcm[j*2+1]!=0;
            if (signal) nonzero++;
            if (!stall && audible>=0) CHECK(signal==(i*SAMPLES+j<(unsigned)audible));
        }
    }
    CHECK(player.active && player.frames==count);
    if (stall) CHECK(nonzero && player.skipped_audio==4);
    if (audible<0) CHECK(nonzero>0 && nonzero<count*SAMPLES);
    CHECK(!next_frame(1000) && SDL_GetAtomicInt(&player.eof));
    printf("PASS %s frames=%u signal=%u skipped=%u\n",file,count,nonzero,player.skipped_audio);
    close_clip();
}

int main(int argc, char **argv) {
    if (!SDL_Init(SDL_INIT_VIDEO)) return 1;
    test_packets();
    SDL_GPUDevice *dev=SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV|SDL_GPU_SHADERFORMAT_DXIL|
                                         SDL_GPU_SHADERFORMAT_DXBC,false,argc>1?argv[1]:"vulkan");
    SDL_AudioSpec spec={SDL_AUDIO_S16LE,2,48000};
    SDL_AudioStream *audio=SDL_CreateAudioStream(&spec,&spec);
    CHECK(dev && audio);
    frames(dev,audio,"short.mkv",2560,1280,24,17280,false);
    frames(dev,audio,"short.mkv",2560,1280,24,17280,true);
    frames(dev,audio,"silent.mp4",384,216,24,0,false);
    frames(dev,audio,"aac.mp4",384,216,24,-1,false);
    frames(dev,audio,"uhd.mkv",3840,2160,3,0,false);
    CHECK(!open_clip(dev,audio,"oversize.mkv"));
    close_clip();
    SDL_DestroyAudioStream(audio);
    SDL_DestroyGPUDevice(dev);
    SDL_Quit();
    return 0;
}
