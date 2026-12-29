#include "facility.h"

namespace meridian {
// Original stereo machine sounds. The visual event clock is also the score
// for the relay, pressure release, contacts and the gate's drive and stops.
void Soundscape::open(){
    if(!SDL_InitSubSystem(SDL_INIT_AUDIO))return;
    SDL_AudioSpec spec{SDL_AUDIO_F32,2,48000};
    stream=SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,&spec,nullptr,nullptr);
    if(stream)SDL_ResumeAudioStreamDevice(stream);
    else SDL_Log("Continuing silently: %s",SDL_GetError());
}
Soundscape::~Soundscape(){if(stream)SDL_DestroyAudioStream(stream);}
void Soundscape::pump(const Scene& s,bool paused) {
    if(!stream)return;
    int queued=SDL_GetAudioStreamQueued(stream)/int(2*sizeof(float));
    if(paused || fabs(cursor-queued/48000.-s.time)>.085) {
        SDL_ClearAudioStream(stream);cursor=s.time;queued=0;
    }
    if(paused)return;
    auto stereo=[&](Vec p){
        Vec delta=p-s.view.eye;
        float pan=delta.unit().dot(s.view.right());
        return Vec{sqrtf(1-pan*.87f),sqrtf(1+pan*.87f),0}*(1/(1+.042f*delta.dot(delta)));
    };
    Vec air=stereo({-1.7f,1.3f,18.26f}),motor=stereo({3.53f,2.6f,12})+stereo({0,5.78f,52}),
        door=stereo({0,2,32}),wire=stereo(s.time>90?Vec{-3.5f,1.74f,47}:Vec{-2.26f,1.94f,21.58f});
    while(queued<2304){
        float pcm[1024];
        for(int i=0;i<512;i++,cursor+=1./48000){
            float t=float(cursor);
            auto sine=[&](double frequency){return float(sin(6.283185307*frequency*cursor));};
            auto hit=[&](float start,float damping){return t<start?0.f:expf((start-t)*damping);};
            uint32_t bits=uint32_t(cursor*48000.);
            bits=(bits^(bits>>16))*0x7feb352dU;bits=(bits^(bits>>15))*0x846ca68bU;
            float noise=float(bits>>8)*(1.f/8388608.f)-1.f;
            float travel=s.door*(1-s.door)*4;
            float clunk=hit(85.47f,12)+hit(85.8f,17)+hit(92.79f,9);
            float hum=.014f*sine(51)+.008f*sine(103)+.002f*noise+.15f*noise*hit(8.58f,57);
            Vec signal=Vec{hum,hum,0}+
                motor*((.105f*sine(74)+.037f*sine(147)+.037f*noise)*(.76f+.24f*sine(1.58)))+
                air*(noise*.152f*s.steam)+wire*(burst(t)*(.29f*noise+.069f*sine(1471)))+
                door*(travel*(.17f*sine(62)+.08f*sine(213)+.1f*noise)+clunk*(.33f*noise+.33f*sine(97)));
            pcm[i*2]=tanhf(signal.x);pcm[i*2+1]=tanhf(signal.y);
        }
        if(!SDL_PutAudioStreamData(stream,pcm,sizeof(pcm)))return;
        queued+=512;
    }
}
}
