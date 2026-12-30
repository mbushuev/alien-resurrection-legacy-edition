#include "auriga.h"
#include "psx.h"
#include <math.h>
#include <string.h>

bool auriga_show,auriga_shot;
unsigned auriga_ticks,auriga_chapter;

// Each cut keeps the original room, textures, collision mesh and game
// simulation. Coordinates and targets use MAP units, +Y up.
typedef struct { float t,p[6]; } Mark;
typedef struct {
    unsigned chapter,room,seconds;
    int anchor[3];
    const Mark *path;
    unsigned count;
} Shot;
static const Mark opening_v1[]={
    {0,{3640,516,3850,3620,465,3440}},
    {2,{3730,490,3650,3510,467,3475}},
    {4,{3560,476,3540,3450,450,3300}}
};
static const Mark path0[]={
    {0,{3640,516,3850,3620,465,3440}},
    {2,{3720,512,3695,3540,420,3510}},
    {4,{3630,508,3600,3545,435,3440}}
};
static const Mark path1[]={
    {0,{3800,145,725,3170,103,735}},
    {0.35f,{3940,137,744,3280,116,760}},
    {0.65f,{4110,144,760,3400,181,767}},
    {1,{4330,151,776,3450,309,777}}
};
static const Mark path2[]={
    {0,{2958,540,730,3330,484,545}},
    {0.5f,{2956,536,730,3340,490,547}},
    {1,{2991,540,776,3380,511,615}},
    {1.6f,{3170,548,815,3570,538,647}},
    {2.25f,{3375,556,839,3775,560,667}},
    {2.56f,{3450,515,853,3810,512,680}},
    {2.78f,{3530,335,874,3880,337,715}},
    {3,{3610,164,883,3980,147,740}}
};
static const Mark path3[]={
    {0,{3610,164,883,3980,147,740}},
    {0.18f,{3664,108,894,4027,81,743}},
    {0.45f,{3740,97,912,4051,89,744}},
    {0.94f,{3920,108,892,4280,98,758}},
    {1.48f,{4210,108,840,4590,107,774}},
    {2,{4490,109,847,4810,108,792}}
};
static const Mark path4[]={
    {0,{5540,532,3240,6278,402,2760}},
    {1.5f,{5522,530,2990,6278,405,2600}},
    {3.4f,{5525,530,2660,6278,408,2440}},
    {4.8f,{5560,536,2430,6230,422,2260}},
    {5.9f,{5690,547,2230,6100,449,1890}},
    {7,{5810,539,2060,5970,450,1590}}
};
static const Mark path13[]={
    {0,{3830,112,489,3720,78,1266}},
    {1.6f,{3630,83,538,3590,33,1266}},
    {3,{3420,78,580,3430,33,1266}},
    {4,{3260,91,660,3390,47,1266}}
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
    {0,{4770,1030,1850,4780,826,2510}},
    {3,{4650,904,1930,4680,763,2520}},
    {5,{4615,762,2030,4660,663,2530}},
    {7,{4620,557,2105,4680,496,2640}},
    {9.5f,{4630,469,2310,4950,553,2580}},
    {11,{4630,515,2450,4940,643,2340}},
    {12.8f,{4620,631,2400,4785,831,1930}},
    {14,{4620,762,2290,4740,898,1750}},
    {16.5f,{4650,930,2200,5010,810,1800}},
    {19,{4690,1020,2350,5155,848,1910}}
};
static const Mark path10[]={
    {0,{6850,1265,5524,7300,1221,5354}},
    {1.4f,{6922,1258,5580,7295,1233,5344}},
    {2.35f,{6965,1243,5662,7250,1340,5400}},
    {3.25f,{6980,1257,5700,7200,1195,5502}},
    {4,{7013,1268,5740,7195,1201,5502}},
    {4.6f,{7032,1257,5792,7150,1193,5600}},
    {5,{7040,1236,5810,7066,1199,5730}},
    {5.15f,{7046,1238,5815,7065,1215,5760}},
    {9,{7046,1238,5815,7065,1215,5760}}
};
#define SHOT(c,r,d,x,y,z,path) {c,r,d,{x,y,z},path,sizeof(path)/sizeof(*path)}
static const Shot cuts[]={
    SHOT(0,0,4,3617,442,3760,path0),
    SHOT(0,5,1,3560,434,1514,path1),
    SHOT(0,5,3,3560,434,1514,path2),
    SHOT(0,5,2,3560,434,1514,path3),
    SHOT(1,1,7,5890,435,3420,path4),
    SHOT(1,3,4,2810,434,1690,path5),
    SHOT(2,9,8,4650,1345,4690,path6),
    SHOT(2,13,9,3980,58,4380,path7),
    SHOT(2,8,13,5536,188,5880,path8),
    SHOT(3,3,19,4905,870,2140,path9),
    SHOT(3,6,9,7050,1212,5820,path10),
    // Separate from the contiguous chase so both ends get a fade.
    SHOT(0,5,4,3560,434,1514,path13)
};

static const Mark path11[]={
    {0,{4970,1420,4470,5380,1362,4300}},
    {5,{5100,1380,4390,5380,1350,4300}},
    {10,{5150,1360,4250,5380,1357,4290}},
    {15,{5100,1410,4150,5380,1358,4300}},
    {18,{5010,1435,4180,5380,1352,4300}}
};
static const Mark path12[]={
    {0,{3975,160,920,3200,124,702}},
    {1,{4100,129,1004,3650,123,805}},
    {2,{4210,133,1045,4230,112,721}},
    {4,{4100,180,1010,3700,160,721}},
    {6,{3780,185,980,3100,160,693}},
    {9,{3410,166,970,3940,158,690}},
    {12,{3270,231,1001,4020,231,674}},
    {15,{3690,157,974,4250,122,721}},
    {18,{4070,154,970,3600,144,690}}
};
static const Mark path14[]={
    {0,{3860,118,478,3740,85,1266}},
    {2.5f,{3675,86,525,3640,34,1266}},
    {5,{3470,76,560,3460,31,1266}},
    {7.5f,{3220,89,665,3390,49,1266}},
    {9.2f,{3115,115,765,3400,104,1180}},
    {11,{3140,132,865,3880,116,740}},
    {12.8f,{3300,118,902,3590,70,60}},
    {15.5f,{3585,98,810,3580,36,10}},
    {18,{3785,103,693,3550,54,10}}
};
static const Shot displays=SHOT(0,5,18,3560,434,1514,path14);
static const Shot study=SHOT(2,9,18,4650,1345,4690,path11);
static const Shot stress=SHOT(0,5,18,3560,434,1514,path12);

// Repeatable survey of the other liquid sheets on the US disc. These
// coordinates select the camera and player only. Rendering is unchanged.
typedef struct {
    const char *name;
    unsigned section, above, below;
    int x,y,z,dx,dz;
} PoolRoute;
static const PoolRoute basins[]={
    {"8.2",0x208,6,0,2410,1430,1306,0,1},
    {"9.3-east",0x309,3,4,5380,762,2280,0,1},
    {"9.8",0x809,8,8,5360,152,1430,1,0},
    {"9.9-high",0x909,11,12,1660,812,1504,-1,0},
    {"9.9-ne",0x909,11,12,2720,812,268,0,-1},
    {"9.9-nw",0x909,11,12,1990,812,580,0,-1},
    {"9.9-se",0x909,11,12,2720,812,2730,0,1},
    {"9.9-sw",0x909,11,12,1990,812,2424,0,1},
    {"9.9-low",0x909,14,13,4750,418,1504,1,0}
};
static const PoolRoute *basin;
static Mark survey_path[7];
static Shot survey;

unsigned auriga_section(void) {
    static const unsigned section[]={0x101,0x201,0x102,0x309};
    return basin ? basin->section : section[auriga_chapter];
}

bool auriga_pool_active(void){return basin!=NULL;}

bool auriga_pool(const char *name) {
    for(unsigned i=0;i<sizeof basins/sizeof *basins;i++){
        const PoolRoute *b=&basins[i];
        if(strcmp(name,b->name)) continue;
        basin=b;
        // Seconds, forward travel, lens height, aim offset, horizontal reach.
        static const int path[][5]={
            {0,-45,118,-94,130},{2,-20,58,-50,160},{4,0,0,-10,150},
            {6,18,-76,25,135},{8,22,-86,110,50},{10,0,0,34,154},{12,-30,96,-68,120}
        };
        unsigned n=sizeof path/sizeof *path;
        for(unsigned j=0;j<n;j++){
            const int *p=path[j];
            int x=b->x+p[1]*b->dx, y=b->y+p[2], z=b->z+p[1]*b->dz;
            survey_path[j]=(Mark){p[0],{x,y,z,x+p[4]*b->dx,y+p[3],z+p[4]*b->dz}};
        }
        survey=(Shot){AURIGA_DIVE,b->above,12,{b->x,b->y+36,b->z},survey_path,n};
        return true;
    }
    return false;
}

static const Shot *stage(void) {
    if(basin)return &survey;
    if(auriga_displays)return &displays;
    return auriga_study ? &study : auriga_stress_v1 ? &stress : NULL;
}

// Trigger the chase before the display study too. Placing the player
// in the hall directly left a runner intersecting the opening view.
static unsigned lead_ticks(void) {
    if(!auriga_stress && !auriga_displays)return 0;
    unsigned seconds=0;
    for(unsigned i=0;i<sizeof cuts/sizeof *cuts && cuts[i].chapter==AURIGA_HALL;i++)seconds+=cuts[i].seconds;
    return 60*seconds;
}

unsigned auriga_duration(void){
    if(stage())return lead_ticks()+60*stage()->seconds;
    if(auriga_stress && auriga_chapter==AURIGA_HALL)return lead_ticks();
    unsigned ticks=0;
    for(unsigned i=0;i<sizeof cuts/sizeof *cuts;i++)
        if(cuts[i].chapter==auriga_chapter)ticks+=cuts[i].seconds*60;
    return ticks;
}
// Keep the original simulation clock for the native pursuit. The gate
// must arm before the hall, but switching the player's cell unloads the
// room behind the opening camera. Make both moves during the cut and
// stay black until the two runners and their pursuer have spawned.
enum { GATE_TICK=205, HALL_TICK=213 };
static const Shot *current(float *t){
    unsigned tick=auriga_ticks?auriga_ticks-1:0;
    if(stage() && tick>=lead_ticks()){
        *t=(tick-lead_ticks())/60.f;
        return stage();
    }
    for(unsigned i=0;i<sizeof cuts/sizeof *cuts;i++){
        if(cuts[i].chapter!=auriga_chapter)continue;
        unsigned len=60*cuts[i].seconds;
        if(tick<len){*t=tick/60.f;return &cuts[i];}
        tick-=len;
    }
    *t=0;return cuts;
}
bool auriga_study, auriga_stress, auriga_stress_v1, auriga_displays;
bool auriga_trace, auriga_reference, auriga_hold, auriga_sweep;

const char *auriga_view_name(void) {
    return auriga_hold ? "fixed" : auriga_sweep ? "sweep" : "rail";
}
unsigned auriga_total_ticks(void) {
    if(stage())return auriga_duration();
    unsigned ticks=0;
    for(unsigned i=0;i<sizeof cuts/sizeof *cuts;i++) {
        if(auriga_stress && cuts[i].chapter>AURIGA_INCIDENT)break;
        ticks+=60*cuts[i].seconds;
    }
    return ticks;
}

static const char *const labels[]={
    "arrival", "leap", "ceiling", "pursuit", "gantry", "blast",
    "landing", "vent", "ambush", "basin", "hatch", "screens"
};
_Static_assert(sizeof labels/sizeof *labels==sizeof cuts/sizeof *cuts, "missing AURIGA shot label");

const char *auriga_name(void) {
    float t;
    const Shot *s=current(&t);
    if(s==&survey)return basin->name;
    if(s==&displays)return "displays";
    if(s==&study)return "mist";
    if(s==&stress)return "load";
    return labels[s-cuts];
}

bool auriga_mark(void) {
    float t;
    const Shot *s=current(&t);
    unsigned frame=(unsigned)lroundf(t*60);
    if(s==&survey || s==&displays)return frame%30==15;
    if(s->path==path4 && frame%30==15)return true;
    if(s==&study || s==&stress)return frame%90==45 || (s==&stress && frame==89);
    if(s==cuts && (frame==30 || frame==115 || (!auriga_stress_v1 && (frame==90 || frame==150 || frame==181))))return true;
    // Additional checkpoints around short transients and moving silhouettes.
    if(s->chapter==AURIGA_INCIDENT && s->room==3 && (frame==58 || frame==70))return true;
    if(s->chapter==AURIGA_CORRIDOR && s->room==8 && (frame==60 || frame==112 || frame==690))return true;
    if(s->chapter==AURIGA_DIVE && s->room==6 && (frame==115 || frame==136 || frame==188 || frame==252 || frame==287 || frame==300 || frame==310 || frame==316 || frame==381 || frame==435))return true;
    if(s->chapter==AURIGA_DIVE && s->room==3 && (frame==225 || frame==279 || frame==309 || frame==720 || frame==795 || frame==826 || frame==882 || frame==940))return true;
    if(s->chapter==AURIGA_HALL && s->room==5 && (frame%30==10 || frame==167))return true;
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
    if(basin)return mem_r32(0xa8758) ? basin->below : basin->above;
    if(s->chapter==AURIGA_DIVE && s->room==3 && t>5 && t<14 && mem_r32(0xa8758))return 4;
    if(s->chapter==AURIGA_INCIDENT && s->room==3)return 2;
    return s->room;
}

bool auriga_lamp_on(void) {
    if(auriga_reference || auriga_study)return false;
    if(basin)return true;
    if(auriga_stress && auriga_chapter==AURIGA_HALL)return true;
    float t;
    const Shot *s=current(&t);
    switch(s->chapter) {
    case AURIGA_HALL: return auriga_ticks>258 && auriga_ticks<526;
    case AURIGA_INCIDENT: return s->room==1 && t>4.9f && t<6.4f;
    case AURIGA_CORRIDOR: return (s->room==13 && t>1 && t<6.8f) ||
                                  (s->room==8 && t>3 && t<8.5f);
    case AURIGA_DIVE: return s->room==3 && t>5.6f && t<13;
    default: return false;
    }
}

float auriga_fade(void){
    float t;
    const Shot *s=current(&t);
    float in=(s!=stage() && s>cuts && s[-1].chapter==s->chapter && s[-1].room==s->room)?1.f:t;
    float out=(s!=stage() && s+1<cuts+sizeof cuts/sizeof *cuts && s[1].chapter==s->chapter && s[1].room==s->room)?1.f:s->seconds-t;
    if (!basin && s->chapter==AURIGA_DIVE && s->room==6)out*=2.4f;
    if(s==cuts) {
        in*=.14f;
        if(!auriga_stress_v1)out=((float)GATE_TICK-auriga_ticks)/60.f;
    }
    float f=fmaxf(0.f,fminf(1.f,fminf(in,out)*3.1f));
    return f*f*(3-2*f);
}
void auriga_place(void){
    float t;
    const Shot *s=current(&t);
    bool pool=!basin && s->chapter==AURIGA_DIVE && s->room==3;
    bool immerse=pool && auriga_ticks==289;
    bool airlock=s==cuts && auriga_ticks==(auriga_stress_v1 ? 91 : GATE_TICK);
    bool pursuit=s==cuts && auriga_ticks==HALL_TICK;
    if(t!=0.f && !(basin && (auriga_ticks==241 || auriga_ticks==601)) && !airlock && !pursuit && !immerse && !(pool && auriga_ticks==841))return;
    if(s->chapter==AURIGA_HALL && s->room==5)return;
    unsigned player=mem_r32(0xa49e8)&0x1fffffu;
    if(player<0x10000 || player>0x1ffe00)return;
    const int water[3]={4620,615,2160};
    const int gate[3]={3610,440,2860};
    const int *pos=airlock?gate:pursuit?cuts[1].anchor:immerse?water:s->anchor;
    unsigned room=airlock?2:pursuit?5:immerse?4:s->room;
    int wet[3];
    if(basin){
        room=basin->above;
        if(auriga_hold || auriga_sweep || (t>=4 && t<10)){
            room=basin->below;
            wet[0]=basin->x;wet[1]=basin->y-86;wet[2]=basin->z;
            pos=wet;
        }
    }
    for(unsigned k=0;k<3;k++){
        mem_w32(player+48+4*k,pos[k]*4096);
        mem_w32(player+68+4*k,0);
    }
    mem_w16(player+326,room);
    if(!basin && s->chapter==AURIGA_DIVE && s->room==6)mem_w16(player+62,1744);
    // Redirected stderr may block on a reader at the exact camera cut.
    // Keep the position log for explicit actor diagnostics only.
    if(auriga_trace) LOGI("Auriga","room %u at tick %u, anchor %d %d %d",room,auriga_ticks,
                         pos[0],pos[1],pos[2]);
}
static void sample(float *out){
    float t;
    const Shot *s=current(&t);
    float clock=t;
    if(auriga_hold || auriga_sweep)t=s->seconds*.5f;
    const Mark *flight=s==cuts && auriga_stress_v1 ? opening_v1 : s->path;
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
    if(s->chapter!=AURIGA_CORRIDOR || (!auriga_study && s->room!=8) || t<.15f)return;
    const unsigned room=s->room,slot=auriga_study?11:4;
    unsigned rooms=mem_r32(0xa482c)&0x1fffff;
    if(rooms<0x10000 || rooms+room*8>0x1ffff8 || slot>=mem_r32(rooms+room*8))return;
    unsigned list=mem_r32(rooms+room*8+4)&0x1fffff;
    unsigned at=list+60*slot;
    if(list<0x10000 || at>0x1fffc4 || mem_r8(at+3) || mem_r16(at+36)!=21)return;
    static bool started;
    if(started)return;
    started=true;
    if(room==8) {
        // Ground spawn facing the body in slot 01, plus the guest's 36 unit lift.
        mem_w32(at+4,4963*4096);
        mem_w32(at+8,152*4096);
        mem_w32(at+12,5572*4096);
        mem_w16(at+18,(uint16_t)-1008);
        mem_w16(at+42,0);
        mem_w16(at+56,0xf00);
    }
    uint32_t regs[32],hi=c->hi,lo=c->lo;
    memcpy(regs,c->r,sizeof regs);
    c->r[4]=room;c->r[5]=slot;
    guest_call(c,0x8003cbd8);
    if(auriga_trace) LOGI("Auriga","room %u object %u type 21 -> %d",room,slot,(int)c->r[2]);
    memcpy(c->r,regs,sizeof regs);
    c->hi=hi;c->lo=lo;
}
bool auriga_attached(void) {
    if (basin || !auriga_shot || auriga_chapter!=AURIGA_DIVE || auriga_room()!=6)return false;
    unsigned p=mem_r32(0xa49e8)&0x1fffffu;
    return p>=0x10000 && p<=0x1ffe00 && mem_r8(p+0x171)==9;
}
// The combatants and command stream stay live. Lend only the camera to
// the guest visibility, light and draw passes. Return it before simulation.
void ALIEN_800308B0__orig(CPU *c);
void ALIEN_800308B0(CPU *c) {
    uint32_t cam=mem_r32(0xa49fc)&0x1fffffffu;
    if (!auriga_shot || auriga_attached() || cam<0x10000 || cam>0x1ffe00 || mem_r16(0xa4612)!=auriga_section() ||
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
    if(!auriga_shot || auriga_attached() || cam<0x10000 || cam>0x1ffe00 || mem_r16(0xa4612)!=auriga_section() ||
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
