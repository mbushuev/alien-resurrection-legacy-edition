/* cc -O2 tools/validation/test_spu_mix.c -lm -o test_spu_mix */
#include "../../src/hw/spu_mix.h"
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
    room_configure(&room,spans,right);
    double el=0,er=0,lr=0,decay=0,end=0;
    int first_l=-1, first_r=-1;
    for (int i=0;i<44100*4;i++) {
        RoomReturn w=room_tick(&room,i==0,i==0);
        if (w.first_l && first_l<0) first_l=i;
        if (w.first_r && first_r<0) first_r=i;
        float l=w.tail_l,r=w.tail_r;
        CHECK(i>=953 || (l==0 && r==0));
        el+=l*l; er+=r*r; lr+=l*r;
        if (i>=22050) decay+=l*l+r*r;
        if (i>=44100*3) end+=l*l+r*r;
    }
    printf("Room x%.0f first L/R %d/%d, late correlation %.3f, after 500 ms %.2f dB\n",
           scale,first_l,first_r,lr/sqrt(el*er),10*log10(decay/(el+er)));
    CHECK(first_l==(int)(4.02f*60*scale)+11 && first_r==first_l+25);
    CHECK(el>.01 && er>.01 && end<(el+er)*1e-8 && fabs(lr/sqrt(el*er))<.8);
    right[0]=-1;
    room_configure(&room,spans,right);
    CHECK(room.fade==ROOM_BLEND && room.to.delay[0][1]==room.from.delay[0][0]);
    float early=0;
    for (int i=0;i<ROOM_BLEND;i++) {
        RoomReturn w=room_tick(&room,i==0,-(i==0));
        early+=w.first_l*w.first_l+w.first_r*w.first_r;
    }
    CHECK(!room.fade && early>.0001f);
    return decay/(el+er);
}

int main(void) {
    CHECK(cubic_sample(-1,0,1,2,.25f)==.25f);
    CHECK(cubic_sample(-4,7,9,17,0)==7 && cubic_sample(-4,7,9,17,1)==9);
    int last=0;
    for (int i=0; i<=1000000; i+=10) {
        int x=finish_sample(i);
        CHECK(x>=last && x<=32767 && finish_sample(-i)==-x);
        last=x;
    }
    CHECK(room_gain(0)==0 && room_gain(-6144)==-room_gain(6144));
    test_ears();
    double small=test_room(1),large=test_room(3);
    CHECK(large>small*2);
    puts("SPU interpolation, limiting, ear filters and room decay OK");
}
