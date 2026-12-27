/* cc -O2 tools/validation/test_spu_mix.c -lm -o test_spu_mix */
#include "../../src/hw/spu_mix.h"
#include "../../src/hw/spu_reverb.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(test) do { if (!(test)) { fprintf(stderr, "line %d: %s\n", __LINE__, #test); exit(1); } } while (0)
enum { WINDOW = 128 };

static void impulse(float x, float y, float z, float *l, float *r) {
    SpatialVoice v = {.owner=1};
    spatial_target(&v,x,y,z);
    for (int i=0; i<WINDOW; i++) {
        l[i]=r[i]=0;
        spatial_mix(&v,i==0,&l[i],&r[i]);
    }
}

static int peak(const float *s) {
    int pos=0;
    for (int i=1;i<WINDOW;i++) if (fabsf(s[i])>fabsf(s[pos])) pos=i;
    return pos;
}

static float energy(const float *s) {
    float e=0;
    for (int i=0;i<WINDOW;i++) e+=s[i]*s[i];
    return e;
}

/* Compare impulse shapes after removing gain. */
static float similarity(const float *a, const float *b) {
    float sum=0;
    for (int i=0;i<WINDOW;i++) sum+=a[i]*b[i];
    return sum/sqrtf(energy(a)*energy(b));
}

static void test_ears(void) {
    float l[WINDOW],r[WINDOW],a[WINDOW],b[WINDOW];
    impulse(1,0,0,l,r);
    impulse(-1,0,0,a,b);
    int delay=peak(l)-peak(r);
    printf("Lateral lag %d samples, near/far %.2f dB\n",delay,10*log10(energy(r)/energy(l)));
    CHECK(delay>=24 && delay<=38 && energy(r)>energy(l)*2);
    for (int i=0; i<WINDOW; i++) CHECK(l[i]==b[i] && r[i]==a[i]);
    impulse(0,0,1,l,r);
    impulse(0,0,-1,a,b);
    float rear=similarity(l,a);
    CHECK(similarity(l,r)>.999f && similarity(a,b)>.999f);
    impulse(0,-1,0,a,b);
    float high=similarity(l,a);
    CHECK(similarity(a,b)>.999f);
    impulse(0,1,1,l,r);
    printf("Normalized front/rear %.3f, front/up %.3f, up/down %.3f\n",rear,high,similarity(l,a));
    CHECK(rear<.98f && high<.98f && similarity(l,a)<.98f);
    impulse(.00001f,-1.19175f,-1,l,r);
    impulse(-.00001f,-1.19175f,-1,a,b);
    CHECK(similarity(l,a)>.9999f && similarity(r,b)>.9999f);

    SpatialVoice v={.owner=1};
    float prev=0;
    for (int i=0;i<7200;i++) {
        float t=i*.001745329f;
        spatial_target(&v,sinf(t),2*sinf(.6f*t),cosf(t));
        CHECK(fabsf(v.target_delay)<38 && fabsf(v.target_delay-prev)<1);
        prev=v.target_delay;
        float x=0,y=0;
        spatial_mix(&v,sinf(17*t),&x,&y);
        CHECK(isfinite(x) && isfinite(y));
    }
}

static double test_room(float scale) {
    Room room={0};
    float spans[6]={60,177,97,159,225,370}, right[3]={1,0,0};
    for (int i=0;i<6;i++) spans[i]*=scale;
    room_configure(&room,spans,right,-22912,28512,22144);
    double el=0,er=0,lr=0,decay=0,end=0;
    int first_l=-1, first_r=-1;
    double bins[600]={0};
    for (int i=0;i<44100*6;i++) {
        RoomReturn w=room_tick(&room,i==0,i==0);
        if (w.first_l && first_l<0) first_l=i;
        if (w.first_r && first_r<0) first_r=i;
        float l=w.tail_l,r=w.tail_r;
        CHECK(i>=953 || (l==0 && r==0));
        el+=l*l; er+=r*r; lr+=l*r;
        if (i>=22050) decay+=l*l+r*r;
        bins[i/441]+=l*l+r*r;
        if (i>=44100*5) end+=l*l+r*r;
    }
    printf("Room x%.0f first L/R %d/%d, late correlation %.3f, after 500 ms %.2f dB\n",
           scale,first_l,first_r,lr/sqrt(el*er),10*log10(decay/(el+er)));
    CHECK(first_l==(int)(4.02f*60*scale)+11 && first_r==first_l+25);
    CHECK(el>.01 && er>.01 && end<(el+er)*1e-8 && fabs(lr/sqrt(el*er))<.8);
    /* Backward integration. Estimate broadband decay from -5 to -25 dB. */
    for (int k=598;k>=0;k--) bins[k]+=bins[k+1];
    int a=0,b=0;
    while (a<599 && bins[a]>.316228*bins[0]) a++;
    while (b<599 && bins[b]>.00316228*bins[0]) b++;
    printf("T20 extrapolated %.2f s, nominal LF RT60 %.2f s\n",
           .03*(b-a),-6.907755*room_length[0]/(44100*log(room.to.feedback[0])));
    CHECK(a>0 && b>a && b<599);
    right[0]=-1;
    room_configure(&room,spans,right,-22912,28512,22144);
    CHECK(room.fade==ROOM_BLEND && room.to.delay[0][1]==room.from.delay[0][0]);
    float early=0;
    for (int i=0;i<ROOM_BLEND;i++) {
        RoomReturn w=room_tick(&room,i==0,-(i==0));
        early+=w.first_l*w.first_l+w.first_r*w.first_r;
    }
    CHECK(!room.fade && early>.0001f);
    return decay/(el+er);
}

/* Compare transfer at the same two frequencies. No WAV or disc required. */
static double transmission(float door, float bend, float hz) {
    Propagation s={0};
    propagation_target(&s,door,bend,0,0,0);
    double in=0,out=0;
    for (int i=0;i<8820;i++) {
        float l=1,r=1,send;
        float x=sinf(hz*(6.283185307f/44100)*i);
        float y=propagate(&s,x,&l,&r,&send);
        CHECK(isfinite(send) && l==1 && r==1);
        if (!door && !bend) CHECK(y==x && send==x);
        if (i>=4410) { in+=x*x; out+=y*y; }
    }
    return 10*log10(out/in);
}

static void test_paths(void) {
    CHECK(transmission(0,0,100)==0);
    double bass=transmission(1,0,100), high=transmission(1,0,6000);
    double partial=transmission(.5f,0,6000), corner=transmission(0,.48f,6000);
    printf("Closed 100 Hz %.2f / 6 kHz %.2f dB; partial %.2f, corner %.2f dB at 6 kHz\n",
           bass,high,partial,corner);
    CHECK(bass>-10 && bass<-5 && high<bass-10);
    CHECK(partial>high && partial<-2 && corner>high && corner<-2);
    Propagation s={0};
    propagation_target(&s,0,0,0,0,0);
    float l,r,send,prev=0;
    for (int i=0;i<10000;i++) {
        if (i==200) propagation_target(&s,1,0,-1,1,0);
        if (i==4800) propagation_target(&s,0,0,0,0,0);
        l=r=1;
        float x=propagate(&s,1,&l,&r,&send);
        if (i>0) CHECK(fabsf(x-prev)<.003f);
        if (i==4700) CHECK(l>r*3 && x<.45f && send>x && send<1);
        prev=x;
    }
    CHECK(l==1 && r==1 && prev==1);
}

static void test_distance(void) {
    Propagation s={0};
    propagation_target(&s,0,0,0,0,1024);
    double wet=0,dry=0;
    for (int i=0;i<4410;i++) {
        float l=1,r=1,send;
        float x=sinf(6000.f*6.283185307f*i/44100);
        float direct=propagate(&s,x,&l,&r,&send);
        wet+=send*send;
        dry+=direct*direct;
    }
    printf("Distant 6 kHz send/direct %.2f dB\n",10*log10(wet/dry));
    CHECK(wet>dry*2 && wet<dry*10);
}

/* Test the float copy of the guest program separately from the geometry
 * return. Every address below is in 4-sample steps at the half-rate clock. */
static void test_reverb_program(void) {
    uint16_t regs[32]={0};
    float buf[264]={0};
    ReverbLine line={buf,8,256,263,regs};
    ReverbOutput out={0};
    buf[7]=19.f;
    regs[vLIN]=regs[vRIN]=16384;
    regs[vIIR]=16384;
    regs[vWALL]=(uint16_t)-16384;
    regs[mLSAME]=1; regs[mRSAME]=2;
    regs[mLDIFF]=3; regs[mRDIFF]=4;
    regs[dLSAME]=5; regs[dRSAME]=6;
    regs[dLDIFF]=7; regs[dRDIFF]=8;
    regs[mLCOMB1]=1; regs[mRCOMB1]=2;
    regs[mLCOMB2]=3; regs[mRCOMB2]=4;
    regs[mLCOMB3]=9; regs[mRCOMB3]=10;
    regs[mLCOMB4]=11; regs[mRCOMB4]=12;
    regs[vCOMB1]=regs[vCOMB2]=regs[vCOMB3]=regs[vCOMB4]=8192;
    regs[mLAPF1]=20; regs[mRAPF1]=21;
    regs[mLAPF2]=24; regs[mRAPF2]=25;
    regs[dAPF1]=regs[dAPF2]=1;
    regs[vAPF1]=regs[vAPF2]=16384;
    CHECK(reverb_index(&line,mLSAME,0)==11);
    CHECK(reverb_index(&line,mRDIFF,-16)==263);
    line.cursor=8;
    CHECK(reverb_index(&line,mLSAME,-5)==263);
    buf[8+7*4]=8.f;
    buf[8+8*4]=16.f;
    buf[8+9*4]=1.f;
    buf[8+11*4]=2.f;
    buf[8+19*4]=1.f;
    buf[8+23*4]=2.f;
    reverb_float(&line,&out,8.f,4.f);
    CHECK(buf[7]==19.f && buf[12]==2.f && buf[16]==1.f);
    CHECK(buf[20]==-2.f && buf[24]==-1.f);
    /* Both right allpasses read the left tap written in this tick. */
    CHECK(out.history[0][3]==2.0625f && out.history[1][3]==.1875f);
    reverb_float(&line,&out,160000.5f,-160000.5f);
    CHECK(buf[12]==40000.125f && buf[16]==-40000.125f);
    float h[]={-1,0,1,2};
    CHECK(reverb_interpolate(h,0)==0 && reverb_interpolate(h,1)==.5f);
    float flat[]={4,4,4,4};
    CHECK(reverb_interpolate(flat,1)==4);
    float left=6.f, right=2.f;
    reverb_stereo(&out,&left,&right);
    CHECK(left==6.5f && right==1.5f && left+right==8.f);
    left=6.f; right=2.f;
    reverb_stereo(&out,&left,&right);
    CHECK(left==6.f && right==2.f);
    puts("Float room taps, polarity, crossfeed, headroom and interpolation OK");
}

int main(void) {
    test_reverb_program();
    CHECK(cubic_sample(-1,0,1,2,.25f)==.25f);
    CHECK(cubic_sample(-4,7,9,17,0)==7 && cubic_sample(-4,7,9,17,1)==9);
    int last=0;
    for (int i=0; i<=1000000; i+=10) {
        int x=finish_sample(i);
        CHECK(x>=last && x<=32767 && finish_sample(-i)==-x);
        last=x;
    }
    CHECK(room_gain(0)==0 && room_gain(-6144)==-room_gain(6144));
    CHECK(room_loop(0,0x41));
    CHECK(!room_loop(0x10e88c,0x41));  /* Actor with repeat bit. */
    CHECK(!room_loop(0,0x11) && !room_loop(0,0x101));
    CHECK(!room_loop(0,0x401) && !room_loop(0,0x141));
    test_ears();
    test_paths();
    test_distance();
    double small=test_room(1),large=test_room(3);
    CHECK(large>small*2);
    puts("SPU interpolation, limiting, ear filters and room decay OK");
}
