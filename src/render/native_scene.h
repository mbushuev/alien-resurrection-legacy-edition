#pragma once
#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <vector>

namespace reborn {
struct Vec {
    float x=0,y=0,z=0;
    Vec operator+(Vec v) const {return {x+v.x,y+v.y,z+v.z};}
    Vec operator-(Vec v) const {return {x-v.x,y-v.y,z-v.z};}
    Vec operator*(float a) const {return {a*x,a*y,a*z};}
    float dot(Vec v) const {return x*v.x+y*v.y+z*v.z;}
    float length() const {return sqrtf(dot(*this));}
    Vec unit() const {return *this*(1.f/std::max(length(),1e-6f));}
    Vec cross(Vec v) const {return {y*v.z-z*v.y,z*v.x-x*v.z,x*v.y-y*v.x};}
};
struct Camera {
    Vec eye, forward;
    float fov=57;
    Vec right() const {return Vec{0,1,0}.cross(forward).unit();}
    Vec up() const {return forward.cross(right());}
};
struct V4 {
    float x=0,y=0,z=0,w=0;
    V4()=default;
    V4(Vec a,float b):x(a.x),y(a.y),z(a.z),w(b){}
    V4(float x,float y,float z,float w):x(x),y(y),z(z),w(w){}
};
struct Vertex { Vec p,n; V4 color; }; // alpha = emission, -1 = water receiver
using Mesh=std::vector<Vertex>;
struct Light {V4 centerRadius, energy;};
struct Scene {
    Camera view;
    Vec lamp, aim, shaft, shaftAim;
    float fade=1;
    float time=0, beam=0, emergency=0, steam=0, arc=0, finale=0, door=0;
    std::vector<Light> lights;
};
struct Overlay {
    const char *label=nullptr,*detail=nullptr;
    float fps=0,frameMs=0;
    bool help=false, compare=false, explore=false, paused=false;
    bool native=false, dry=false, clear=false;
};
// A native world uses the same device, reverse-Z contact filter, surface
// BRDF, glow pyramid and OLED display pass as the console front end.
class NativeScene {
    struct Impl;
    Impl *r;
public:
    NativeScene(SDL_Window *window, const Mesh& fixed, bool offline);
    ~NativeScene();
    NativeScene(const NativeScene&)=delete;
    NativeScene& operator=(const NativeScene&)=delete;
    void wait();
    void draw(const Scene&,const Mesh&,const Overlay&,const char *capture);
};
}
