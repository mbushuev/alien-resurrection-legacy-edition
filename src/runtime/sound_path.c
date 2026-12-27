/* Dynamic acoustic paths on the NTSC-U MAP portals. Only the mixer
 * invokes this code, on the same thread that runs game simulation. */
#include "sound_path.h"
#include "automap.h"
#include "psx.h"
#include <math.h>
#include <string.h>

/* The 90 disc maps have at most 31 rooms and 78 directed portals. */
enum { ROOMS=32, PORTALS=96 };
typedef struct {
    float center[3], edge[2][3], normal[3], inv[2];
    float obstruction;
    int next;
    uint32_t actor;
} Portal;

typedef struct {
    unsigned base, count;
    float cost, distance, door;
    int first, last;
    bool visited;
} Route;

static struct {
    float ear[3];
    Portal portal[PORTALS];
    Route route[ROOMS];
    int rooms, count, listener;
} scene;

static float dot(const float a[3],const float b[3]) {
    return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
}

static float distance3(const float a[3],const float b[3]) {
    float x=b[0]-a[0],y=b[1]-a[1],z=b[2]-a[2];
    return sqrtf(x*x+y*y+z*z);
}

static float unit(float x) { return fminf(1,fmaxf(0,x)); }

/* The four corners of each opening are interleaved with game state.
 * Test the two half-axes in the actual portal plane, including diagonal
 * doors, vertical shafts and entrances on different floors. */
static bool crossing(const Portal *p,const float a[3],const float b[3],float *t) {
    float delta[3],rel[3];
    for (int j=0;j<3;j++) {
        delta[j]=b[j]-a[j];
        rel[j]=p->center[j]-a[j];
    }
    float denom=dot(delta,p->normal);
    if (fabsf(denom)<.0001f) return false;
    float f=dot(rel,p->normal)/denom;
    if (f<=0 || f>=1) return false;
    for (int j=0;j<3;j++) rel[j]-=f*delta[j];
    for (int i=0;i<2;i++)
        if (fabsf(dot(rel,p->edge[i]))*p->inv[i]>1.015f) return false;
    *t=f;
    return true;
}

static void find_routes(void) {
    /* Bounded Dijkstra. A sealed hatch can transmit a muffled signal,
     * but a nearby open route is preferable. Track the first arrival. */
    scene.route[scene.listener].cost=0;
    for (int step=0;step<scene.rooms;step++) {
        int at=-1;
        float best=1e20f;
        for (int i=0;i<scene.rooms;i++) {
            Route *r=&scene.route[i];
            if (!r->visited && r->cost<best) { best=r->cost; at=i; }
        }
        if (at<0) break;
        Route *r=&scene.route[at];
        r->visited=true;
        const float *from=r->last<0 ? scene.ear : scene.portal[r->last].center;
        for (unsigned j=r->base;j<r->base+r->count;j++) {
            Portal *p=&scene.portal[j];
            if (p->next<0 || p->next>=scene.rooms) continue;
            Route *dest=&scene.route[p->next];
            float leg=distance3(from,p->center);
            float cost=best+leg+48+900*p->obstruction;
            if (cost>=dest->cost) continue;
            dest->cost=cost;
            dest->distance=r->distance+leg;
            dest->door=1-(1-r->door)*(1-p->obstruction);
            dest->first=r->first<0 ? (int)j : r->first;
            dest->last=(int)j;
        }
    }
}

bool sound_path_begin(const float ear[3]) {
    uint32_t map=mem_r32(0xa4758)&0x1fffffff;
    if (!map_sound_begin()) return false;
    scene.listener=map_sound_room(ear);
    if (scene.listener<0) return false;
    uint32_t base=mem_r32(map+28)&0x1fffffff;
    uint32_t rooms=mem_r32(map+32)&0x1fffffff;
    scene.rooms=mem_r16(map+50);
    scene.count=mem_r16(map+48);
    if (base<0x10000 || scene.count>PORTALS || base>0x200000-32u*scene.count ||
        scene.rooms>ROOMS || scene.listener>=scene.rooms) return false;
    memcpy(scene.ear,ear,sizeof scene.ear);
    for (int i=0;i<scene.rooms;i++) {
        uint32_t rec=rooms+i*40;
        Route r={.base=mem_r16(rec+20),.count=mem_r16(rec+22),
                 .cost=1e20f,.first=-1,.last=-1};
        if (r.base+r.count>(unsigned)scene.count) return false;
        scene.route[i]=r;
    }
    for (int i=0;i<scene.count;i++) {
        Portal *p=&scene.portal[i];
        uint32_t rec=base+32*i;
        p->next=(int16_t)mem_r16(rec+6);
        p->obstruction=mem_r16(rec+14) ? 1.f : 0.f;
        p->actor=0;
        for (int k=0;k<3;k++) {
            uint32_t a=rec+2*k;
            float v=(int16_t)mem_r16(a);
            p->center[k]=.5f*(v+(int16_t)mem_r16(a+16));
            p->edge[0][k]=.5f*((int16_t)mem_r16(a+8)-v);
            p->edge[1][k]=.5f*((int16_t)mem_r16(a+24)-v);
        }
        for (int k=0;k<2;k++)
            p->inv[k]=1.f/fmaxf(1,dot(p->edge[k],p->edge[k]));
        for (int k=0;k<3;k++) {
            int u=(k+1)%3,v=(k+2)%3;
            p->normal[k]=p->edge[0][u]*p->edge[1][v]-p->edge[0][v]*p->edge[1][u];
        }
    }
    /* 80074570/800745A4 attach both directed portals to a type 245
     * door. 80074338 toggles their flags at first motion, much earlier
     * than the actual panel travel at state+6 reaches its open limit. */
    for (unsigned i=0;i<96;i++) {
        uint32_t o=0x10d1d0+388*i;
        if (!mem_r8(o+384) || mem_r16(o+322)!=245) continue;
        uint32_t state=mem_r32(o+100)&0x1fffffff;
        if (state<0x10000 || state>0x200000-28 || (state&3)) continue;
        float open=unit((int16_t)mem_r16(state+6)/3686.f);
        if (mem_r8(o+369)==2) open=1;
        for (int j=0;j<2;j++) {
            uint32_t offset=(mem_r32(state+20+4*j)&0x1fffffff)-base;
            if (offset>=32u*scene.count || offset%32) continue;
            Portal *p=&scene.portal[offset/32];
            p->actor=o;
            p->obstruction=1-sqrtf(open);
        }
    }
    find_routes();
    return true;
}

void sound_path_walls(float spans[6]) {
    for (int j=0;j<6;j++) {
        float end[3];
        memcpy(end,scene.ear,sizeof end);
        end[j/2]+=((j&1)?1:-1)*spans[j];
        float ratio=1;
        for (int i=0;i<scene.count;i++) {
            Portal *p=&scene.portal[i];
            float t;
            if (p->obstruction>0 && crossing(p,scene.ear,end,&t))
                ratio=fminf(ratio,1-p->obstruction*(1-t));
        }
        spans[j]*=ratio;
    }
}

/* A pillar or bend inside one room has no portal. Search both sides for
 * a short two-segment route. Reject guesses through the static hull. */
static bool around_corner(const float a[3],const float b[3],float via[3]) {
    float dx=b[0]-a[0],dz=b[2]-a[2],length=sqrtf(dx*dx+dz*dz);
    if (length<48) return false;
    float point[3];
    for (float r=48;r<=384 && r<length;r*=2) {
        for (int side=-1;side<=1;side+=2) {
            point[0]=.5f*(a[0]+b[0])+side*r*dz/length;
            point[1]=.5f*(a[1]+b[1]);
            point[2]=.5f*(a[2]+b[2])-side*r*dx/length;
            if (map_sound_room(point)>=0 && map_sound_clear(a,point) && map_sound_clear(point,b)) {
                memcpy(via,point,sizeof point);
                return true;
            }
        }
    }
    return false;
}

SoundPath sound_path_to(const float emitter[3],uint32_t actor) {
    const float *ear=scene.ear;
    /* Door templates place the motor at the sill, sometimes below the
     * playable hull. Evaluate its propagation from the portal centre. */
    bool motor=false;
    if (actor && mem_r16(actor+322)==245)
        for (int i=0;i<scene.count;i++) {
            if (scene.portal[i].actor!=actor) continue;
            emitter=scene.portal[i].center;
            motor=true;
            break;
        }
    SoundPath result={.listener=scene.listener,.source=map_sound_room(emitter)};
    float length=distance3(ear,emitter);
    if (length<24) return result;
    /* A motor radiates from its own frame. Do not muffle it behind the
     * very panel it drives. Other doors on the same ray still apply. */
    float closest=1;
    for (int i=0;i<scene.count;i++) {
        Portal *p=&scene.portal[i];
        float t;
        if (p->obstruction<=0 || (actor && actor==p->actor) || !crossing(p,ear,emitter,&t)) continue;
        result.door=fmaxf(result.door,p->obstruction);
        if (t<closest) {
            memcpy(result.via,p->center,sizeof result.via);
            closest=t;
        }
    }
    bool clear=map_sound_clear(ear,emitter);
    Route *r=result.source<0 ? NULL : &scene.route[result.source];
    /* Grazing a jamb can miss the rectangle by a fraction of a unit.
     * A clear BSP segment still has to get through the connecting door. */
    if (!motor && r && r->first>=0 && r->door>0 && result.door==0) {
        result.door=r->door;
        memcpy(result.via,scene.portal[r->first].center,sizeof result.via);
    }
    if (clear && result.door==0) return result;
    if (r && r->first>=0) {
        float travel=r->distance+distance3(scene.portal[r->last].center,emitter);
        if (!clear || (r->door<result.door && travel<length+740)) {
            memcpy(result.via,scene.portal[r->first].center,sizeof result.via);
            result.door=r->door;
            result.bend=.36f+.38f*unit((travel-length)/fmaxf(220,length));
        }
    }
    if (!clear && !result.bend)
        result.bend=around_corner(ear,emitter,result.via) ? .48f : .89f;
    result.redirected=(result.bend>0 && result.bend<.89f) || result.door>0;
    return result;
}
