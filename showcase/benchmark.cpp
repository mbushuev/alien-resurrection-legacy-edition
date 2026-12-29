#include "facility.h"

namespace meridian {
constexpr float pi=3.14159265f;
// No show keys, clock, input, capture or visibility-dependent random state.
Scene benchmark(int frame) {
    float u=frame/float(benchmarkFrames);
    Camera c={{.4f*sinf(6*pi*u),1.6f,4+22*u},Vec{.31f*sinf(4*pi*u),-.06f,1}.unit(),56};
    return environment(57+frame/60.f,c);
}
}
