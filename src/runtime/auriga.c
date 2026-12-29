#include "auriga.h"
#include "psx.h"
#include <math.h>
#include <string.h>

bool auriga_show,auriga_shot;
unsigned auriga_ticks,auriga_chapter;

unsigned auriga_section(void) {
    static const unsigned section[]={0x101,0x201,0x102,0x309};
    return section[auriga_chapter];
}

// Each cut keeps the original room, textures, collision mesh and game
// simulation. Coordinates and targets use MAP units, +Y up.
typedef struct { float t,p[6]; } Mark;
typedef struct {
    unsigned chapter,room,seconds;
    int anchor[3];
    const Mark *path;
    unsigned count;
} Shot;
static const Mark path0[]={
    {0,{3650,516,3860,3620,465,3440}},
    {3,{3772,490,3650,3440,470,3460}},
    {7,{3480,495,3480,3540,474,3145}}
};
static const Mark path1[]={
    {0,{3596,495,3160,3575,492,2200}},
    {2.8f,{3550,479,2540,3540,520,1750}},
    {5,{3570,515,1980,3550,478,1370}}
};
static const Mark path2[]={
    {0,{3975,160,920,3200,124,702}},
    {1,{4100,129,1004,3650,123,805}},
    {2,{4210,133,1045,4230,112,721}}
};
static const Mark path3[]={
    {0,{3270,231,1001,4020,231,674}},
    {1.5f,{3450,242,1008,4010,290,692}},
    {2.5f,{3520,215,1004,3960,221,711}},
    {4,{3690,157,974,4250,122,721}}
};
static const Mark path4[]={
    {0,{5800,597,3630,5800,534,2420}},
    {3,{5730,512,3210,5890,511,1760}},
    {7,{5740,527,2190,6130,447,1650}}
};
static const Mark path5[]={
    {0,{3390,504,1630,4080,491,1024}},
    {1,{3410,544,1638,4090,495,1211}},
    {1.7f,{3420,561,1660,4090,540,1330}},
    {3,{3420,525,1610,4055,504,1320}},
    {4,{3480,503,1610,4040,463,1177}}
};
static const Mark path6[]={
    {0,{4490,1496,4580,5340,1360,4327}},
    {4,{4780,1430,4445,5340,1370,4300}},
    {8,{5105,1410,4220,5490,1346,4310}}
};
static const Mark path7[]={
    {0,{5304,68,4356,4350,63,4352}},
    {3,{5014,57,4350,4276,58,4355}},
    {6,{4552,65,4358,3830,58,4353}},
    {9,{4060,58,4353,3750,59,4353}}
};
static const Mark path8[]={
    {0,{5300,249,5702,4940,209,5560}},
    {3,{5235,243,5520,4940,208,5565}},
    {6,{5105,224,5420,4950,212,5570}},
    {10,{4885,230,5395,4940,208,5565}},
    {13,{4780,229,5444,4950,209,5566}}
};
static const Mark path9[]={
    {0,{4620,1130,1950,5110,942,2600}},
    {4,{4780,1040,2020,5060,947,2630}},
    {8,{4930,890,2080,4960,896,2680}},
    {11,{5060,885,2176,4930,990,2690}},
    {15,{5190,1030,2290,4830,1060,2670}},
    {19,{5190,1140,2380,4710,960,2500}}
};
static const Mark path10[]={
    {0,{6850,1265,5524,7300,1221,5354}},
    {1.4f,{6922,1258,5580,7295,1233,5344}},
    {2.35f,{6965,1243,5662,7250,1340,5400}},
    {3.25f,{6980,1257,5700,7200,1195,5502}},
    {4,{7013,1268,5740,7195,1201,5502}},
    {4.6f,{7032,1257,5792,7150,1193,5600}},
    {5,{7040,1236,5810,7066,1199,5730}}
};
#define SHOT(c,r,d,x,y,z,path) {c,r,d,{x,y,z},path,sizeof(path)/sizeof(*path)}
static const Shot cuts[]={
    SHOT(0,0,7,3617,442,3760,path0),
    SHOT(0,2,5,3610,440,2860,path1),
    SHOT(0,5,2,3560,434,1514,path2),
    SHOT(0,5,4,3560,434,1514,path3),
    SHOT(1,1,7,5890,435,3420,path4),
    SHOT(1,3,4,2810,434,1690,path5),
    SHOT(2,9,8,4650,1345,4690,path6),
    SHOT(2,13,9,3980,58,4380,path7),
    SHOT(2,8,13,5536,188,5880,path8),
    SHOT(3,3,19,4905,870,2140,path9),
    SHOT(3,6,5,7050,1212,5820,path10)
};

unsigned auriga_duration(void){
    unsigned ticks=0;
    for(unsigned i=0;i<sizeof cuts/sizeof *cuts;i++)
        if(cuts[i].chapter==auriga_chapter)ticks+=cuts[i].seconds*60;
    return ticks;
}
static const Shot *current(float *t){
    unsigned tick=auriga_ticks?auriga_ticks-1:0;
    for(unsigned i=0;i<sizeof cuts/sizeof *cuts;i++){
        if(cuts[i].chapter!=auriga_chapter)continue;
        unsigned len=60*cuts[i].seconds;
        if(tick<len){*t=tick/60.f;return &cuts[i];}
        tick-=len;
    }
    *t=0;return cuts;
}
bool auriga_trace, auriga_reference, auriga_hold, auriga_sweep;

const char *auriga_view_name(void) {
    return auriga_hold ? "fixed" : auriga_sweep ? "sweep" : "rail";
}
unsigned auriga_total_ticks(void) {
    unsigned ticks=0;
    for(unsigned i=0;i<sizeof cuts/sizeof *cuts;i++)ticks+=60*cuts[i].seconds;
    return ticks;
}

static const char *const labels[]={
    "arrival", "airlock", "pursuit", "gate", "gantry", "blast",
    "landing", "vent", "ambush", "basin", "hatch"
};
_Static_assert(sizeof labels/sizeof *labels==sizeof cuts/sizeof *cuts, "missing AURIGA shot label");

const char *auriga_name(void) {
    float t;
    return labels[current(&t)-cuts];
}

bool auriga_mark(void) {
    float t;
    const Shot *s=current(&t);
    unsigned frame=(unsigned)lroundf(t*60);
    // Additional checkpoints around short transients and moving silhouettes.
    if(s->chapter==AURIGA_INCIDENT && s->room==3 && (frame==58 || frame==70))return true;
    if(s->chapter==AURIGA_CORRIDOR && s->room==8 && (frame==60 || frame==112 || frame==690))return true;
    if(s->chapter==AURIGA_DIVE && s->room==6 && (frame==115 || frame==136 || frame==188 || frame==252 || frame==287))return true;
    if(s->chapter==AURIGA_DIVE && s->room==3 && (frame==225 || frame==279 || frame==309 || frame==826 || frame==882 || frame==940))return true;
    if(s->chapter==AURIGA_HALL && s->room==5 && (frame==80 || frame==160))return true;
    if(s->chapter==AURIGA_HALL && s->room==5 && s->seconds==2 && frame==105)return true;
    return frame==s->seconds*30 || frame==s->seconds*60-40;
}

unsigned auriga_ambush_start(void) {
    unsigned tick=0;
    for (unsigned i=0;i<sizeof cuts/sizeof *cuts;i++) {
        if(cuts[i].chapter!=AURIGA_CORRIDOR)continue;
        if(cuts[i].room==8)return tick;
        tick+=60*cuts[i].seconds;
    }
    return 0;
}

// The trigger may be in a different room from the camera. The guest
// uses the camera's room as the root for visibility traversal.
unsigned auriga_room(void) {
    float t;
    const Shot *s=current(&t);
    if(s->chapter==AURIGA_INCIDENT && s->room==3)return 2;
    return s->room;
}

float auriga_fade(void){
    float t;
    const Shot *s=current(&t);
    float in=(s>cuts && s[-1].chapter==s->chapter && s[-1].room==s->room)?1.f:t;
    float out=(s+1<cuts+sizeof cuts/sizeof *cuts && s[1].chapter==s->chapter && s[1].room==s->room)?1.f:s->seconds-t;
    if (s->chapter==AURIGA_DIVE && s->room==6)out*=2.4f;
    float f=fminf(1.f,fminf(in,out)*3.1f);
    return f*f*(3-2*f);
}
void auriga_place(void){
    float t;
    const Shot *s=current(&t);
    if(t!=0.f)return;
    if(s>cuts && s[-1].chapter==s->chapter && s[-1].room==s->room)return;
    unsigned player=mem_r32(0xa49e8)&0x1fffffu;
    if(player<0x10000 || player>0x1ffe00)return;
    for(unsigned k=0;k<3;k++){
        mem_w32(player+48+4*k,s->anchor[k]*4096);
        mem_w32(player+68+4*k,0);
    }
    mem_w16(player+326,s->room);
    LOGI("Auriga","room %u at tick %u, anchor %d %d %d",s->room,auriga_ticks,
         s->anchor[0],s->anchor[1],s->anchor[2]);
}
static void sample(float *out){
    float t;
    const Shot *s=current(&t);
    float clock=t;
    if(auriga_hold || auriga_sweep)t=s->seconds*.5f;
    const Mark *flight=s->path;
    int i=0,last=s->count-1;
    while(i+1<last && flight[i+1].t<t)i++;
    const Mark *a=flight+i,*b=a+1,*p=i?a-1:a,*q=i+1<last?b+1:b;
    float h=b->t-a->t,v=fminf(1,fmaxf(0,(t-a->t)/h)),k=1-v;
    float point[6];
    for(int j=0;j<6;j++){
        float left=(b->p[j]-p->p[j])/(b->t-p->t);
        float right=(q->p[j]-a->p[j])/(q->t-a->t);
        point[j]=a->p[j]+(b->p[j]-a->p[j])*v*v*(3-2*v)+h*v*k*(k*left-v*right);
    }
    memcpy(out,point,3*sizeof(float));
    float x=point[3]-point[0],y=point[4]-point[1],z=point[5]-point[2];
    out[3]=atan2f(z,-x)*651.89865f;
    out[4]=atan2f(-y,hypotf(x,z))*651.89865f;
    if(auriga_sweep) {
        out[3]+=512.f*sinf(clock*3.14159265f);
        out[4]+=120.f*sinf(clock*4.71238898f);
    }
}
// The native room has separate events for the fleeing guard and the
// feeding animation. Only activate the latter. The corpse is object 36
// already placed by the mission. No external save is needed at runtime.
static void encounter(CPU *c) {
    float t;
    const Shot *s=current(&t);
    if(s->chapter!=AURIGA_CORRIDOR || s->room!=8 || t<.15f)return;
    const unsigned room=8,slot=4;
    unsigned rooms=mem_r32(0xa482c)&0x1fffff;
    if(rooms<0x10000 || rooms+room*8>0x1ffff8 || slot>=mem_r32(rooms+room*8))return;
    unsigned list=mem_r32(rooms+room*8+4)&0x1fffff;
    unsigned at=list+60*slot;
    if(list<0x10000 || at>0x1fffc4 || mem_r8(at+3) || mem_r16(at+36)!=21)return;
    static bool started;
    if(started)return;
    started=true;
    // Position at ground level, facing the body as observed in slot 01.
    // The allocator settles the actor 36 units above this spawn point.
    mem_w32(at+4,4963*4096);
    mem_w32(at+8,152*4096);
    mem_w32(at+12,5572*4096);
    mem_w16(at+18,(uint16_t)-1008);
    mem_w16(at+42,0);
    mem_w16(at+56,0xf00);
    uint32_t regs[32],hi=c->hi,lo=c->lo;
    memcpy(regs,c->r,sizeof regs);
    c->r[4]=room;c->r[5]=slot;
    guest_call(c,0x8003cbd8);
    LOGI("Auriga","room %u object %u type 21 -> %d",room,slot,(int)c->r[2]);
    memcpy(c->r,regs,sizeof regs);
    c->hi=hi;c->lo=lo;
}
// The combatants and command stream stay live. Lend only the camera to
// the guest visibility, light and draw passes. Return it before simulation.
void ALIEN_800308B0__orig(CPU *c);
void ALIEN_800308B0(CPU *c) {
    uint32_t cam=mem_r32(0xa49fc)&0x1fffffffu;
    if (!auriga_shot || cam<0x10000 || cam>0x1ffe00 || mem_r16(0xa4612)!=auriga_section() ||
        cam==(mem_r32(0xa49e8)&0x1fffffffu)) {
        ALIEN_800308B0__orig(c);
        return;
    }
    uint32_t m=c->r[4]&0x1fffffffu;
    if(m<0x10000 || m>0x1fffe0){ALIEN_800308B0__orig(c);return;}
    // A fixed orthogonal tunnel basis eliminates the tilt induced by
    // the player's ground normal when descending the ramp.
    static const int16_t axis[9]={0,4096,0, 0,0,4096, 4096,0,0};
    uint32_t save[8];
    for(int i=0;i<8;i++)save[i]=mem_r32(m+4*i);
    for(int i=0;i<9;i++)mem_w16(m+2*i,axis[i]);
    float v[5];
    sample(v);
    for(int i=0;i<3;i++) mem_w32(m+20+4*i,(uint32_t)lroundf(v[i]*4096));
    c->r[5]=(int)lroundf(v[3]);
    c->r[6]=(int)lroundf(v[4]);
    ALIEN_800308B0__orig(c);
    for(int i=0;i<8;i++) mem_w32(m+4*i,save[i]);
}

void ALIEN_8001F4D0__orig(CPU *c);
void ALIEN_8001F4D0(CPU *c) {
    uint32_t cam=mem_r32(0xa49fc)&0x1fffffffu;
    if(!auriga_shot || cam<0x10000 || cam>0x1ffe00 || mem_r16(0xa4612)!=auriga_section() ||
       cam==(mem_r32(0xa49e8)&0x1fffffffu)) {
        ALIEN_8001F4D0__orig(c);
        return;
    }
    float v[5];
    sample(v);
    encounter(c);
    uint16_t room=mem_r16(cam+326);
    uint32_t save[5];
    for(int i=0;i<5;i++)save[i]=mem_r32(cam+48+4*i);
    for(int i=0;i<3;i++)mem_w32(cam+48+4*i,(uint32_t)lroundf(v[i]*4096));
    mem_w16(cam+60,(uint16_t)lroundf(v[4]));
    mem_w16(cam+62,(uint16_t)lroundf(3072+v[3]));
    mem_w16(cam+326,auriga_room());
    ALIEN_8001F4D0__orig(c);
    for(int i=0;i<5;i++)mem_w32(cam+48+4*i,save[i]);
    mem_w16(cam+326,room);
}
