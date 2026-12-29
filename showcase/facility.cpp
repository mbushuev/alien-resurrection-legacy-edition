#include "facility.h"
#include <array>

namespace meridian {
constexpr float pi=3.14159265f;
static float ease(float a,float b,float t) {
    float k=std::clamp((t-a)/(b-a),0.f,1.f);
    return k*k*(3-2*k);
}
const Chapter& chapter(float t) {
    static const Chapter beats[]={
        {0,"01    AFTER HOURS","OLED black floor   /   practical lights"},
        {9,"02    INSPECTION","Flashlight scattering   /   contact shadows"},
        {25,"03    INTAKE","Moving occluders   /   shaft visibility"},
        {42,"04    PRESSURE","Steam transport   /   backlighting"},
        {55,"05    FAULT","Emergency circuit   /   arc discharge"},
        {69,"06    RUNOFF","Wet steel   /   planar reflections"},
        {82,"07    INTERLOCK","Split gate   /   exterior fog"},
        {99,"08    MERIDIAN","Floodlights   /   combined illumination"}};
    int i=0;
    while(i<7 && t>=beats[i+1].start) ++i;
    return beats[i];
}

// Hermite splines with derivatives in metres per second. Vary both dolly
// speed and focus distance, keeping an uninterrupted horizon across beats.
struct Key { float t; Vec eye,focus; float fov; };
static const Key keys[]={
    {0,  { .4f,1.35f,-2.2f}, {-.8f,1.05f, 4},52},
    {6,  { .15f,1.38f,-.4f},{ .2f,1.45f, 6},54},
    {12, {-.5f,1.54f, 1.3f},{-1.64f,.98f,5.5f},51},
    {18, { .2f,1.05f, 3.4f},{-1.65f,1.1f,6.4f},49},
    {23, { .8f,1.42f, 5.8f},{-.15f,1.55f,10},55},
    {28, { .1f,1.58f, 8.1f},{2.85f,2.28f,12.1f},59},
    {34, {-.95f,1.35f,10.7f},{3.7f,2.57f,12},58},
    {39, {-.76f,1.6f,12.45f},{3.65f,2.45f,12.55f},54},
    {45, { .26f,1.58f,13.65f},{1.28f,1.8f,16.4f},57},
    {50, { .7f,1.32f,15.3f},{-2.48f,1.6f,18.3f},52},
    {56, { .45f,1.27f,17.2f},{-1.3f,1.48f,21.8f},54},
    {62, {-.35f,1.56f,19.0f},{-2.69f,1.85f,21.6f},51},
    {67, { .24f,1.28f,20.6f},{-1.75f,1.34f,23},56},
    {72, { .68f,.66f,22.6f},{-.24f,.24f,26.2f},51},
    {78, { .02f,.44f,24.95f},{ .65f,1.12f,31.3f},48},
    {83, {-.54f,1.34f,26.8f},{0,2.12f,32},55},
    {89, {-.1f,1.64f,28.25f},{0,1.96f,33},61},
    {95, { .36f,1.61f,31.1f},{-.3f,1.9f,39},59},
    {101,{-.4f,1.49f,35.5f},{-2.7f,2.8f,45},56},
    {107,{-1.45f,1.1f,39.5f},{1.45f,3.8f,50},56},
    {114,{-.7f,1.55f,40.5f},{0,3.74f,52},61},
    {120,{0,1.28f,40.95f},{0,3.65f,52},62}
};
Camera track(float t) {
    constexpr int last=sizeof(keys)/sizeof(Key)-1;
    int i=0;
    while(i+1<last && t>keys[i+1].t) ++i;
    auto &a=keys[i], &b=keys[i+1], &p=keys[std::max(0,i-1)], &q=keys[std::min(last,i+2)];
    float dt=b.t-a.t, k=std::clamp((t-a.t)/dt,0.f,1.f), h=k*k*(3-2*k);
    auto path=[&](Vec Key::*m){
        Vec va=(b.*m-p.*m)*((i==0?0.f:dt)/(b.t-p.t));
        Vec vb=(q.*m-a.*m)*((i+1==last?0.f:dt)/(q.t-a.t));
        return a.*m*(1-h)+b.*m*h+va*(k*(1-k)*(1-k))-vb*(k*k*(1-k));
    };
    Vec eye=path(&Key::eye);
    return {eye,(path(&Key::focus)-eye).unit(),a.fov+(b.fov-a.fov)*h};
}

constexpr float faults[]={55.3f,58.8f,60.2f,62.1f,62.64f,65.4f,68.f,106.8f,111.2f,115.4f};
float burst(float t) {
    float a=0;
    for(float f:faults)
        if(t>=f) a+=expf(-9*(t-f));
    return a;
}
Scene environment(float t, Camera cam) {
    Scene s{};
    s.view=cam; s.time=t;
    s.door=ease(85.5f,92.8f,t);
    s.beam=ease(8.6f,9.1f,t)*(1-.83f*ease(24,29,t))+.38f*ease(43,48,t)
           -.48f*ease(53,56,t)+.45f*ease(77,81,t)-.52f*ease(87,92,t)+.55f*ease(109,115,t);
    s.emergency=ease(54,55,t)*(.13f+.87f*powf(.5f+.5f*cosf((t-55.3f)*3.8f),3));
    s.steam=.12f+.88f*ease(39,46,t)*(1-.77f*ease(52,58,t));
    s.arc=burst(t);
    s.finale=ease(99,108,t);
    s.lamp=cam.eye+cam.right()*.34f-cam.up()*.23f;
    s.aim=(cam.forward+cam.right()*(.135f*sinf(t*.94f)-.055f)+cam.up()*(.08f*sinf(t*.63f))).unit();
    s.shaft={6.05f,2.95f,12.2f}; s.shaftAim=Vec{-1,-.19f,-.09f}.unit();
    if(cam.eye.z>29) {s.shaft={0,6.7f,56};s.shaftAim=Vec{0,-.27f,-1}.unit();}
    auto light=[&](Vec p,float r,Vec rgb,float power) {
        s.lights.push_back({{p,r},{rgb,power}});
    };
    const Vec ice{.42f,.82f,1}, amber{1,.31f,.08f}, red{1,.035f,.009f};
    light({-2,2.8f,3.5f},5,amber,.12f);
    light({2.7f,1.1f,7.8f},4,ice,.44f);
    light({-2.92f,3.5f,12},5,amber,.7f);
    light({.25f,4.25f,17.9f},6,ice,2.4f);
    light({-2.3f,1.94f,21.6f},5,{.57f,.76f,1},s.arc*6.5f);
    light({2.85f,2.7f,22},6,red,s.emergency*3.4f);
    light({-2.85f,2.7f,26},6,red,s.emergency*2.8f);
    light({.18f,4.1f,25.7f},6,ice,.95f);
    light({0,4.1f,30.5f},6,amber,.9f+s.emergency);
    light({0,2.2f,33},7,ice,s.door*1.6f);
    light({0,5.6f,39},10,ice,.68f);
    for(int side:{-1,1}) {
        light({side*5.f,4.1f,45},10,side>0?ice:amber,.18f+3.35f*ease(side<0?99:103,side<0?103:107,t));
        light({side*4.f,2.2f,50},7,red,4.8f*s.emergency);
    }
    light({-3.5f,1.74f,47},5,ice,s.arc*6);
    return s;
}

// Dimensions in metres. All profiles, stencils, fasteners and moving parts
// are geometry, including the blades that break up the shafts in the air.
static const Vec X{1,0,0},Y{0,1,0},Z{0,0,1};
static const V4 steel{.23f,.28f,.29f,0}, alloy{.42f,.48f,.49f,0},
    rim{.095f,.12f,.14f,0}, rubber{.028f,.035f,.045f,0},
    paint{.72f,.31f,.052f,0}, white{.72f,.78f,.75f,0},
    cold{.32f,.79f,1,4.3f}, warm{1,.32f,.055f,3.4f}, wet{.12f,.15f,.17f,-1};
static void quad(Mesh& m,Vec a,Vec b,Vec c,Vec d,V4 col) {
    // The two halves of a twisted vane have different receiver planes.
    Vec n=(b-a).cross(c-a).unit();
    for(Vec p:{a,b,c}) m.push_back({p,n,col});
    n=(c-a).cross(d-a).unit();
    for(Vec p:{a,c,d}) m.push_back({p,n,col});
}
static void panel(Mesh& m,Vec p,Vec a,Vec b,V4 c) {
    quad(m,p-a-b,p+a-b,p+a+b,p-a+b,c);
}
static void block(Mesh& m,Vec p,Vec x,Vec y,Vec z,V4 c) {
    for(float a:{-1.f,1.f}){
        panel(m,p+x*a,y,z,c);panel(m,p+y*a,x,z,c);panel(m,p+z*a,x,y,c);
    }
}
static void box(Mesh& m,Vec p,Vec size,V4 c) {
    block(m,p,X*(size.x*.5f),Y*(size.y*.5f),Z*(size.z*.5f),c);
}
static void pipe(Mesh& m,Vec a,Vec b,float r,V4 color,int sides=16) {
    Vec d=(b-a).unit(),u=d.cross(fabsf(d.y)>.95f?X:Y).unit()*r,v=d.cross(u);
    Vec last=u;
    for(int j=1;j<=sides;j++) {
        float t=j*(2*pi/sides);
        Vec cur=u*cosf(t)+v*sinf(t);
        quad(m,a+last,b+last,b+cur,a+cur,color);
        quad(m,a,a+cur,a+last,a+last,color);
        quad(m,b,b+cur,b+last,b+last,color);
        last=cur;
    }
}
static void ring(Mesh& m,Vec p,Vec axis,float r,float thickness,V4 c,int n=56) {
    Vec u=Y*r,v=axis.cross(u),a=p+u;
    for(int i=1;i<=n;i++) {
        float t=i*2*pi/n; Vec b=p+u*cosf(t)+v*sinf(t);
        Vec outer=((a+b)*.5f-p).unit()*thickness;
        block(m,(a+b)*.5f,(b-a)*.505f,outer,axis*thickness,c);
        a=b;
    }
}
static void fan(Mesh& m,Vec p,Vec axis,float r,float turn,bool fixed) {
    Vec side=axis.cross(Y);
    if(fixed){
        ring(m,p,axis,r,.115f,steel);
        ring(m,p+axis*.128f,axis,r,.021f,paint);
        ring(m,p+axis*.15f,axis,r*.93f,.025f,alloy);
        for(int i=0;i<12;i++) {
            float a=i*pi/6;
            Vec radial=Y*cosf(a)+side*sinf(a);
            block(m,p+radial*r+axis*.13f,radial*.07f,axis.cross(radial)*.035f,axis*.045f,rim);
            if(i%3==0) block(m,p+radial*(r*.5f)+axis*.17f,radial*(r*.5f),axis.cross(radial)*.036f,axis*.06f,rim);
        }
        pipe(m,p-axis*.15f,p+axis*.25f,r*.21f,rim,32);
        pipe(m,p+axis*.25f,p+axis*.28f,r*.15f,steel,32);
        ring(m,p+axis*.292f,axis,r*.105f,.014f,warm,32);
    } else {
        for(int i=0;i<8;i++){
            float a=turn+i*pi/4;
            Vec u=(Y*cosf(a)+side*sinf(a))*r,v=axis.cross(u);
            Vec q=p-axis*.05f;
            // A rotating blade has no wall seams. Both facets share the
            // same outer edge instead of laying paint over the steel.
            V4 enamel{.125f,.17f,.19f,-2},tip{.68f,.29f,.052f,-2};
            quad(m,q+u*.14f-v*.045f,q+u*.82f-v*.43f+axis*.09f,
                 q+u*.948f-v*.03f-axis*.09f,q+u*.19f+v*.095f,enamel);
            quad(m,q+u*.82f-v*.43f+axis*.09f,q+u*.84f-v*.44f+axis*.09f,
                 q+u*.966f-v*.025f-axis*.09f,q+u*.948f-v*.03f-axis*.09f,tip);
        }
    }
}
static void digit(Mesh& m,Vec p,int n,float scale,V4 col) {
    static constexpr int bits[]={63,6,91,79,102,109,125,7,127,111};
    const float x[]={0,1,1,0,-1,-1,0}, y[]={2,1,-1,-2,-1,1,0};
    for(int i=0;i<7;i++) if(bits[n]&(1<<i)) {
        Vec q=p+Vec{x[i],y[i],0}*scale;
        panel(m,q,X*(scale*(x[i]?.185f:.91f)),Y*(scale*(x[i]?.93f:.185f)),col);
    }
}
// Original five-column stencil, built as contiguous runs to keep text
// legible on moving machinery and in the secondary reflection pass.
static void stencil(Mesh& m,Vec p,Vec right,float dot,const char *word,V4 ink) {
    for(;*word;word++,p=p+right*(6*dot)){
        const char *rows=nullptr;
        switch(*word){
        case 'M': rows="10001110111010110001100011000110001";break;
        case 'E': rows="11111100001000011110100001000011111";break;
        case 'R': rows="11110100011000111110101001001010001";break;
        case 'I': rows="11111001000010000100001000010011111";break;
        case 'D': rows="11110100011000110001100011000111110";break;
        case 'A': rows="01110100011000111111100011000110001";break;
        case 'N': rows="10001110011100110101100111001110001";break;
        case 'T': rows="11111001000010000100001000010000100";break;
        case 'K': rows="10001100101010011000101001001010001";break;
        case 'V': rows="10001100011000110001100010101000100";break;
        case 'H': rows="10001100011000111111100011000110001";break;
        case 'G': rows="01111100001000010111100011000101111";break;
        case 'L': rows="10000100001000010000100001000011111";break;
        default:continue;
        }
        for(int y=0;y<7;y++)for(int x=0;x<5;){
            if(rows[5*y+x]=='0'){x++;continue;}
            int start=x;
            while(x<5 && rows[5*y+x]=='1')x++;
            panel(m,p+right*(dot*(start+x-1)*.5f)-Y*(dot*y),right*(dot*(x-start)*.5f),Y*(dot*.5f),ink);
        }
    }
}
static void cargo(Mesh& m,Vec p,float w) {
    box(m,p+Y*(w*.49f),Vec{1,.92f,1}*w,steel);
    for(float i:{-.45f,.45f}){
        box(m,p+Vec{0,.5f+i,0}*w,Vec{1.09f,.1f,1.09f}*w,rim);
        for(float j:{-.45f,.45f})box(m,p+Vec{i,.5f,j}*w,Vec{.16f,.93f,.16f}*w,alloy);
        box(m,p+Vec{i*.64f,.5f,0}*w,Vec{.065f,1.026f,1.049f}*w,paint);
    }
    for(int j=0;j<6;j++)
        box(m,p+Vec{0,.32f+.076f*j,-.507f}*w,Vec{.45f,.035f,.02f}*w,rim);
    box(m,p+Vec{0,.81f,-.507f}*w,Vec{.21f,.07f,.02f}*w,white);
}
void architecture(Mesh& m) {
    panel(m,{0,0,25},X*26,Z*34,wet);
    panel(m,{0,5.25f,14},X*3.66f,Z*18.2f,rim);
    box(m,{0,2.6f,-4},{7.4f,5.3f,.1f},steel);
    for(float side:{-1.f,1.f}){
        float x=3.62f*side;
        for(int j=0;j<9;j++){
            float z=-2+4.f*j;
            bool vent=side>0 && (z==10 || z==14);
            if(!vent){
                box(m,{x,2.6f,z},{.14f,5.22f,3.99f},steel);
                for(int h=0;h<3;h++){
                    box(m,{x*.974f,.84f+1.68f*h,z},{.09f,1.59f,3.78f},h==1?alloy:steel);
                    for(int k=0;k<7;k++) box(m,{x*.952f,.46f+.085f*k,z+.54f},{.11f,.039f,1.51f},rim);
                }
                for(float k:{-1.47f,1.47f}) {
                    pipe(m,{x*.935f,0,z+k},{x*.935f,4.65f,z+k},.087f,alloy);
                    for(int h=1;h<5;h++)box(m,{x*.935f,float(h),z+k},{.235f,.124f,.22f},rim);
                }
                box(m,{x*.94f,2.85f,z},{.25f,.23f,1.72f},rubber);
                box(m,{x*.898f,2.85f,z},{.06f,.084f,1.58f},(j%3==0)?warm:cold);
            }
            float f=z+2;
            if(!(side>0 && f==12)){
                box(m,{x*.865f,2.48f,f},{.46f,4.96f,.43f},rim);
                box(m,{x*.795f,2.48f,f},{.105f,4.84f,.28f},steel);
                for(float h:{.42f,3.96f})box(m,{x*.86f,h,f},{.65f,.24f,.61f},alloy);
                for(int i=0;i<3;i++)box(m,{x*.775f,1.1f+.16f*i,f},{.035f,.074f,.29f},paint);
            }
            block(m,{side*2.63f,4.44f,f},Vec{.58f,-.58f*side,0},Vec{.115f,.115f*side,0},Z*.18f,steel);
            box(m,{side*1.72f,.004f,z},{.065f,.008f,3.91f},paint);
            for(int i=0;i<5;i++) box(m,{side*1.56f,.006f,z-1.7f+i*.17f},{.15f,.009f,.062f},white);
            box(m,{side*2.34f,.12f,z},{.16f,.24f,3.97f},rim);
            box(m,{side*2.335f,.257f,z},{.178f,.04f,3.75f},steel);
            box(m,{side*2.23f,.18f,z},{.06f,.036f,1.75f},j%2?warm:cold);
        }
        for(int j=0;j<5;j++){
            float xx=side*(1.06f+.32f*j), yy=4.84f-j*.066f;
            pipe(m,{xx,yy,-4},{xx,yy,31.8f},.136f,j==2?paint:alloy);
            for(float f=0;f<=32;f+=4) pipe(m,{xx,yy,f-.08f},{xx,yy,f+.08f},.16f,rim);
        }
    }
    for(float f=0;f<=32;f+=4){
        box(m,{0,4.68f,f},{5.14f,.39f,.38f},steel);
        box(m,{0,4.45f,f},{2.2f,.17f,.53f},rubber);
        for(int i=-1;i<=1;i++)box(m,{0,4.35f,f+.14f*i},{1.84f,.048f,.065f},f==28?warm:cold);
        for(float side:{-1.f,1.f})box(m,{side*1.73f,4.476f,f},{.54f,.047f,.398f},paint);
    }
    // A circular opening cut into the intake wall with a deep steel shroud.
    Vec hub{3.56f,2.58f,12};
    for(int i=0;i<64;i++){
        auto rimPoint=[&](int k,bool outer){
            float a=k*pi/32; Vec v={0,cosf(a),sinf(a)};
            float r=outer?std::min(2.67f/std::max(.001f,fabsf(v.y)),4.f/std::max(.001f,fabsf(v.z))):2.04f;
            return hub+v*r;
        };
        Vec a=rimPoint(i,false),b=rimPoint(i+1,false);
        quad(m,a,b,rimPoint(i+1,true),rimPoint(i,true),steel);
        quad(m,a,b,b+X*2.7f,a+X*2.7f,rim);
    }
    panel(m,hub+X*2.69f,Y*2.2f,Z*2.2f,{.23f,.71f,1,2.3f});
    fan(m,hub,X*(-1),2.05f,0,true);
    stencil(m,{3.53f,.42f,12.82f},Z*(-1),.049f,"INTAKE",white);
    stencil(m,{-1.12f,4.98f,31.38f},X,.049f,"MERIDIAN",white);
    // Shielded cables sag between successive ceiling saddles.
    for(float z:{4.f,12.f,20.f,24.f,28.f}){
        for(int j=0;j<3;j++){
            auto cable=[=](float f){
                float sag=sinf(f*pi);
                return Vec{-2.56f+.12f*j+.08f*sag,4.52f-(.42f+.16f*j)*sag,z+f*4};
            };
            for(int i=0;i<14;i++)pipe(m,cable(i/14.f),cable((i+1)/14.f),.039f,rubber,8);
        }
    }
    cargo(m,{-1.46f,0,5.65f},1.16f);
    cargo(m,{-1.82f,0,7.05f},1.3f);
    cargo(m,{-1.8f,1.31f,7.05f},.85f);
    for(float z:{4.6f,7.86f,10.4f,13.6f,16.f,19.7f}){
        pipe(m,{-2.09f,0,z},{-2.09f,1.2f,z},.045f,paint);
        box(m,{-2.09f,.08f,z},{.2f,.16f,.2f},steel);
    }
    for(float h:{.64f,1.19f})pipe(m,{-2.09f,h,4.6f},{-2.09f,h,19.7f},.043f,alloy);
    for(float z:{17.7f,18.26f,18.82f}){
        pipe(m,{-2.7f,0,z},{-2.7f,4.5f,z},.22f,alloy);
        for(float h:{.74f,2.16f,3.72f})pipe(m,{-2.7f,h,z},{-2.7f,h+.09f,z},.273f,paint);
    }
    pipe(m,{-2.7f,1.29f,18.26f},{-1.72f,1.29f,18.26f},.15f,rim);
    pipe(m,{-1.82f,1.29f,18.26f},{-1.74f,1.29f,18.26f},.23f,alloy);
    box(m,{-2.72f,1.6f,21.67f},{.52f,2.75f,1.73f},rim);
    for(int j=0;j<8;j++)box(m,{-2.43f,.94f+.18f*j,21.67f},{.12f,.11f,1.24f},j%3?steel:paint);
    stencil(m,{-2.443f,2.68f,21.1f},Z,.03f,"HIGH  V",white);
    for(float dz:{-.66f,.66f}){
        for(int j=0;j<6;j++)
            box(m,{-2.444f,.89f+.235f*j,21.67f+dz},{.071f,.081f,.071f},alloy);
    }
    cargo(m,{1.94f,0,19.6f},1.15f);
    cargo(m,{-2.05f,0,28},1.3f);
    for(float a:{-1.f,1.f}) {
        box(m,{a*3,2.52f,32},{1.53f,5.45f,.84f},rim);
        box(m,{a*2.36f,2.22f,31.45f},{.23f,4.58f,.36f},alloy);
        box(m,{a*2.36f,2.43f,31.25f},{.065f,3.74f,.045f},warm);
        box(m,{a*1.62f,.015f,30.45f},{1.09f,.02f,.13f},paint);
    }
    box(m,{0,4.85f,32},{7.24f,.86f,1.19f},steel);
    box(m,{0,4.54f,31.22f},{4.8f,.078f,.19f},cold);

    // Exterior cooling court, ring of towers, catwalks and air return.
    for(float a:{-1.f,1.f}){
        for(int j=0;j<6;j++){
            float z=34+4.f*j, h=9.f+(j*13%7);
            box(m,{a*10,h*.5f,z},{3.8f,h,3.91f},steel);
            for(float k=1;k<h;k+=2){
                box(m,{a*8,k,z},{.54f,.23f,4},rim);
                for(int b=0;b<3;b++)box(m,{a*7.69f,k+.32f,z-1.1f+b*.8f},{.09f,.14f,.63f},(j+b)%3?cold:rim);
            }
            pipe(m,{a*7.45f,0,z+1.7f},{a*7.45f,h,z+1.7f},.27f,alloy);
            box(m,{a*5.6f,.35f,z},{.6f,.7f,3.92f},steel);
            box(m,{a*5.26f,.48f,z},{.09f,.05f,2.42f},cold);
        }
        for(float z:{36.f,43.f,50.f}){
            box(m,{a*5,3,z},{.35f,6,.39f},rim);
            for(float h:{.4f,5.6f})box(m,{a*5,h,z},{.55f,.62f,.72f},alloy);
            box(m,{a*5,3.5f,z-.25f},{.145f,2.82f,.11f},warm);
            box(m,{a*4.55f,6,z},{1.36f,.42f,.76f},rim);
        }
        for(int i=0;i<3;i++){
            float x=a*(7.05f+1.7f*i);
            pipe(m,{x,0,55},{x,13.f+3*i,55},.75f,steel);
            for(float h:{5.f,10.f,12.7f})pipe(m,{x,h,55},{x,h+.12f,55},.785f,warm);
        }
        box(m,{a*5.8f,6.45f,53},{5,13,2},steel);
        for(int j=0;j<11;j++) box(m,{a*5.8f,.64f+j*1.16f,51.94f},{4.8f,.12f,.18f},rim);
        box(m,{a*3.54f,5.52f,51.75f},{.12f,8.9f,.12f},cold);
        digit(m,{a*4.9f,8.25f,51.65f},a<0?0:7,.36f,white);
    }
    stencil(m,{-2.07f,1.5f,51.97f},X,.09f,"MERIDIAN",{.62f,.87f,.96f,.63f});
    // Seal the four corners around the extraction fan.
    for(int i=0;i<64;i++){
        auto edge=[&](int k,bool inner){
            float a=k*pi/32;
            Vec v={cosf(a),sinf(a),0};
            return Vec{0,5.78f,52}+v*(inner?3.31f:3.49f/std::max(fabsf(v.x),fabsf(v.y)));
        };
        quad(m,edge(i,true),edge(i+1,true),edge(i+1,false),edge(i,false),alloy);
    }
    box(m,{0,1.12f,53},{6.64f,2.27f,1.9f},rim);
    box(m,{0,10.89f,53},{6.64f,3.22f,1.9f},rim);
    for(int j=0;j<3;j++)box(m,{0,10.f+j*.51f,51.92f},{5.95f,.065f,.12f},warm);
    fan(m,{0,5.78f,52},Z*(-1),3.31f,0,true);
    panel(m,{0,5.78f,56.5f},X*4,Y*4,{.21f,.59f,.89f,1.52f});
    cargo(m,{-3.9f,0,46.7f},1.55f);cargo(m,{3.92f,0,48.1f},1.32f);
}

void machinery(Mesh& m,const Scene& s) {
    m.clear();
    fan(m,{3.56f,2.58f,12},X*(-1),2.05f,-s.time*1.24f,false);
    fan(m,{0,5.78f,52},Z*(-1),3.31f,s.time*.74f,false);
    V4 alarm{1,.047f,.009f,.16f+4*s.emergency};
    for(float a:{-1.f,1.f}){
        float x=a*(1.118f+2.24f*s.door);
        box(m,{x,2.2f,32},{2.235f,4.42f,.39f},alloy);
        for(float y:{.63f,3.78f})box(m,{x,y,31.77f},{1.98f,1.01f,.12f},steel);
        for(float y:{.19f,1.28f,3.15f,4.19f})box(m,{x,y,31.68f},{2.1f,.092f,.19f},rim);
        for(int i=0;i<8;i++)block(m,{x-.89f+.25f*i,1.49f,31.785f},X*.063f,Vec{.09f,.13f,0},Z*.042f,i%2?paint:rim);
        for(float h:{.64f,3.74f}){
            box(m,{x,h,31.692f},{1.68f,.59f,.102f},rim);
            for(int j=0;j<5;j++)box(m,{x,h+.1f*(j-2),31.62f},{1.56f,.055f,.073f},steel);
            for(float dx:{-.9f,.9f})pipe(m,{x+dx,h,31.59f},{x+dx,h,31.72f},.064f,alloy,8);
        }
        box(m,{x-a*1.036f,2.2f,31.72f},{.13f,4.41f,.21f},rubber);
        box(m,{x-a*.92f,2.22f,31.685f},{.032f,1.4f,.12f},s.door>.01f?cold:alarm);
        digit(m,{x,2.34f,31.76f},a<0?0:7,.24f,rim);
        Vec post={a*2.69f,2.7f,a>0?22.f:26.f};
        box(m,post+X*(a*.31f),{.6f,.34f,.39f},rim);
        pipe(m,post-Y*.19f,post+Y*.19f,.17f,alarm);
        for(float h:{-.19f,.19f})pipe(m,post+Y*h,post+Y*(h+.045f),.21f,rim);
        for(int j=0;j<6;j++){
            Vec edge=post+Vec{.166f*cosf(j*pi/3),0,.166f*sinf(j*pi/3)};
            pipe(m,edge-Y*.2f,edge+Y*.2f,.011f,steel,6);
        }
        box(m,{a*4,2.26f,51.73f},{.28f,.27f,.42f},alarm);
        for(float z:{36.f,43.f,50.f})
            box(m,{a*4.29f,5.77f,z},{.77f,.08f,.58f},{.61f,.93f,1,.15f+4*s.finale});
    }
    // Short glowing filaments follow ballistic arcs. The same fault times
    // start the local light flash and audio transient.
    for(float f:faults) {
        float dt=s.time-f;
        if(dt<0 || dt>1.2f) continue;
        Vec source=f>90?Vec{-3.5f,1.74f,47}:Vec{-2.26f,1.94f,21.58f};
        for(int i=0;i<66;i++) {
            float k=i*71.02f+f, t=dt-.085f*(1+sinf(k));
            if(t<0) continue;
            Vec velocity{1.75f+1.4f*cosf(k),2.8f*sinf(k*13),2.4f*cosf(k*4)};
            Vec p=source+velocity*t-Y*(5*t*t);
            if(p.y<.01f) continue;
            Vec v=(velocity-Y*(10*t))*.012f;
            block(m,p,v,X*.007f,Z*.007f,{1,.26f+.44f*(1-t),.07f,11*(1-t)});
        }
    }
}
}
