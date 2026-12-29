#pragma once
#include "native_scene.h"
#include <cstdint>

namespace meridian {
using namespace reborn;
constexpr float duration=120;
constexpr int benchmarkFrames=900;
struct Chapter { float start; const char *label, *detail; };
const Chapter& chapter(float seconds);
Camera track(float seconds);
Scene environment(float seconds, Camera camera);
Scene benchmark(int frame);
void architecture(Mesh&);
void machinery(Mesh&,const Scene&);
float burst(float seconds);
struct Soundscape {
    SDL_AudioStream *stream=nullptr;
    double cursor=0;
    void open();
    void pump(const Scene&,bool paused);
    ~Soundscape();
};
}
