/* NTSC-U MAP render lists. These are the textured surfaces, separate from
 * both the collision nodes and the view-dependent PSX ordering table. */
#include "ar_section_scene.h"
#include <stdlib.h>
#include <math.h>
#include <string.h>

static unsigned word(const uint8_t *p) { return p[0] | p[1]<<8; }
static unsigned addr(const uint8_t *p) {
    return (word(p) | ((uint32_t)word(p+2)<<16)) & 0x1fffffffu;
}
static bool valid(unsigned p, unsigned n, unsigned stride) {
    return p>=0x10000 && !(p&3) && p<0x200000 && n<=(0x200000-p)/stride;
}

// The render list contains the entire MAP. Its adjacent rooms can share a
// wall or even a floor height without sharing a path for light. Cull only
// disconnected sets. The actual aperture within a connected set is still
// tested against the moving triangles, including during door travel.
static uint32_t containing(const LightRooms *s,const float p[3],float margin) {
    uint32_t found=0;
    for (unsigned i=0;i<s->count;i++) {
        const int16_t *b=s->box[i];
        if (p[0]>=b[0]-margin && p[0]<=b[3]+margin &&
            p[1]>=b[1]-margin && p[1]<=b[4]+margin &&
            p[2]>=b[2]-margin && p[2]<=b[5]+margin) found|=1u<<i;
    }
    return found;
}

bool section_light_reachable(const LightRooms *s,const float p[3]) {
    if (!s->reachable) return true;
    // Keep a fixture embedded in a wall if either adjacent box is lit.
    uint32_t rooms=containing(s,p,8);
    return !rooms || (rooms&s->reachable)!=0;
}

// Approximate the region of visible receivers with widening spheres
// along the optical axis. Distance to the box, not its centre: walking
// across an open doorway should not transfer the whole budget at once.
// This is a scheduling hint only. It never opens a path through a door.
void section_rank_rooms(LightRooms *s,const float eye[3],const float forward[3]) {
    if (!s->reachable) return;
    // A distant room can be reachable via a side corridor even though
    // the view axis crosses a solid wall. Reduce the importance of all
    // later samples smoothly as the gap grows. Not an occlusion test.
    float transmission=1;
    for (int k=0;k<=12;k++) {
        float point[3], depth=128.f*k, width=180+0.42f*depth;
        for (int j=0;j<3;j++) point[j]=eye[j]+forward[j]*depth;
        float gap2=width*width;
        for (unsigned i=0;i<s->count;i++) {
            if (!(s->reachable & (1u<<i))) continue;
            const int16_t *b=s->box[i];
            float d2=0;
            for (int j=0;j<3;j++) {
                float x=point[j];
                float d=x<b[j] ? b[j]-x : x>b[j+3] ? x-b[j+3] : 0;
                d2+=d*d;
            }
            gap2=fminf(gap2,d2);
            float w=width*width/(width*width+d2);
            float influence=transmission*w*w;
            s->priority[i]=k ? fmaxf(s->priority[i],influence) : influence;
        }
        transmission*=128*128/(128*128+gap2);
    }
}

float section_panel_priority(const LightRooms *s,const float p[3]) {
    if (!s->reachable) return 1;
    uint32_t mask=containing(s,p,8)&s->reachable;
    if (!mask) return 1;
    float best=0;
    for (unsigned i=0;mask;i++,mask>>=1)
        if (mask&1) best=fmaxf(best,s->priority[i]);
    return 0.04f+0.96f*best;
}

// Only taper the residual light as the gap seals. Primary visibility
// still uses the actual sliding mesh. Overlapping room bounds and an
// alternative open corridor must keep the unobstructed contribution.
float section_panel_aperture(const LightRooms *s,const float p[3]) {
    if (!s->reachable) return 1;
    uint32_t mask=containing(s,p,8);
    if (!mask) return 1;
    float t=0;
    for (unsigned i=0;mask;i++,mask>>=1)
        if (mask&1) t=fmaxf(t,s->aperture[i]);
    return t*t*(3-2*t);
}

void section_light_rooms(LightRooms *s,const uint8_t *ram,const float eye[3]) {
    *s=(LightRooms){0};
    unsigned map=addr(ram+0xa4758);
    if (!valid(map,1,64)) return;
    unsigned base=addr(ram+map+28), rooms=addr(ram+map+32);
    unsigned n=word(ram+map+50), portals=word(ram+map+48);
    if (!n || n>32 || !portals || portals>256 ||
        !valid(rooms,n,40) || !valid(base,portals,32)) return;
    uint16_t opening[256];
    enum { CLEAR=1024 }; // first quarter of Q12 travel
    for (unsigned j=0;j<portals;j++) opening[j]=word(ram+base+32*j+14) ? 0 : CLEAR;
    // The guest flips the portal flag before the panels start travelling.
    // Use the physical opening on both directed edges (0x74570/0x745a4).
    for (unsigned i=0;i<96;i++) {
        const uint8_t *o=ram+0x10d1d0+388*i;
        if (!o[384] || word(o+322)!=245) continue;
        unsigned state=addr(o+100);
        if (!valid(state,1,28)) continue;
        for (int j=0;j<2;j++) {
            unsigned off=addr(ram+state+20+4*j)-base;
            if (off<32*portals && off%32==0) {
                int travel=(int16_t)word(ram+state+6);
                opening[off/32]=o[369]==2 || travel>=CLEAR ? CLEAR : travel>0 ? travel : 0;
            }
        }
    }
    uint16_t link[32][32]={{0}};
    for (unsigned i=0;i<n;i++) {
        const uint8_t *r=ram+rooms+i*40;
        unsigned first=word(r+20), count=word(r+22);
        if (first+count>portals) return;
        for (int j=0;j<6;j++) s->box[i][j]=(int16_t)word(r+28+j*2);
        for (int j=0;j<3;j++) if (s->box[i][j]>s->box[i][j+3]) return;
        for (unsigned j=first;j<first+count;j++) {
            unsigned to=word(ram+base+j*32+6);
            if (to==65535 || !opening[j]) continue;
            if (to>=n) return;
            if (opening[j]>link[i][to]) link[i][to]=link[to][i]=opening[j];
        }
    }
    s->count=n;
    // Widest path through the portal graph. Propagate improvements only,
    // including a later, wider route around a partly closed door.
    uint32_t frontier=containing(s,eye,0);
    for (unsigned i=0;i<n;i++) if (frontier&(1u<<i)) s->aperture[i]=1;
    while (frontier) {
        s->reachable|=frontier;
        uint32_t next=0;
        for (unsigned i=0;i<n;i++) if (frontier&(1u<<i)) {
            for (unsigned j=0;j<n;j++) if (link[i][j]) {
                float t=fminf(s->aperture[i],link[i][j]*(1.f/CLEAR));
                if (t>s->aperture[j]) {
                    s->aperture[j]=t;
                    next|=1u<<j;
                }
            }
        }
        frontier=next;
    }
}

enum { MATERIALS=SECTION_MATERIALS };

// Classify by the current guest material, including sub-rectangles produced
// by triangle clipping. A palette alone does not identify a monster.
static struct {
    unsigned count,models;
    const uint8_t *ram;
    struct { unsigned mesh,first,adult,coat; } model[34-18+1];
    uint16_t head[256];
    struct Tile { unsigned page, palette, lo, hi, next, kind; } tile[512];
} coatings;

// Keep separate footprints. Two pools using the same moving atlas cell
// can have different heights or a dry corridor between them.
static struct {
    unsigned count;
    uint8_t hits[MATERIALS];
    struct WaterTile {
        int16_t x0,z0,x1,z1,y;
        uint16_t material;
        int16_t x[4],z[4];
    } tiles[2048];
} pools;

// The circular cistern has angled banks. Bounding boxes alone also
// capture a wedge of dry floor at each corner. Use PSX strip order.
static bool water_triangle(const struct WaterTile *t,int a,const float eye[3]) {
    bool left=false,right=false;
    for(int i=0;i<3;i++){
        int j=a+i,k=a+(i+1)%3;
        float dx=t->x[k]-t->x[j],dz=t->z[k]-t->z[j];
        float side=dx*(eye[2]-t->z[j])-dz*(eye[0]-t->x[j]);
        left|=side>0.f;
        right|=side<0.f;
    }
    return left!=right;
}

bool section_water_level(const float eye[3],float *height) {
    float best=1e9f;
    bool found=false;
    for (unsigned i=0;i<pools.count;i++) {
        const struct WaterTile *t=pools.tiles+i;
        if (pools.hits[t->material]<4 ||
            eye[0]<t->x0 || eye[0]>t->x1 || eye[2]<t->z0 || eye[2]>t->z1) continue;
        if (!water_triangle(t,0,eye) && !water_triangle(t,1,eye)) continue;
        float distance=fabsf(eye[1]-t->y);
        if (distance<best) {
            best=distance;
            *height=t->y;
            found=true;
        }
    }
    return found;
}

// Reactions live in MAP space and are sampled once per displayed game
// tick, independently of the number of camera passes or water draw calls.
typedef struct {
    float x,y,z,travel;
    unsigned type;
    bool wet;
} WakeTrack;
typedef struct {
    float x,y,z;
    uint64_t tick;
    bool impact;
    float axis_x,axis_z;
} WakePulse;
static struct {
    unsigned section,count;
    uint64_t tick;
    WakeTrack tracks[96];
    unsigned swimmer;
    float vx,vz,crest;
    float origin[3];
    WakePulse pulse[WATER_SLOTS];
} wakes;

void section_water_reset(void) {
    memset(&wakes,0,sizeof wakes);
}

static void pulse(float x,float y,float z,uint64_t tick,bool impact,float axis_x,float axis_z) {
    // Coalesce neighbouring shotgun pellets. Reserve young impacts when
    // a fast swimmer and several other actors are crossing together.
    unsigned drop=0;
    for (unsigned i=0;i<wakes.count;i++) {
        WakePulse *p=wakes.pulse+i;
        float dx=x-p->x,dz=z-p->z;
        if (p->impact==impact && p->y==y && tick-p->tick<4 && dx*dx+dz*dz<144) return;
        if (wakes.pulse[drop].impact && !p->impact) drop=i;
    }
    if (wakes.count==WATER_SLOTS) {
        if (!impact && wakes.pulse[drop].impact && tick-wakes.pulse[drop].tick<22) return;
        --wakes.count;
        memmove(wakes.pulse+drop,wakes.pulse+drop+1,(wakes.count-drop)*sizeof(WakePulse));
    }
    wakes.pulse[wakes.count++]=(WakePulse){x,y,z,tick,impact,axis_x,axis_z};
}

bool section_water_shot(const float a[3],const float b[3],unsigned section,uint64_t tick) {
    if (section!=wakes.section || tick-wakes.tick>6 || fabsf(a[1]-b[1])<.01f) return false;
    // The game already clipped the ray to a wall, prop or actor. Find the
    // first actual strip triangle on that finite segment, including shots
    // fired from below. Never extend it behind the original hit.
    float best=2.f,point[3]={0};
    for (unsigned i=0;i<pools.count;i++) {
        const struct WaterTile *t=pools.tiles+i;
        if (pools.hits[t->material]<4) continue;
        float u=(t->y-a[1])/(b[1]-a[1]);
        if (u<0 || u>1 || u>=best) continue;
        float p[3]={a[0]+u*(b[0]-a[0]),t->y,a[2]+u*(b[2]-a[2])};
        if (p[0]<t->x0 || p[0]>t->x1 || p[2]<t->z0 || p[2]>t->z1) continue;
        if (water_triangle(t,0,p) || water_triangle(t,1,p)) {
            best=u;
            memcpy(point,p,sizeof point);
        }
    }
    if (best>1) return false;
    pulse(point[0],point[1],point[2],tick,true,0,0);
    return true;
}

static float coordinate(const uint8_t *p) {
    int32_t v;
    memcpy(&v,p,4);
    return v/4096.f;
}

void section_water_tick(const uint8_t *ram,unsigned section,uint64_t tick,RebornWake *out) {
    memset(out,0,sizeof *out);
    if (!pools.count || !section) {
        if (wakes.section) section_water_reset();
        return;
    }
    if (section!=wakes.section || tick-wakes.tick>6) section_water_reset();
    if (wakes.section!=section || wakes.tick!=tick) {
        unsigned player=addr(ram+0xa49e8);
        bool skimming=false;
        wakes.section=section;
        wakes.tick=tick;
        for (unsigned i=0;i<96;i++) {
            const uint8_t *o=ram+0x10d1d0+i*388;
            unsigned type=word(o+322);
            WakeTrack *last=wakes.tracks+i;
            if (!o[384] || !type || type>34 || type==18 || type==33 ||
                ((unsigned)(o-ram)!=player && !valid(addr(o+96),1,4))) {
                last->type=0;
                continue;
            }
            float p[3]={coordinate(o+48),coordinate(o+52),coordinate(o+56)};
            float h=0;
            bool covers=section_water_level(p,&h);
            float radius=type==19 ? 14.f : 54.f;
            bool wet=covers && p[1]<h+radius && p[1]>h-radius;
            float dx=p[0]-last->x,dy=p[1]-last->y,dz=p[2]-last->z;
            float d2=dx*dx+dz*dz,travel=0;
            if (last->type==type && d2+dy*dy<96.f*96.f && covers) {
                if (!last->wet && last->y>=h+radius && p[1]<h+radius && dy< -2.f)
                    pulse(p[0],h,p[2],tick,true,0,0);
                if (wet) {
                    float step=sqrtf(d2);
                    // The lateral trail is behind a first-person swimmer.
                    // Drive the leading crest by filtered body velocity in
                    // MAP space, independent of aim and camera rotation.
                    if ((unsigned)(o-ram)==player && last->wet) {
                        skimming=true;
                        if (wakes.swimmer!=player) {
                            wakes.swimmer=player;
                            wakes.vx=wakes.vz=wakes.crest=0.f;
                        }
                        float f=.22f/fmaxf(1.f,step/7.f);
                        wakes.vx=.78f*wakes.vx+f*dx;
                        wakes.vz=.78f*wakes.vz+f*dz;
                        wakes.crest=fmodf(wakes.crest+step*.053f,6.2831853f);
                        wakes.origin[0]=p[0];
                        wakes.origin[1]=p[2];
                        wakes.origin[2]=h;
                    }
                    travel=last->travel+(step>.05f ? step : 0.f);
                    if (travel>=15.f && step>.05f) {
                        pulse(p[0],h,p[2],tick,false,dx/step,dz/step);
                        travel=fmodf(travel,15.f);
                    }
                }
            }
            *last=(WakeTrack){p[0],p[1],p[2],travel,type,wet};
        }
        if (!skimming) wakes.swimmer=0;
    }
    if (wakes.swimmer) {
        float speed=sqrtf(wakes.vx*wakes.vx+wakes.vz*wakes.vz);
        if (speed>.08f) {
            float depth=fabsf(coordinate(ram+wakes.swimmer+52)-wakes.origin[2]);
            float contact=fmaxf(0.f,1.f-fmaxf(0.f,depth-24.f)/30.f);
            memcpy(&out->v[0][1],wakes.origin,sizeof wakes.origin);
            out->bow[0]=wakes.vx/speed;
            out->bow[1]=wakes.vz/speed;
            out->bow[2]=contact*fminf(1.f,(speed-.08f)*.4f);
            out->bow[3]=3.f*sinf(wakes.crest);
        }
    }
    unsigned n=0;
    for (unsigned i=0;i<wakes.count;i++) {
        WakePulse p=wakes.pulse[i];
        uint64_t age=tick-p.tick;
        if (age>=72) continue;
        wakes.pulse[n++]=p;
        out->direction[n-1][0]=p.axis_x;
        out->direction[n-1][1]=p.axis_z;
        out->v[n][0]=p.x;
        out->v[n][1]=p.z;
        out->v[n][2]=p.y;
        out->v[n][3]=p.impact ? -1.f-age : (float)age;
    }
    wakes.count=n;
    out->v[0][0]=(float)n;
}

// Adjacent skins and their base layers tend to share the same low
// palette byte. Hash the full normalized pair before testing UV bounds.
static unsigned coating_bucket(unsigned page,unsigned palette) {
    return ((page&0x19f)*73u ^ palette ^ (palette>>8)*31u)&255;
}

static void add_coating(const uint8_t *uv,unsigned kind) {
    unsigned page=word(uv+6)&0x19f, palette=word(uv+2)&0x7fff;
    if (coatings.count>=512 || page>=256) return;
    unsigned bucket=coating_bucket(page,palette);
    unsigned i=++coatings.count;
    coatings.tile[i-1]=(struct Tile){page,palette,word(uv),word(uv+10),
                                    coatings.head[bucket],kind};
    coatings.head[bucket]=(uint16_t)i;
}

// Internal tag, never copied into guest TPAGE or renderer flags.
enum { VIEW_TILE=0x10000u };
static unsigned coating_at(unsigned page,unsigned palette,unsigned rect,unsigned layer) {
    palette &= 0x7fff;
    for (unsigned i=coatings.head[coating_bucket(page,palette)];i;) {
        const struct Tile *p=&coatings.tile[i-1];
        if (p->page==(page&0x19f) && p->palette==palette && (p->kind&VIEW_TILE)==layer &&
            (rect&255)>=(p->lo&255) && ((rect>>8)&255)>=(p->lo>>8) &&
            ((rect>>16)&255)<=(p->hi&255) && (rect>>24)<=(p->hi>>8))
            return p->kind&~VIEW_TILE;
        i=p->next;
    }
    return 0;
}

RebornMaterialTag section_coating(unsigned page,unsigned palette,unsigned rect) {
    return coating_at(page,palette,rect,0);
}

RebornMaterialTag section_grab_coating(unsigned page,unsigned palette,unsigned rect) {
    return coating_at(page,palette,rect,VIEW_TILE);
}

// Build only when a coated triangle actually reaches the renderer.
// Indices live for one guest frame, just like the atlas rectangles.
// A pose, clipping or a reused strip can make UVs alone ambiguous.
enum { SKIN_BUCKETS=1024, SKIN_FACES=2048 };
static struct {
    unsigned count;
    bool ready;
    uint16_t head[SKIN_BUCKETS];
    struct SkinFace {
        uint16_t page, palette, uv[3], next;
        unsigned pos[3], zone;
        const SkinOutlet *outlet;
    } face[SKIN_FACES];
    SkinOutlet outlets[34-18+1][3];
} skin_index;

static unsigned skin_hash(unsigned palette,const uint16_t uv[3]) {
    return ((palette+uv[0]*31u+uv[1]*113u+uv[2]*197u)*2654435761u)>>22;
}

// The head, neck and tail of a US adult reuse identical TPAGE, CLUT
// and even tile bounds. Only a matched rigid part can identify them.
// Values are shared with shell_gloss() in skin.glsl.
static unsigned shell_zone(unsigned adult,unsigned part,unsigned tex,const uint8_t *rect) {
    if (!adult) return 1;
    if (part>=18) return 4;
    if (part==4 || part==8 || part==13 || part==17) return 3;
    if (part==0 || part==10) return 2;
    if (part!=1) return 1;
    if (tex==8*16 && !(word(rect)&0x3f3f) && word(rect+10)==word(rect)+0x3f3f)
        return adult==21 ? 6 : 7;
    return 5;
}

// Locate the two wet corners on the dental strip, including its hidden
// triangles. The two adult atlases rotate this patch by 90 degrees.
static void lip_points(const uint8_t *ram,const struct SkinFace *f,SkinOutlet *o) {
    float x[3],y[3];
    for (int i=0;i<3;i++) {
        int u=f->uv[i]&63,v=(f->uv[i]>>8)&63;
        x[i]=f->zone==6 ? v-36 : u;
        y[i]=f->zone==6 ? u : v-1;
    }
    float ax=x[1]-x[0],ay=y[1]-y[0],bx=x[2]-x[0],by=y[2]-y[0];
    float det=ax*by-ay*bx;
    if (fabsf(det)<1) return;
    for (int j=0;j<2;j++) {
        float dx=3.2f+9.6f*j-x[0],dy=57.7f-y[0];
        float u=(dx*by-dy*bx)/det,v=(dy*ax-dx*ay)/det;
        if (u<0 || v<0 || u+v>1) continue;
        for (int k=0;k<3;k++) {
            unsigned off=k==2 ? 8 : k*2;
            float p=(int16_t)word(ram+f->pos[0]+off);
            o->point[j][k]=p+u*((int16_t)word(ram+f->pos[1]+off)-p)
                            +v*((int16_t)word(ram+f->pos[2]+off)-p);
        }
        o->mask|=1u<<j;
    }
}

static void index_skin(const uint8_t *ram,unsigned model) {
    unsigned mesh=coatings.model[model].mesh,first=coatings.model[model].first;
    unsigned adult=coatings.model[model].adult,coat=coatings.model[model].coat;
    const uint8_t *h=ram+mesh;
    unsigned list=addr(h+4),verts=addr(h+8),faces=addr(h+12);
    unsigned parts=word(h+18),total=word(h+20),remaining=total;
    if (!parts || parts>128 || !valid(list,parts,12) || !valid(verts,1,12) ||
        faces<=verts || (faces-verts)%12 || !valid(faces,total,20) || total>SKIN_FACES) return;
    for (unsigned j=0;j<parts;j++) {
        const uint8_t *part=ram+list+12*j;
        unsigned base=verts+12*word(part+2),begin=word(part+6),end=begin+word(part+4);
        if (end>total || end-begin>remaining || end-begin>SKIN_FACES-skin_index.count) return;
        remaining-=end-begin;
        unsigned kind=adult && j==1 ? SKIN_LIP : adult && j==10 ? SKIN_HIP :
            !j && (adult || coat==COAT_QUEEN || coat==COAT_NEWBORN) ? SKIN_RIB : 0;
        SkinOutlet *out=kind ? &skin_index.outlets[model][kind-1] : NULL;
        if (out) *out=(SkinOutlet){.kind=kind};
        for (unsigned k=begin;k<end;k++) {
            const uint8_t *t=ram+faces+20*k;
            unsigned tex=word(t+6);
            if ((tex&15) || tex/16>=h[22]) continue;
            const uint8_t *rect=ram+0xb94c8+16*first+tex;
            struct SkinFace *f=&skin_index.face[skin_index.count];
            f->palette=word(rect+2)&0x7fff;
            f->page=word(rect+6)&0x19f;
            f->zone=shell_zone(adult,j,tex,rect);
            for (int c=0;c<3;c++) {
                unsigned offset=word(t+2*c);
                if (offset%12 || base+offset+12>faces) return;
                f->pos[c]=base+offset;
                f->uv[c]=(uint16_t)(word(rect)+word(t+8+4*c));
            }
            f->outlet=out;
            if (out && kind==SKIN_LIP) {
                if (f->zone==6 || f->zone==7) lip_points(ram,f,out);
            } else if (out) {
                // Pick a real low outer vertex on each side, once per
                // rigid part. Avoid switching edges as the pose rotates.
                for (int c=0;c<3;c++) {
                    const uint8_t *v=ram+f->pos[c];
                    float x=(int16_t)word(v),y=(int16_t)word(v+2),z=(int16_t)word(v+8);
                    int side=x>0;
                    float *p=out->point[side];
                    if (!(out->mask&(1u<<side)) || z-.25f*fabsf(x)<p[2]-.25f*fabsf(p[0])) {
                        p[0]=x; p[1]=y; p[2]=z;
                        out->mask|=1u<<side;
                    }
                }
            }
            unsigned b=skin_hash(f->palette,f->uv);
            f->next=skin_index.head[b];
            skin_index.head[b]=(uint16_t)++skin_index.count;
        }
    }
}

// Compare the three squared edge lengths up to a common actor scale.
// Rejected matches use the original angle-weighted renderer normals.
bool section_skin_face(unsigned page,unsigned palette,const uint16_t uv[3],
                       const float edges[3],float pos[3][3],float normals[3][3],unsigned *zone,const SkinOutlet **outlet) {
    *zone=1;
    *outlet=NULL;
    if (!skin_index.ready) {
        memset(skin_index.head,0,sizeof skin_index.head);
        skin_index.count=0;
        for (unsigned i=0;i<coatings.models;i++)
            index_skin(coatings.ram,i);
        skin_index.ready=true;
    }
    palette&=0x7fff;
    const struct SkinFace *hit=NULL;
    float best=.045f,second=1.f;
    for (unsigned i=skin_index.head[skin_hash(palette,uv)];i;) {
        const struct SkinFace *f=&skin_index.face[i-1];
        i=f->next;
        if (f->page!=(page&0x19f) || f->palette!=palette || memcmp(uv,f->uv,sizeof f->uv)) continue;
        float p[3][3];
        for (int c=0;c<3;c++) {
            const uint8_t *v=coatings.ram+f->pos[c];
            p[c][0]=(int16_t)word(v);
            p[c][1]=(int16_t)word(v+2);
            p[c][2]=(int16_t)word(v+8);
        }
        float lo=1e30f,hi=0;
        for (int c=0;c<3;c++) {
            float size=0;
            for (int k=0;k<3;k++) {
                float delta=p[(c+1)%3][k]-p[c][k];
                size+=delta*delta;
            }
            float scale=edges[c]/fmaxf(size,1.f);
            lo=fminf(lo,scale);
            hi=fmaxf(hi,scale);
        }
        if (lo<1e-8f) continue;
        float error=hi/lo-1.f;
        if (error>=best) { second=fminf(second,error); continue; }
        second=hit ? best : second;
        best=error;
        hit=f;
        memcpy(pos,p,sizeof p);
    }
    if (!hit || second<best+.006f) return false;
    for (int c=0;c<3;c++) {
        const uint8_t *v=coatings.ram+hit->pos[c];
        normals[c][0]=(int16_t)word(v+4)/4096.f;
        normals[c][1]=(int16_t)word(v+6)/4096.f;
        normals[c][2]=(int16_t)word(v+10)/4096.f;
        float d=0;
        for (int k=0;k<3;k++) d+=normals[c][k]*normals[c][k];
        if (d<.9f || d>1.1f) return false;
    }
    *zone=hit->zone;
    if (hit->outlet && hit->outlet->mask==3) *outlet=hit->outlet;
    return true;
}

// USA object table at 0x8009905c. Keys follow the active model index,
// not the level number or the tint of the current palette.
static unsigned creature_coat(unsigned type) {
    switch (type) {
    case 18: case 34: return COAT_EGG;
    case 19: return COAT_HUGGER;
    case 20: return COAT_BURSTER;
    case 21: case 22: return COAT_ADULT;
    case 23: return COAT_NEWBORN;
    case 24: case 25: return COAT_QUEEN;
    default: return type>=26 && type<=32 ? COAT_CLONE : 0;
    }
}

static void coat_model(const uint8_t *ram,unsigned type,unsigned first_map,unsigned coat) {
    unsigned model=ram[0x990fc+24*type+15];
    if (model>=64) return;
    unsigned mesh=addr(ram+0xb91c8+model*4);
    if (!valid(mesh,1,24)) return;
    unsigned first=word(ram+0xb92c8+2*type), n=ram[mesh+22];
    // first_map separates common actors from MAP textures. A
    // section can load its own actors (queen, variants, clones)
    // after the MAP. Bound those by the resident atlas instead.
    if (!n || first+n>MATERIALS || (first<first_map && first+n>first_map) ||
        !valid(addr(ram+mesh+12),word(ram+mesh+20),20)) return;
    if (coatings.models>=sizeof coatings.model/sizeof coatings.model[0]) return;
    coatings.model[coatings.models].mesh=mesh;
    coatings.model[coatings.models].coat=coat;
    bool adult=(type==21 || type==22) && n==11 && word(ram+mesh+16)==25 &&
               word(ram+mesh+18)==25 && word(ram+mesh+20)==(type==21 ? 318 : 382);
    coatings.model[coatings.models].adult=adult ? type : 0;
    coatings.model[coatings.models++].first=first;
    for (unsigned k=0;k<n;k++) add_coating(ram+0xb94c8+16*(first+k),coat);
}

void section_coatings(const uint8_t *ram, bool skins, bool water) {
    skin_index.ready=false;
    coatings.ram=ram;
    coatings.models=0;
    memset(coatings.head,0,sizeof coatings.head);
    coatings.count=0;
    pools.count=0;
    memset(pools.hits,0,sizeof pools.hits);
    unsigned first_map=word(ram+0xa474c);
    if (first_map>MATERIALS) return;
    if (skins) {
        unsigned seen=0;
        for (unsigned i=0;i<96;i++) {
            const uint8_t *o=ram+0x10d1d0+388*i;
            unsigned type=word(o+322);
            if (!o[384]) continue;
            unsigned coat=creature_coat(type);
            if (!coat) continue;
            unsigned bit=1u<<(type-18);
            if (seen&bit) continue;
            seen|=bit;
            coat_model(ram,type,first_map,coat);
        }
        // The grab retires object 19 and renders a separate mesh in the
        // weapon layer. Only accept that mesh while the victim is held.
        unsigned player=addr(ram+0xa49e8);
        if (valid(player,1,388) && ram[player+0x171]==9) {
            coat_model(ram,228,first_map,COAT_HUGGER|VIEW_TILE);
        }
    }
    if (!water) return;
    // A liquid sheet consists of multiple horizontal,
    // two-sided blended MAP quads with a scrolling texture. Re-read
    // atlas origins each flip. A one-off decal or pane is not a pool.
    unsigned map=addr(ram+0xa4758);
    if (!valid(map,1,64)) return;
    unsigned nv=word(ram+map+40),nq=word(ram+map+44);
    unsigned v=addr(ram+map),q=addr(ram+map+8);
    if (v!=map+64 || !valid(v,nv,12) || !valid(q,nq,12)) return;
    for (unsigned i=0;i<nq;i++) {
        const uint8_t *f=ram+q+i*12;
        if (word(f+10)!=0x4200) continue;
        unsigned id=word(f+8);
        if ((id&15) || id/16>=MATERIALS) continue;
        const uint8_t *uv=ram+0xb94c8+first_map*16+id;
        if (word(uv+12) || (word(uv+6)&96)!=32) continue;
        unsigned k;
        struct WaterTile tile={INT16_MAX,INT16_MAX,INT16_MIN,INT16_MIN,0,id/16,{0},{0}};
        for (k=0;k<4;k++) {
            unsigned corner=word(f+2*k);
            if (corner%3 || corner/3>=nv) break;
            const uint8_t *point=ram+v+corner*4;
            int16_t x=word(point),y=word(point+2),z=word(point+4);
            if (k && y!=tile.y) break;
            tile.y=y;
            tile.x[k]=x; tile.z[k]=z;
            if (tile.x0>x) tile.x0=x;
            if (tile.x1<x) tile.x1=x;
            if (tile.z0>z) tile.z0=z;
            if (tile.z1<z) tile.z1=z;
        }
        if (k!=4 || tile.x0==tile.x1 || tile.z0==tile.z1) continue;
        if (pools.hits[id/16]<4 && ++pools.hits[id/16]==4) add_coating(uv,COAT_WATER);
        if (pools.count<sizeof pools.tiles/sizeof pools.tiles[0])
            pools.tiles[pools.count++]=tile;
    }
}

typedef struct {
    PanelSeed seed;
    int x,y,w,h;
    uint32_t coverage[2];
    uint32_t stp[128];
} Material;

// One bounded scratch area, never part of a save or a live MAP.
// Source texels include the PS1 transparency bit. Comparing the exact
// expanded colours also covers palette changes and page animations.
enum { PREVIEW_PIXELS=1024*1024 };
static struct {
    Material entry[MATERIALS];
    unsigned offset[MATERIALS], used;
    uint16_t pixels[PREVIEW_PIXELS];
} preview;

static bool decode_material(Material *out, const uint8_t *uv, const uint16_t *vram,
                            uint16_t *raw, unsigned index) {
    int l=255,r=0,t=255,b=0;
    for (int i=0;i<4;i++) {
        const uint8_t *p=uv+(i==3 ? 10 : i*4);
        if (p[0]<l) l=p[0];
        if (p[0]>r) r=p[0];
        if (p[1]<t) t=p[1];
        if (p[1]>b) b=p[1];
    }
    int page=word(uv+6), clut=word(uv+2);
    int fmt=(page>>7)&3, shift=fmt<2 ? 2-fmt : 0;
    int x=(page&15)*64, y=(page&16)*16;
    int cx=(clut&63)*16, cy=(clut>>6)&511;
    if (fmt==3 || x+(r>>shift)>=1024 || cx+(fmt==0 ? 16 : fmt==1 ? 256 : 0)>1024) return false;
    int count=0;
    for (int j=t;j<=b;j++) for (int i=l;i<=r;i++) {
        unsigned p=vram[(y+j)*1024+x+(i>>shift)];
        if (fmt<2) {
            unsigned k=fmt ? (p>>((i&1)*8))&255 : (p>>((i&3)*4))&15;
            p=vram[cy*1024+cx+k];
        }
        raw[count++]=(uint16_t)p;
    }
    out->x=l; out->y=t; out->w=r-l+1; out->h=b-t+1;
    if (index<MATERIALS) {
        const Material *p=&preview.entry[index];
        if (p->w==out->w && p->h==out->h && p->x==l && p->y==t &&
            !memcmp(preview.pixels+preview.offset[index],raw,count*sizeof *raw)) {
            *out=*p;
            return true;
        }
    }
    out->seed=texcache_proxy(raw,out->w,out->h,l,t);
    out->coverage[0]=out->coverage[1]=0;
    for (unsigned k=0;k<64;k++)
        if ((out->seed.tile[k]>>24)>114) out->coverage[k>>5]|=1u<<(k&31);
    memset(out->stp,0,sizeof out->stp);
    for (unsigned j=0;j<4096;j++) {
        unsigned row=(2*(j>>6)+1)*out->h/128, col=(2*(j&63)+1)*out->w/128;
        if (raw[row*out->w+col]&0x8000) out->stp[j>>5]|=1u<<(j&31);
    }
    return true;
}

static bool decode(Material *out, const uint8_t *uv, const uint16_t *vram, uint16_t *raw) {
    return decode_material(out,uv,vram,raw,MATERIALS);
}

void section_prewarm(const uint8_t *ram,const uint16_t *vram) {
    unsigned map=addr(ram+0xa4758),atlas=0xb94c8+16*word(ram+0xa474c);
    if (!valid(map,1,64) || !valid(atlas,MATERIALS,16)) return;
    unsigned tri=addr(ram+map+4),quad=addr(ram+map+8);
    unsigned nt=word(ram+map+42),nq=word(ram+map+44);
    if (nt+2*nq>SECTION_LIMIT || !valid(tri,nt,20) || !valid(quad,nq,12)) return;
    static uint16_t raw[256*256];
    preview.used=0;
    memset(preview.entry,0,sizeof preview.entry);
    for (unsigned i=0;i<nt+nq && preview.used<=PREVIEW_PIXELS-256*256;++i) {
        unsigned id=word(ram+(i<nt ? tri+20*i+6 : quad+12*(i-nt)+8));
        unsigned j=id/16;
        if ((id&15) || j>=MATERIALS || preview.entry[j].w) continue;
        Material m;
        if (!decode(&m,ram+atlas+id,vram,raw)) continue;
        preview.entry[j]=m;
        preview.offset[j]=preview.used;
        memcpy(preview.pixels+preview.used,raw,m.w*m.h*sizeof *raw);
        preview.used+=m.w*m.h;
    }
}

// Some fixtures are only a luminous patch painted on the back of a
// recess. There is no dynamic light in the guest list. Locate the patch
// in MAP space and require a real perforated face between it and the
// room. Never use screen brightness or the camera direction as evidence.
typedef struct {
    unsigned vertex[3], material, group;
    float weight[3];
    SectionLamp lamp;
} Mount;
enum { MAX_MOUNTS=1024 };
static Mount mounts[MAX_MOUNTS];
static unsigned mount_count;

static float lamp_dot(const float a[3],const float b[3]) {
    return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
}

static void lamp_cross(float out[3],const float a[3],const float b[3]) {
    for (int j=0;j<3;j++) out[j]=a[(j+1)%3]*b[(j+2)%3]-a[(j+2)%3]*b[(j+1)%3];
}

static bool perforated(const PanelSeed *s) {
    // Both solid and transparent texels must occur INSIDE the face.
    // Reject simple transparent borders, alpha decals and empty tiles.
    unsigned rows=0;
    uint64_t once=0,twice=0,columns=0,prev=0;
    for (int i=5;i<59;i++) {
        uint64_t bits=s->cut[2*i] | (uint64_t)s->cut[2*i+1]<<32;
        // A vent can have slats along just one texture axis.
        uint64_t change=i==5 ? 0 : (prev^bits)&UINT64_C(0x07ffffffffffffe0);
        columns|=change&twice;
        twice|=once&change;
        once|=change;
        prev=bits;
        uint64_t edges=(bits^(bits>>1)) & UINT64_C(0x07fffffffffffff0);
        if (edges) edges&=edges-1;
        if (edges) edges&=edges-1;
        if (edges && ++rows>=5) return true;
    }
    for (; columns; columns&=columns-1) if (++rows>=5) return true;
    return false;
}

static bool pierces(const Mount *l,const float a[3],const float ab[3],const float ac[3]) {
    float p[3],q[3],d[3];
    lamp_cross(p,l->lamp.normal,ac);
    float det=lamp_dot(ab,p);
    if (fabsf(det)<1.e-3f) return false;
    for (int j=0;j<3;j++) d[j]=l->lamp.pos[j]-a[j];
    lamp_cross(q,d,ab);
    float u=lamp_dot(p,d)/det, v=lamp_dot(q,l->lamp.normal)/det;
    float t=lamp_dot(q,ac)/det;
    return t>3.f && t<l->lamp.radius*.52f && u>=-.001f && v>=-.001f && u+v<=1.001f;
}

static void find_lamps(const uint8_t *ram,const Material *materials) {
    mount_count=0;
    unsigned map=addr(ram+0xa4758),atlas=0xb94c8+16*word(ram+0xa474c);
    if (!valid(map,1,64) || !valid(atlas,MATERIALS,16)) return;
    const uint8_t *h=ram+map;
    unsigned vt=addr(h),tri=addr(h+4),quad=addr(h+8),nv=word(h+40),nt=word(h+42),nq=word(h+44);
    if (vt!=map+64 || !valid(vt,nv,12) || !valid(tri,nt,20) || !valid(quad,nq,12) ||
        tri!=vt+nv*12 || quad!=tri+nt*20 || nt+2*nq>SECTION_LIMIT) return;
    bool screen[MATERIALS]={0}, found[MAX_MOUNTS]={0};
    for (unsigned j=0;j<MATERIALS;j++)
        if (materials[j].w) screen[j]=perforated(&materials[j].seed);
    // Two linear passes at section admission. First recover bright cores
    // from the original UVs. Then intersect their outward axes with the
    // screens. Actual per-pixel visibility still uses *all* scene geometry.
    for (int pass=0;pass<2;pass++) for (unsigned i=0;i<nt+nq;i++) {
        bool four=i>=nt;
        const uint8_t *poly=ram+(four ? quad+12*(i-nt) : tri+20*i);
        unsigned id=word(poly+(four ? 8 : 6)), flags=word(poly+(four ? 10 : 18));
        if ((id&15) || id/16>=MATERIALS || (flags&0x200)) continue;
        const Material *m=materials+id/16;
        const PanelSeed *s=&m->seed;
        if (pass ? !screen[id/16] : (screen[id/16] || s->texels<8 || !word(ram+atlas+id+12))) continue;
        const uint8_t *uv=four ? ram+atlas+id : poly+8;
        for (unsigned half=0;half<=(unsigned)four;half++) {
            float xyz[3][3],st[3][2];
            unsigned at[3],k;
            for (k=0;k<3;k++) {
                unsigned corner=k+half,v=word(poly+corner*2);
                if (v%3 || v/3>=nv) break;
                at[k]=vt+4*v;
                const uint8_t *texel=uv+(corner==3 ? 10 : 4*corner);
                for (int j=0;j<3;j++)
                    xyz[k][j]=(int16_t)word(ram+at[k]+2*j)-(k ? xyz[0][j] : 0);
                for (int j=0;j<2;j++) st[k][j]=texel[j]+.5f-(k ? st[0][j] : 0);
            }
            if (k!=3) continue;
            if (pass) {
                for (unsigned n=0;n<mount_count;n++)
                    if (!found[n] && pierces(mounts+n,xyz[0],xyz[1],xyz[2])) found[n]=true;
                continue;
            }
            float det=st[1][0]*st[2][1]-st[1][1]*st[2][0];
            if (fabsf(det)<.5f || mount_count==MAX_MOUNTS) continue;
            float du=s->u-st[0][0],dv=s->v-st[0][1];
            float a=(du*st[2][1]-dv*st[2][0])/det,b=(dv*st[1][0]-du*st[1][1])/det;
            if (a<-.001f || b<-.001f || a+b>1.001f) continue;
            Mount *l=mounts+mount_count;
            lamp_cross(l->lamp.normal,xyz[1],xyz[2]);
            float area=sqrtf(lamp_dot(l->lamp.normal,l->lamp.normal));
            float width=sqrtf(s->texels*area/fabsf(det));
            if (width<9.f || width>120.f) continue;
            float sign=(((flags&0x4000)==0)^half) ? -1.f : 1.f;
            for (int j=0;j<3;j++) {
                l->lamp.normal[j]*=sign/area;
                l->lamp.pos[j]=xyz[0][j]+a*xyz[1][j]+b*xyz[2][j]+1.5f*l->lamp.normal[j];
                l->lamp.color[j]=s->rgb[j];
            }
            l->material=id;
            l->lamp.radius=fminf(420.f,180.f+4.f*width);
            // Equal-area disk of the luminous texels in world units.
            // The attenuation range above is independent of this size.
            l->lamp.aperture=width*.56418958f;
            memcpy(l->vertex,at,sizeof at);
            l->weight[0]=1-a-b; l->weight[1]=a; l->weight[2]=b;
            ++mount_count;
        }
    }
    unsigned out=0;
    for (unsigned i=0;i<mount_count;i++) if (found[i]) {
        unsigned j=0;
        for (;j<out;j++) {
            float d[3];
            for (int k=0;k<3;k++) d[k]=mounts[i].lamp.pos[k]-mounts[j].lamp.pos[k];
            if (lamp_dot(d,d)<16.f) break;
        }
        if (j!=out) continue;
        // Mirrored quarters of a single housing share a projector. Test
        // against the first patch, not its neighbours, so a long row of
        // individual lamps never collapses into one.
        Mount *l=mounts+out;
        *l=mounts[i];
        l->group=out++;
        for (unsigned k=0;k<l->group;k++) {
            const Mount *a=mounts+k;
            if (a->group!=k || a->material!=l->material ||
                lamp_dot(a->lamp.normal,l->lamp.normal)<.995f) continue;
            float d[3];
            for (int b=0;b<3;b++) d[b]=a->lamp.pos[b]-l->lamp.pos[b];
            if (fabsf(lamp_dot(d,l->lamp.normal))<2.f && lamp_dot(d,d)<108*108) {
                l->group=k;
                break;
            }
        }
    }
    mount_count=out;
    // Put each group in a contiguous run once, outside the frame loop.
    for (unsigned i=1;i<out;i++) {
        Mount l=mounts[i];
        unsigned j=i;
        while (j && mounts[j-1].group>l.group) { mounts[j]=mounts[j-1]; --j; }
        mounts[j]=l;
    }
}

void section_raster_lamps(const uint8_t *ram,const uint16_t *vram) {
    preview.used=0;
    section_prewarm(ram,vram);
    mount_count=0;
    if (preview.used) find_lamps(ram,preview.entry);
}

static unsigned previous_projector(const SectionLampHistory *h,const SectionLamp *l) {
    unsigned i=0;
    while (i<h->count && memcmp(h->pos[i],l->pos,sizeof l->pos)) ++i;
    return i;
}

static unsigned rank_lamps(const uint8_t *ram,const LightRooms *rooms,const float eye[3],
                           SectionLamp *out,unsigned limit,const SectionLampHistory *h,SectionLamp *held) {
    unsigned count=0;
    for (unsigned end=0;end<mount_count;) {
        unsigned i=end++;
        while (end<mount_count && mounts[end].group==mounts[i].group) ++end;
        SectionLamp l=mounts[i].lamp;
        float area=0;
        for (unsigned n=i;n<end;n++)
            area+=mounts[n].lamp.aperture*mounts[n].lamp.aperture;
        l.aperture=sqrtf(area);
        float d[3],peak=0;
        for (int j=0;j<3;j++) {
            float v=0,p=0;
            for (unsigned n=i;n<end;n++) {
                const Mount *m=mounts+n;
                p+=m->lamp.pos[j];
                for (int k=0;k<3;k++)
                    v+=m->lamp.color[j]*m->weight[k]*ram[m->vertex[k]+8+j];
            }
            l.pos[j]=p/(end-i);
            d[j]=l.pos[j]-eye[j];
            l.color[j]=v/(128.f*(end-i));
            peak=fmaxf(peak,l.color[j]);
        }
        float dist=lamp_dot(d,d);
        if (dist>=1280*1280 || !section_light_reachable(rooms,l.pos)) continue;
        if (peak<=.18f) continue;
        float fade=fminf(1.f,(1280.f-sqrtf(dist))/380.f);
        l.power=fminf(1.f,(peak-.18f)*3.2f)*fade*fade*(3-2*fade);
        l.score=l.power/(dist+128*128);
        if (h) {
            unsigned slot=previous_projector(h,&l);
            if (slot<h->count) {
                held[slot]=l;
                l.score*=1.15f;
            }
        }
        unsigned j=0;
        while (j<count && out[j].score>=l.score) ++j;
        if (j>=limit) continue;
        if (count<limit) ++count;
        for (unsigned k=count-1;k>j;k--) out[k]=out[k-1];
        out[j]=l;
    }
    return count;
}

unsigned section_lamps(const uint8_t *ram,const LightRooms *rooms,const float eye[3],
                       SectionLamp *out,unsigned limit) {
    return rank_lamps(ram,rooms,eye,out,limit,NULL,NULL);
}

// Only smooth changes of ownership of a shadow slot. A switch-off or a
// closed portal must take effect immediately. Retain no old RGB or mask.
unsigned section_projectors(const uint8_t *ram,const LightRooms *rooms,const float eye[3],
                            SectionLamp out[SECTION_PROJECTORS],SectionLampHistory *h,uint64_t frame) {
    SectionLamp ranked[SECTION_PROJECTORS], held[SECTION_PROJECTORS]={0};
    bool reset=!h->count || frame-h->frame>4;
    if (reset) h->count=0;
    unsigned count=rank_lamps(ram,rooms,eye,ranked,SECTION_PROJECTORS,h,held);
    float step=(float)(frame-h->frame)*.125f;
    SectionLampHistory next={.frame=frame};
    for (unsigned i=0;i<h->count;i++) {
        if (!held[i].power) continue;
        unsigned j=0;
        while (j<count && previous_projector(h,ranked+j)!=i) ++j;
        float w=fminf(1.f,h->gain[i]+(j<count ? step : -step));
        if (w<=0.f) continue;
        unsigned at=next.count++;
        next.gain[at]=w;
        out[at]=held[i];
    }
    for (unsigned j=0;j<count && next.count<SECTION_PROJECTORS;j++) {
        if (previous_projector(h,ranked+j)<h->count) continue;
        unsigned at=next.count++;
        next.gain[at]=reset ? 1.f : fminf(1.f,step);
        out[at]=ranked[j];
    }
    for (unsigned i=0;i<next.count;i++) {
        memcpy(next.pos[i],out[i].pos,sizeof next.pos[i]);
        out[i].power*=next.gain[i];
    }
    *h=next;
    return next.count;
}

// Only one MAP is loaded, like the thin-layer cache below. Keep atlas
// indices, never pointers into decoded cache entries or guest memory.
typedef struct {
    TextureKey key;
    uint64_t stamp;
    unsigned index;
    bool animated;
    uint8_t uv[12];
    PanelSeed seed;
} PaintSource;
static struct {
    unsigned vertices, count, atlas, shades;
    PaintSource sources[MATERIALS];
    unsigned id[MATERIALS];
    struct {
        uint16_t src,v[3];
        unsigned reverse;
        float uv[3][2];
    } mount[SECTION_LIMIT];
    unsigned faces;
    SectionPaint paint;
} display;

static uint32_t live_rgb(const uint8_t *p) {
    return p[8] | p[9]<<8 | p[10]<<16;
}

static void sample_display(PaintSource *p,const Material *m,const uint16_t *raw,const uint8_t *uv) {
    int w=m->w,h=m->h;
    memcpy(p->uv,uv,sizeof p->uv);
    p->key=(TextureKey){.tpage=word(uv+6),.clut=word(uv+2),
        .uv_rect=m->x | m->y<<8 | (m->x+w-1)<<16 | (unsigned)(m->y+h-1)<<24};
    p->stamp=texcache_stamp(p->key.tpage,p->key.clut,p->key.uv_rect);
    p->seed=m->seed;
    PanelSeed *s=&p->seed;
    // A dim animated CRT may have a handful of white sync marks and
    // many more medium phosphor samples. Measure the face, not the marks.
    unsigned n=0,bright=0,energy[3]={0},power=0;
    if (p->animated) for (int j=0;j<h;++j) for (int i=0;i<w;++i) {
        unsigned t=raw[j*w+i],r=t&31,g=(t>>5)&31,b=(t>>10)&31;
        unsigned hi=r>g?r:g;
        if (b>hi) hi=b;
        power+=hi*hi;
        if (hi<15) continue;
        ++n;
        if (hi>=19) { ++bright; energy[0]+=r; energy[1]+=g; energy[2]+=b; }
    }
    // A cycling atlas cell is a display, not a point at the centroid
    // of whichever glyphs happened to be visible on the first frame.
    // Use its fixed UV support but update the picture and energy.
    unsigned pixels=w*h;
    if (p->animated && bright>=8 && bright*512>=pixels && n*2<pixels) {
        s->u=0.5f; s->v=0.5f;
        s->variance_u=s->variance_v=1.0f/12;
        s->texels=0.5f;
        s->accent=s->screen=true;
        // Only a fraction of the fixed face emits. Keep the chromaticity
        // of the lit glyphs and measure their linear power over the whole
        // texture. A flashing white sync mark cannot power a full CRT.
        float peak=fmaxf(energy[0],fmaxf(energy[1],energy[2]))/(31*bright);
        float coverage=fminf(1.f,power/(961.f*pixels*.5f*peak*peak));
        for(int j=0;j<3;j++) s->rgb[j]=(float)energy[j]/(31*bright);
        s->power=coverage;
    } else {
        s->u=(s->u-m->x)/w; s->v=(s->v-m->y)/h;
        s->texels/=pixels; s->variance_u/=w*w; s->variance_v/=h*h;
    }
    uint32_t *out=display.paint.tile[p->index];
    for (int j=0;j<SECTION_SIDE;++j) for (int i=0;i<SECTION_SIDE;++i) {
        unsigned r=0,g=0,b=0,n=0;
        int x0=i*w/SECTION_SIDE,y0=j*h/SECTION_SIDE;
        for (int y=y0;y<(j+1)*h/SECTION_SIDE || y==y0;++y)
            for (int x=x0;x<(i+1)*w/SECTION_SIDE || x==x0;++x) {
                unsigned t=raw[y*w+x];
                if (!t) continue;
                r+=t&31; g+=(t>>5)&31; b+=(t>>10)&31; ++n;
            }
        // Coverage is in the independent 64² mask. Mark scrolling
        // displays for local history rejection even on a black frame.
        uint32_t rgb=n ? (r*255/(31*n)) | (g*255/(31*n)<<8) | (b*255/(31*n)<<16) : 0;
        *out++=rgb | (p->animated ? 0xff000000u : 0u);
    }
}

const SectionPaint *section_update(const uint8_t *ram,const uint16_t *vram,SectionUpdate *update) {
    static uint16_t scratch[256*256];
    *update=(SectionUpdate){.vertices=display.shades};
    for(unsigned i=0;i<display.shades;i++) {
        uint32_t c=live_rgb(ram+display.vertices+12*i);
        if(c!=display.paint.rgb[i]) {
            display.paint.rgb[i]=c;
            update->colors=true;
        }
    }
    for(unsigned i=0;i<display.count;i++) {
        PaintSource *p=display.sources+i;
        const uint8_t *uv=ram+display.atlas+16*p->index;
        if (!memcmp(uv,p->uv,sizeof p->uv) &&
            texcache_stamp(p->key.tpage,p->key.clut,p->key.uv_rect)==p->stamp) continue;
        Material m;
        if(!decode(&m,uv,vram,scratch)) continue;
        if (memcmp(uv,p->uv,sizeof p->uv)) p->animated=true;
        sample_display(p,&m,scratch,uv);
        update->changed[update->changes++]=p->index;
    }
    return &display.paint;
}

// Evaluate visible and off-camera fixtures from the same game frame.
// Geometry is cached in normalized material space, so an animation
// advancing to another atlas cell cannot move the mounting plane.
void section_lights(const uint8_t *ram, SectionEmitter emit) {
    for(unsigned i=0;i<display.faces;i++) {
        PanelSeed *seed=&display.sources[display.mount[i].src].seed;
        seed->mount=i+1;
        if (!seed->texels) continue;
        RayFace f={0};
        memcpy(f.uv,display.mount[i].uv,sizeof f.uv);
        float *xyz[3]={f.a,f.ab,f.ac};
        for(unsigned k=0;k<3;k++) {
            unsigned vi=display.mount[i].v[k];
            const uint8_t *p=ram+display.vertices+12*vi;
            for(int j=0;j<3;j++) xyz[k][j]=(int16_t)word(p+2*j)-(k ? f.a[j] : 0);
            xyz[k][3]=(float)display.paint.rgb[vi];
        }
        emit(&f,seed,display.mount[i].reverse);
    }
}

// Like the MAP upload, the CPU copy of the thin layers lives for one
// section. GT3/GT4 copy bit 25 of the last word to the command at
// 0xa664c/0xa6240. Only nonzero texture samples with STP set blend.
static RayFace thin[1024];

static void split_layer(RayFace *f,const Material *item,unsigned mode,SectionStats *stats) {
    if (stats->translucent>=sizeof thin/sizeof *thin) return;
    unsigned bits=0;
    for (unsigned j=0;j<128;j++) bits|=item->stp[j];
    if (!bits) return;
    RayFace *layer=thin+stats->translucent++;
    *layer=*f;
    layer->mask[0]=mode;
    layer->mask[1]=0;
    for (unsigned j=0;j<128;j++) {
        layer->cut[j]=item->stp[j];
        f->cut[j]&=~item->stp[j];
    }
    // The panel atlas also needs the opaque-only coverage, at 8x8.
    for (unsigned j=0;j<64;j++) {
        unsigned k=(j/8)*16+(j%8)/4, rows=0;
        for (unsigned r=0;r<8;r++) rows|=f->cut[k+2*r];
        if (!(rows & (255u<<((j&3)*8))))
            f->mask[j>>5]&=~(1u<<(j&31));
    }
}

SectionTree *section_build(const uint8_t *ram, const uint16_t *vram,
                           SectionStats *s, SectionEmitter emit, bool hardware) {
    return section_rebuild(NULL,ram,vram,s,emit,hardware);
}

SectionTree *section_rebuild(SectionScratch *scratch, const uint8_t *ram, const uint16_t *vram,
                             SectionStats *s, SectionEmitter emit, bool hardware) {
    mount_count=0;
    *s=(SectionStats){0};
    unsigned map=addr(ram+0xa4758);
    if (!valid(map,1,64)) return NULL;
    const uint8_t *header=ram+map;
    unsigned vertices=addr(header), tri=addr(header+4), quad=addr(header+8);
    unsigned nv=word(header+40), nt=word(header+42), nq=word(header+44);
    unsigned nr=word(header+50), rooms=addr(header+32);
    unsigned atlas=0xb94c8+16*word(ram+0xa474c);
    unsigned total=nt+2*nq;
    if (!total || total>SECTION_LIMIT || !nv || !nr || nr>64 ||
        !valid(vertices,nv,12) || !valid(tri,nt,20) || !valid(quad,nq,12) ||
        !valid(rooms,nr,40) || !valid(atlas,MATERIALS,16) ||
        vertices!=map+64 || tri!=vertices+12*nv || quad!=tri+20*nt) return NULL;
    // Reject a partially relocated header during loading.
    for (unsigned i=0;i<nr;i++) {
        const uint8_t *room=ram+rooms+40*i;
        if (word(room+4)+word(room+6)>nt || word(room+8)+word(room+10)>nq) return NULL;
    }
    Material *mat=calloc(MATERIALS,sizeof *mat);
    uint16_t *raw=malloc(256*256*sizeof *raw);
    size_t bytes=offsetof(SectionTree,face)+total*sizeof(RayFace);
    SectionTree *tree;
    if (scratch) {
        if (scratch->capacity < bytes) {
            free(scratch->tree);
            scratch->tree=calloc(1,bytes);
            scratch->capacity=scratch->tree ? bytes : 0;
        }
        tree=scratch->tree;
        // Every face and paint entry is written below. Keep the unused
        // node area zeroed as in the standalone (calloc) builder.
        if (tree) memset(tree->node,0,hardware ? sizeof(RayNode) : sizeof tree->node);
    } else {
        tree=calloc(1,bytes);
    }
    if (!mat || !raw || !tree) goto fail;
    display.vertices=vertices;
    display.shades=nv<SECTION_COLORS ? nv : SECTION_COLORS;
    display.count=display.faces=0;
    display.atlas=atlas;
    for (unsigned i=0;i<display.shades;++i)
        display.paint.rgb[i]=live_rgb(ram+vertices+12*i);
    unsigned count=0;
    for (unsigned i=0;i<nt+nq;i++) {
        bool four=i>=nt;
        const uint8_t *poly=ram+(four ? quad+12*(i-nt) : tri+20*i);
        unsigned id=word(poly+(four ? 8 : 6));
        if ((id&15) || id/16>=MATERIALS) goto fail;
        const uint8_t *uv=ram+atlas+id;
        Material *item=mat+id/16;
        if (!item->w) {
            if (!decode_material(item,uv,vram,raw,id/16)) goto fail;
            display.id[id/16]=display.count;
            PaintSource *source=display.sources+display.count++;
            source->index=id/16;
            // In the US atlas a zero at +12 marks a live cell. Use it
            // only as a hint, still requiring luminous texels.
            source->animated=word(uv+12)==0;
            sample_display(source,item,raw,uv);
            // Future doorways can reveal many previously invisible surfaces
            // in a single frame. Store only keys. VRAM and palette contents
            // are always read from the current frame on admission.
            int r=item->x+item->w-1, b=item->y+item->h-1;
            s->surface[s->materials++]=(TextureKey){
                .tpage=word(uv+6), .clut=word(uv+2),
                .uv_rect=item->x | (item->y<<8) | (r<<16) | ((uint32_t)b<<24)};
        }
        // Triangles supply their own UVs. Quads index the four corners
        // in the material record. Vertex indices are in 32-bit words.
        if (!four) uv=poly+8;
        for (int half=0;half<=(int)four;half++) {
            RayFace *f=tree->face+count++;
            float *xyz[3]={f->a,f->ab,f->ac};
            for (int k=0;k<3;k++) {
                int corner=k+half;
                unsigned v=word(poly+corner*2);
                if (v%3 || v/3>=nv) goto fail;
                const uint8_t *p=ram+vertices+4*v;
                for (int j=0;j<3;j++)
                    xyz[k][j]=(int16_t)word(p+2*j)-(k ? f->a[j] : 0);
                // Baked RGB occupies 6,7,11. The game writes the live RGB at 8..10.
                xyz[k][3]=(float)(p[6] | p[7]<<8 | p[11]<<16);
                display.mount[count-1].v[k]=(uint16_t)(v/3);
                const uint8_t *st=uv+(corner==3 ? 10 : corner*4);
                f->uv[k][0]=(st[0]+0.5f-item->x)/item->w;
                f->uv[k][1]=(st[1]+0.5f-item->y)/item->h;
            }
            memcpy(f->texel,item->seed.tile,sizeof f->texel);
            memcpy(f->cut,item->seed.cut,sizeof f->cut);
            memcpy(f->mask,item->coverage,sizeof f->mask);
            if (word(poly+(four ? 10 : 18))&0x200) {
                unsigned mode=(word(ram+atlas+id+6)>>5)&3;
                // Preserve a liquid tag in the thin BVH even when the
                // guest culls the upper face during a dive.
                if (four && word(poly+10)==0x4200 && mode==1 &&
                    !word(ram+atlas+id+12) && !f->ab[1] && !f->ac[1]) mode=4;
                split_layer(f,item,mode,s);
            }
            // Thin layers above retain their own texels. Solid MAP hits
            // index the shared paint table after either BVH reorder.
            unsigned index=count-1;
            display.mount[index].src=(uint16_t)display.id[id/16];
            display.mount[index].reverse=((word(poly+(four ? 10 : 18))&0x4000)==0)^half;
            memcpy(display.mount[index].uv,f->uv,sizeof f->uv);
            f->texel[0]=id/16;
            for (unsigned k=0;k<3;++k) f->texel[k+1]=display.mount[index].v[k];
        }
    }
    display.faces=count;
    tree->paint=display.paint;
    s->rooms=nr; s->triangles=nt; s->quads=nq; s->faces=count; s->bytes=bytes;
    // Ray Query builds its own acceleration structure from the faces.
    // Like dynamic_scene_build, leave one empty root as the presence
    // flag in u.path.x. Glass and particles have a separate local BVH.
    s->nodes=hardware ? 1u : ray_scene_index(tree->node,tree->face,tree->face,count,true);
    if (!s->nodes) goto fail;
    find_lamps(ram,mat);
    if (emit) section_lights(ram,emit);
    free(mat);
    free(raw);
    return tree;
fail:
    free(mat);
    free(raw);
    if (!scratch) free(tree);
    return NULL;
}

// Animated NTSC-U geometry. Read the simulation pose, not the last
// camera submission. No guest calls, mutations or visibility queries.

typedef struct { float m[3][3], p[3]; } Transform;
typedef struct {
    Material mats[MATERIALS];
    uint16_t *raw;
    const uint8_t *ram;
    const uint16_t *vram;
    unsigned epoch;
    bool valid;
} Materials;
static Materials cache;
static uint16_t scratch[256*256];

static Material *surface(unsigned index) {
    if (index>=MATERIALS) return NULL;
    Material *v=cache.mats+index;
    if (!v->w && !decode(v,cache.ram+0xb94c8+16*index,cache.vram,cache.raw)) return NULL;
    return v;
}

static void transform(float out[3],const Transform *a,float x,float y,float z) {
    for (int j=0;j<3;j++)
        out[j]=a->p[j]+a->m[j][0]*x+a->m[j][1]*y+a->m[j][2]*z;
}

// PsyQ root uses Y-X-Z. Joint angles are stored Z-Y-X, applied
// in Y-Z-X order by the game's 0x21954 routine.
static void rotate(Transform *a,const uint8_t *q,bool joint) {
    float s[3],c[3];
    for (int j=0;j<3;j++) {
        const uint8_t *p=cache.ram+0x9d3d0+4*(word(q+j*2)&4095);
        s[j]=(int16_t)word(p)/4096.f;
        c[j]=(int16_t)word(p+2)/4096.f;
    }
    const float sx=s[0],sy=s[1],sz=s[2],cx=c[0],cy=c[1],cz=c[2];
    float r[3][3]={
        {cy*cz+sy*sx*sz,sy*sx*cz-cy*sz,sy*cx},
        {cx*sz,cx*cz,-sx},
        {cy*sx*sz-sy*cz,sy*sz+cy*sx*cz,cy*cx}};
    if (!joint) { memcpy(a->m,r,sizeof r); return; }
    float b[3][3]={
        {cy*cx,sy*sz-cy*sx*cz,sy*cz+cy*sx*sz},
        {sx,cx*cz,-cx*sz},
        {-sy*cx,cy*sz+sy*sx*cz,cy*cz-sy*sx*sz}};
    for (int i=0;i<3;i++) {
        float v[3];
        for (int j=0;j<3;j++)
            v[j]=a->m[i][0]*b[0][j]+a->m[i][1]*b[1][j]+a->m[i][2]*b[2][j];
        memcpy(a->m[i],v,sizeof v);
    }
}

static void finish_face(RayFace *f,Material *material,unsigned shade) {
    for (int j=0;j<3;j++) {
        f->ab[j]-=f->a[j];
        f->ac[j]-=f->a[j];
    }
    // The top byte tags actors (1), doors (2) and props (4) for rear
    // hit controls. Packed RGB values are exactly representable even
    // with the tag because their low three bits are zero.
    f->a[3]=f->ab[3]=f->ac[3]=(float)shade;
    memcpy(f->texel,material->seed.tile,sizeof f->texel);
    memcpy(f->cut,material->seed.cut,sizeof f->cut);
    memcpy(f->mask,material->coverage,sizeof f->mask);
}

// 0x74fc4 builds one or two sliding panels from a door style, current
// Q12 travel, and its room texture. No reliance on a binary portal flag.
static unsigned door_faces(RayFace *out,const uint8_t *obj,Transform root) {
    unsigned state=addr(obj+100);
    if (!valid(state,1,28)) return 0;
    const uint8_t *p=cache.ram+state;
    if (p[10]>=6) return 0;
    const uint8_t *style=cache.ram+0x9ab18+16*p[10];
    Material *mat=surface(word(p+14));
    if (!mat) return 0;
    float w=word(style), height=word(style+2)/2.f, depth=word(style+8);
    float open=fminf(1,fmaxf(0,(int16_t)word(p+6)/4096.f));
    if (open>=1) return 0;
    root.p[1]+=word(style+4);
    int single=word(style+6);
    for (int j=0;j<3;j++) root.p[j]+=root.m[j][0]*single;
    unsigned count=0;
    for (int side=-1;side<=1;side+=2) {
        for (int face=-1;face<=1;face++) {
            if (!face && !open) continue;
            for (int tri=0;tri<2;tri++) {
                RayFace *f=out+count++;
                float *pos[]={f->a,f->ab,f->ac};
                for (int j=0;j<3;j++) {
                    int k=tri+j;
                    bool outer=face && (k&1);
                    float z=depth*(face ? face : (k&1 ? -1 : 1));
                    transform(pos[j],&root,side*w*(outer ? 1 : open),k<2 ? height : -height,z);
                    f->uv[j][0]=outer ? 0.01f : 0.99f-0.98f*open;
                    f->uv[j][1]=k<2 ? 0.01f : 0.99f;
                }
                finish_face(f,mat,0x2646464);
            }
        }
        if (single) break;
    }
    return count;
}

// Saves can resume right before an encounter. During restore consider
// only close actors. During play also cover props behind nearby doors.
void section_prioritize_models(const uint8_t *ram, ModelCursor *cursor, bool restore) {
    *cursor=(ModelCursor){.ready=1};
    unsigned player=addr(ram+0xa49e8);
    if (!valid(player,1,388)) return;
    float armed=2400.f*2400.f;
    float nearest[256];
    for (unsigned i=0;i<256;i++) nearest[i]=2400.f*2400.f;
    for (unsigned i=0;i<96;i++) {
        const uint8_t *obj=ram+0x10d1d0+388*i;
        if (!obj[384] || obj==ram+player) continue;
        unsigned type=word(obj+322);
        if (type>=256 || type==245 || type==225 || ram[0x990fc+24*type+15]>=64) continue;
        float dist=0;
        for (int j=0;j<3;j++) {
            int32_t p,x;
            memcpy(&p,ram+player+48+4*j,4);
            memcpy(&x,obj+48+4*j,4);
            float d=((float)p-(float)x)/4096.f;
            dist+=d*d;
        }
        if (restore) {
            if (type<12 || type>36) {
                // Small props often enter the frame with the first actor.
                // Leave large fixed meshes to ordinary in-play streaming.
                unsigned index=ram[0x990fc+24*type+15];
                unsigned mesh=addr(ram+0xb91c8+index*4);
                if (!valid(mesh,1,24) || word(ram+mesh+20)>96 || dist>1400.f*1400.f) continue;
                dist*=.5f; // low face count, cheap to finish before another actor
            } else if ((type<=17 || type==36) && dist<armed) armed=dist;
            if (dist>1950.f*1950.f) continue;
        }
        if (dist<nearest[type]) nearest[type]=dist;
    }
    // Held weapons share the actor atlas but do not occupy actor slots.
    if (restore && armed<1500.f*1500.f)
        for (unsigned t=48;t<=55;t++)
            if (ram[0x990fc+24*t+15]<64) nearest[t]=armed;
    // A restored camera can cross a trigger before the incremental
    // scanner reaches the squad. No actor slots exist yet, but the atlas
    // and meshes are resident. Queue them behind every nearby live model
    // and within the same bounded restore pass, including held weapons.
    if (restore && armed>1950.f*1950.f) {
        bool squad=false;
        for (unsigned type=12;type<=17;++type) {
            unsigned index=ram[0x990fc+24*type+15];
            if (index>=64) continue;
            unsigned mesh=addr(ram+0xb91c8+index*4);
            if (!valid(mesh,1,24) || !word(ram+mesh+20)) continue;
            // Prioritize the rifleman and the first mesh bank over late
            // variants. Leave room for weapons before those variants.
            nearest[type]=(type==12 || index<32) ? 2000.f*2000.f : 2200.f*2200.f;
            squad=true;
        }
        if (squad) for (unsigned t=48;t<=55;t++)
            if (ram[0x990fc+24*t+15]<64) nearest[t]=2050.f*2050.f;
        for (unsigned t=21;t<=22;t++)
            if (ram[0x990fc+24*t+15]<64 && nearest[t]>2100.f*2100.f)
                nearest[t]=2100.f*2100.f;
    }
    // Repeated actors share atlas keys. Keep one entry per model,
    // including scenery that becomes visible through the same door.
    while (cursor->resident_count<sizeof cursor->residents) {
        unsigned best=256;
        for (unsigned t=0;t<256;t++)
            if (nearest[t]<2400.f*2400.f && (best==256 || nearest[t]<nearest[best])) best=t;
        if (best==256) break;
        cursor->residents[cursor->resident_count++]=(unsigned char)best;
        nearest[best]=2400.f*2400.f;
    }
}

// The guest decodes a separate atlas rectangle for each animated
// triangle, including those sharing a material. Walk the same packed
// triangles as model_faces. Never retain a guest pointer across frames.
bool section_next_texture(const uint8_t *ram, ModelCursor *cursor, TextureKey *key, bool variants) {
    // Keep room for both shared actor meshes and their weapons. Pause
    // before speculative variants, without advancing past an unseen face.
    // A boss can already occupy the screen in the opening cutscene.
    // Use the existing per-frame budget and skip non-resident models.
    static const unsigned shared[]={
#if defined(__linux__)
        // A predator can spawn on the very frame a door opens. Its mesh
        // is already resident, even when it has no actor slot yet.
        21,22,
#endif
        23,24,25,15,48,49,50,51,52,53,54,55,12,
#if defined(_WIN32)
        21,22,
#endif
#if defined(_WIN32) || defined(__linux__)
        // Breakable scenery can appear in a single field with no
        // resident actor. Include it in the normal paced atlas walk.
        36,228,219,232,202
#endif
    };
    // Also cover the dense meshes 36 and 228. The latter can spawn
    // after the first encounter, so scanning only live actors misses it.
    static const unsigned extra[]={
#if !defined(_WIN32) && !defined(__linux__)
        36,228,21,
#endif
        13,14,18,19,20,26,27,28,29,30,31,32,34};
    if (!cursor->ready) {
        section_prioritize_models(ram,cursor,false);
        // The shared translucent quad at the head of the common atlas
        // is emitted separately from model faces. It can first appear
        // with an entire group of actors. Warm it once in the ordinary
        // playback budget, leaving the explicit restore sweep alone.
        unsigned count=word(ram+0xa474c);
        const uint8_t *uv=ram+0xb94c8;
        if (count && count<=MATERIALS && word(uv+12) &&
            uv[0]<uv[4] && uv[1]<uv[9] && uv[0]==uv[8] && uv[4]==uv[10] &&
            uv[1]==uv[5] && uv[9]==uv[11]) {
            *key=(TextureKey){.tpage=word(uv+6),.clut=word(uv+2),
                .uv_rect=uv[0] | uv[1]<<8 | uv[4]<<16 | (uint32_t)uv[9]<<24};
            return true;
        }
    }
    const unsigned first_shared=cursor->resident_count;
    const unsigned common=first_shared+sizeof shared/sizeof shared[0];
    const unsigned limit=common+(variants ? sizeof extra/sizeof extra[0] : 0);
    cursor->dense_prop=false;
    while (cursor->group<limit) {
        unsigned type=cursor->group<first_shared ? cursor->residents[cursor->group] :
                      cursor->group<common ? shared[cursor->group-first_shared] : extra[cursor->group-common];
        if (cursor->group>=first_shared && memchr(cursor->residents,type,first_shared)) goto next;
        unsigned index=ram[0x990fc+24*type+15];
        if (index>=64) goto next;
        unsigned mesh=addr(ram+0xb91c8+index*4);
        if (!valid(mesh,1,24)) goto next;
        const uint8_t *h=ram+mesh;
        unsigned faces=addr(h+12), total=word(h+20), first=word(ram+0xb92c8+2*type);
        if (!word(h+16) || word(h+16)>32 || !word(h+18) || word(h+18)>128 ||
            !h[22] || first+h[22]>MATERIALS || total>RAY_LIMIT || !valid(faces,total,20) ||
            cursor->face>=total) goto next;
        // Large scenery gets no restore burst. Finish this nearby mesh
        // before spending the same upload slots on speculative room tiles.
        cursor->dense_prop=cursor->group<first_shared && type>36 && total>256;
        const uint8_t *t=ram+faces+20*cursor->face++;
        unsigned offset=word(t+6);
        *key=(TextureKey){0};
        // A malformed triangle consumes one unit of the caller's scan budget.
        if (offset%16 || offset/16>=h[22]) return true;
        const uint8_t *uv=ram+0xb94c8+first*16+offset;
        unsigned l=255,r=0,a=255,b=0;
        for (int j=0;j<3;j++) {
            unsigned x=uv[0]+t[8+j*4], y=uv[1]+t[9+j*4];
            if (x>255 || y>255) return true;
            if (x<l) l=x;
            if (x>r) r=x;
            if (y<a) a=y;
            if (y>b) b=y;
        }
        key->uv_rect=l|(a<<8)|(r<<16)|(b<<24);
        key->tpage=word(uv+6);
        key->clut=word(uv+2);
        return true;
next:
        cursor->group++;
        cursor->face=0;
    }
    return false;
}

static unsigned model_faces(RayFace *out,unsigned capacity,const uint8_t *obj,
                            unsigned type,Transform root,bool *morph) {
    const uint8_t *ram=cache.ram;
    unsigned index=ram[0x990fc+24*type+15];
    if (index>=64) return 0;
    unsigned mesh=addr(ram+0xb91c8+index*4);
    if (!valid(mesh,1,24)) return 0;
    const uint8_t *h=ram+mesh;
    unsigned joints=word(h+16),parts=word(h+18),total=word(h+20);
    unsigned bones=addr(h),list=addr(h+4),verts=addr(h+8),faces=addr(h+12);
    if (!joints || joints>32 || !parts || parts>128 || total>RAY_LIMIT ||
        !valid(bones,joints,12) || !valid(list,parts,12) || !valid(faces,total,20) ||
        !valid(verts,1,12) || faces<=verts || (faces-verts)%12) return 0;
    unsigned first=word(ram+0xb92c8+2*type);
    unsigned pose=addr(obj+96);
    if (pose && !valid(pose,1,0x290+8*(joints+1))) return 0;
    // Root offset followed by joint rotations in draw order.
    const uint8_t *angles=pose ? ram+pose+0x290 : NULL;
    for (int j=0;j<3;j++) for (int k=0;k<3;k++)
        root.m[j][k]*=word(obj+(k==1 ? 336 : 334))/4096.f;
    root.p[1]-=(int8_t)obj[373];
    // 0x807ac renders a temporary vertex stream for the hatching egg.
    // Read the two keyframes even outside the camera, without redirecting
    // the guest mesh pointer or overwriting its shared scratch vertices.
    unsigned frame0=obj[372], frame1=frame0;
    int mix=0;
    if (type==18 && !pose) {
        unsigned state=addr(obj+100);
        if (!valid(state,1,24)) return 0;
        frame0=addr(ram+state+12);
        frame1=addr(ram+state+16);
        if (frame0>=parts || frame1>=parts) return 0;
        mix=(int16_t)word(ram+state+20);
        if (mix<0 || mix>4096) return 0;
        *morph=frame0!=frame1;
    }
    Transform stack[33];
    stack[0]=root;
    int top=0;
    unsigned mask=word(obj+284) | ((uint32_t)word(obj+286)<<16), count=0;
    for (unsigned j=0;j<(pose ? joints : 1);j++) {
        const uint8_t *bone=ram+bones+12*j;
        unsigned part=*morph ? 0 : frame0;
        if (pose) {
            part=word(bone);
            if (j==3 && (word(obj+42)&0x4000)) part=0;
            const uint8_t *move=j ? bone+4 : angles;
            Transform *parent=stack+top;
            Transform *child=stack+(++top);
            *child=*parent;
            transform(child->p,parent,(int16_t)word(move),(int16_t)word(move+2),(int16_t)word(move+4));
            rotate(child,angles+8*(j+1),true);
        }
        if (part>=parts) return 0;
        const uint8_t *piece=ram+list+12*part;
        unsigned vertex=word(piece+2),n=word(piece+4),begin=word(piece+6);
        unsigned second=vertex;
        if (*morph) {
            vertex=word(ram+list+12*frame0+2);
            second=word(ram+list+12*frame1+2);
        }
        if (mask&(1u<<j)) n=0;
        if (begin+n>total || count+n>capacity) return 0;
        for (unsigned k=0;k<n;k++) {
            const uint8_t *t=ram+faces+20*(begin+k);
            unsigned tex=word(t+6);
            if ((tex&15) || tex/16>=h[22]) continue;
            Material *mat=surface(first+tex/16);
            if (!mat) continue;
            RayFace *f=out+count++;
            float *xyz[]={f->a,f->ab,f->ac};
            for (int c=0;c<3;c++) {
                unsigned v=verts+vertex*12+word(t+2*c);
                if (v+12>faces || word(t+2*c)%12) return 0;
                const uint8_t *p=ram+v;
                int a[3]={(int16_t)word(p),(int16_t)word(p+2),(int16_t)word(p+8)};
                if (*morph) {
                    unsigned next=verts+second*12+word(t+2*c);
                    if (next+12>faces) return 0;
                    for (int axis=0;axis<3;axis++) {
                        int b=(int16_t)word(ram+next+(axis==2 ? 8 : 2*axis));
                        a[axis]+=((b-a[axis])*mix)>>12;
                    }
                }
                transform(xyz[c],stack+top,a[0],a[1],a[2]);
                f->uv[c][0]=(t[8+4*c]+.5f)/mat->w;
                f->uv[c][1]=(t[9+4*c]+.5f)/mat->h;
            }
            finish_face(f,mat,pose ? 0x1606060 : 0x4606060);
            // The second vertex carries a warrior-only diagnostic tag.
            // RGB stays exactly representable (multiple of 32).
            if (pose && type==21) f->ab[3]=(float)0x15606060u;
        }
        if (pose) {
            int delta=(int16_t)word(bone+2);
            if (delta%32 || delta>0 || top+delta/32<0) return 0;
            top+=delta/32;
        }
    }
    return count;
}

static void use_materials(const uint8_t *ram,const uint16_t *vram,unsigned generation) {
    if (!cache.valid || cache.epoch!=generation || cache.ram!=ram || cache.vram!=vram) {
        memset(cache.mats,0,sizeof cache.mats);
        cache.ram=ram;
        cache.vram=vram;
        cache.raw=scratch;
        cache.valid=true;
        cache.epoch=generation;
    }
}

static Transform object_root(const uint8_t *o) {
    Transform root;
    for (int j=0;j<3;j++) {
        int32_t x;
        memcpy(&x,o+48+4*j,4);
        root.p[j]=floorf(x/4096.f+.5f);
    }
    rotate(&root,o+60,false);
    return root;
}

void section_local_doors(const uint8_t *ram,const uint16_t *vram,const float eye[3],unsigned generation) {
    use_materials(ram,vram,generation);
    for (unsigned i=0;i<96;i++) {
        const uint8_t *o=ram+0x10d1d0+388*i;
        if (!o[384] || word(o+322)!=245) continue;
        Transform root=object_root(o);
        float dist=0;
        for (int j=0;j<3;j++) {
            float dx=root.p[j]-eye[j];
            dist+=dx*dx;
        }
        if (dist>2100*2100) continue;
        RayFace faces[12];
        unsigned count=door_faces(faces,o,root);
        ray_scene_door(faces,count);
    }
}

// Solid moving geometry replaces the history-based local mesh in PT.
// Actors are rebuilt from current world state, even in a hidden room.
// If the cap is reached, prioritize nearer objects, never half a model.
unsigned dynamic_scene(const uint8_t *ram,const uint16_t *vram,RayTree *dest,
                       const float eye[3],unsigned generation,DynamicStats *stats) {
    return dynamic_scene_build(ram,vram,dest,eye,generation,stats,false);
}

unsigned dynamic_scene_build(const uint8_t *ram,const uint16_t *vram,RayTree *dest,
                       const float eye[3],unsigned generation,DynamicStats *stats, bool hardware) {
    *stats=(DynamicStats){0};
    use_materials(ram,vram,generation);
    RayFace *moving=hardware ? dest->face : ray_scene_staging();
    struct Entry { unsigned id; float d; } order[96];
    unsigned entries=0, count=0;
    for (unsigned i=0;i<96;i++) {
        unsigned offset=0x10d1d0+388*i;
        const uint8_t *o=ram+offset;
        unsigned type=word(o+322);
        if (!o[384] || type>255 || addr(ram+0xa49e8)==offset) continue;
        unsigned handler=addr(ram+0x990fc+24*type);
        if (!valid(handler,1,20) || !addr(ram+handler+16)) continue;
        float d=0;
        for (int j=0;j<3;j++) {
            int32_t x;
            memcpy(&x,o+48+4*j,4);
            float dx=x/4096.f-eye[j];
            d+=dx*dx;
        }
        int k=entries++;
        while (k && d<order[k-1].d) { order[k]=order[k-1]; --k; }
        order[k]=(struct Entry){i,d};
    }
    for (unsigned k=0;k<entries;k++) {
        unsigned i=order[k].id;
        const uint8_t *o=ram+0x10d1d0+388*i;
        unsigned type=word(o+322);
        Transform root=object_root(o);
        bool morph=false;
        unsigned n=type==245 ? (count+12<=RAY_LIMIT ? door_faces(moving+count,o,root) : 0)
                             : model_faces(moving+count,RAY_LIMIT-count,o,type,root,&morph);
        if (!n) { stats->skipped++; continue; }
        stats->faces[i]=n;
        stats->morphs+=morph;
        if (type==245) {
            stats->doors++;
            // door_faces already validated this state pointer.
            stats->travel[i]=1+word(ram+addr(o+100)+6);
        } else if (addr(o+96)) stats->actors++;
        else stats->props++;
        count+=n;
    }
    stats->total=count;
    if (hardware) {
        // Preserve the index base for the software glass, particles and arcs.
        if (!count) return 0;
        dest->node[0]=(RayNode){0};
        return 1;
    }
    return ray_scene_index(dest->node,dest->face,moving,count,false);
}

// The USA effect pass at 0x1a850 uses the occupancy bitmap and
// lifetime, then 0xa4a2c reads the live sprite and atlas frame.
// Keep the billboard in world space. Orient it to the incident ray
// in the shader, independent of the current raster projection.
typedef struct { unsigned frame; uint32_t tile[64]; } Cell;
static Cell cells[64];

static bool sprite_face(RayFace *f,const uint8_t *p) {
    unsigned sprite=addr(p+64),frame=addr(p+68);
    if (!valid(sprite,1,8) || !valid(frame,1,12)) return false;
    const uint8_t *s=cache.ram+sprite,*t=cache.ram+frame;
    int w=t[8],h=t[9],x=t[4],y=t[5];
    if (!w || !h || x+w>256 || y+h>256 || !(p[72]|p[73]|p[74])) return false;
    float sx=word(p+84)/4096.f,sy=word(p+86)/4096.f;
    float width=w*sx,height=h*sy;
    if (width<0.25f || height<0.25f) return false;
    // Cache one decoded tile per animation cell for this frame only.
    unsigned idx=(frame/12)%64;
    Cell *cell=cells+idx;
    if (cell->frame!=frame) {
        uint8_t uv[12]={x,y,t[2],t[3],x+w-1,y,t[0],t[1],x,y+h-1,x+w-1,y+h-1};
        Material mat;
        if (!decode(&mat,uv,cache.vram,cache.raw)) return false;
        memcpy(cell->tile,mat.seed.tile,sizeof cell->tile);
        cell->frame=frame;
    }
    memset(f,0,sizeof *f);
    memcpy(f->texel,cell->tile,sizeof f->texel);
    float dx=((int8_t)t[10]-(s[4]>>1))*sx,dy=((int8_t)t[11]-s[5])*sy;
    float r=hypotf(fmaxf(fabsf(dx),fabsf(dx+width)),fmaxf(fabsf(dy),fabsf(dy+height)));
    for (int j=0;j<3;j++) {
        int32_t q;
        memcpy(&q,p+4*j,4);
        f->a[j]=q/4096.f;
        f->ab[j]=-r;
        f->ac[j]=r;
    }
    f->a[3]=(float)(p[72]|(p[73]<<8)|(p[74]<<16));
    f->uv[0][0]=1.f/width;
    f->uv[0][1]=1.f/height;
    f->uv[1][0]=-dx/width;
    f->uv[1][1]=-dy/height;
    unsigned angle=word(p+98)&4095u;
    const uint8_t *rot=cache.ram+0x9d3d0+4*angle;
    f->uv[2][0]=(int16_t)word(rot+2)/4096.f;
    f->uv[2][1]=(int16_t)word(rot)/4096.f;
    f->mask[0]=(word(t)>>5)&3;
    f->mask[1]=1;
    return true;
}

// NTSC-U 0x12768 allocates 64 gradient lines. The effect at 0x16400
// stores two Q12 positions and two endpoint colours before the projected
// line loses its depth. Keep only luminous semi-transparent lines.
// ab/ac bound the filtered segment, uv01 carries its actual vector.
static bool spark_face(RayFace *f, const uint8_t *p) {
    if (p[35]!=0x52) return false;
    unsigned peak=0;
    float start[3], span[3], length2=0;
    for (unsigned j=0;j<3;j++) {
        if (p[32+j]>peak) peak=p[32+j];
        if (p[36+j]>peak) peak=p[36+j];
        int32_t a,b;
        memcpy(&a,p+4*j,4);
        memcpy(&b,p+16+4*j,4);
        start[j]=a/4096.f;
        span[j]=b/4096.f-start[j];
        length2+=span[j]*span[j];
    }
    if (peak<96 || length2<0.015625f || length2>4096*4096) return false;
    // Prefilter subpixel lines at the reflection sampling resolution.
    const float radius=6.0f;
    memset(f,0,sizeof *f);
    for (unsigned j=0;j<3;j++) {
        f->a[j]=start[j];
        f->ab[j]=fminf(0,span[j])-radius;
        f->ac[j]=fmaxf(0,span[j])+radius;
        f->uv[j/2][j%2]=span[j];
    }
    f->a[3]=(float)(p[32]|p[33]<<8|p[34]<<16);
    f->ab[3]=(float)(p[36]|p[37]<<8|p[38]<<16);
    f->uv[1][1]=1.f/(radius*radius);
    f->mask[0]=1;
    f->mask[1]=3;
    return true;
}

LayerStats section_layers(RayTree *dst,unsigned first_node,unsigned first_face,unsigned glass,unsigned strips,
                          SpriteTint tint) {
    LayerStats result={0};
    if (!cache.valid || first_face>=RAY_LIMIT || first_node>2*first_face ||
        glass>sizeof thin/sizeof *thin) return result;
    RayFace *out=dst->face+first_face;
    unsigned room=RAY_LIMIT-first_face;
    if (strips>room) return result;
    result.glass=glass<room-strips ? glass : room-strips;
    memcpy(out+strips,thin,result.glass*sizeof *out);
    unsigned count=strips+result.glass;
    memset(cells,0,sizeof cells);
    for (unsigned j=0;j<8 && count<room;j++) {
        uint32_t used;
        memcpy(&used,cache.ram+0xa9018+4*j,4);
        for (unsigned bit=0;used && count<room;bit++,used>>=1) {
            if (!(used&1)) continue;
            const uint8_t *p=cache.ram+0xa9038+140*(32*j+bit);
            if (p[76] && sprite_face(out+count,p)) {
                RayFace *f=out+count++;
                if (tint) {
                    const uint8_t *t=cache.ram+addr(p+68);
                    f->a[3]=(float)tint(word(t),word(t+2),f->a,(uint32_t)f->a[3],true);
                }
            }
        }
    }
    result.sprites=count-result.glass-strips;
    for (unsigned j=0;j<64 && count<room;j++) {
        if (!(cache.ram[0xa8688+j/8]&(1u<<(j%8)))) continue;
        if (spark_face(out+count,cache.ram+0xb6248+j*40)) {
            ++count;
            ++result.sparks;
        }
    }
    result.nodes=ray_scene_index(dst->node+first_node,out,out,count,false);
    return result;
}
