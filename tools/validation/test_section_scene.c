/* Private NTSC-U fixtures only. Pass state paths, no game process required.
 * Link with src/game/ar_section_scene.c, ray_scene.c and texcache.c. */
#include "../game/ar_section_scene.h"
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <stdlib.h>
#include <math.h>

static unsigned char data[8<<20];
static uint16_t vram[1024*512];
static unsigned lamps;
static void emitter(const RayFace *face,const PanelSeed *s,int reverse) {
    (void)face;
    assert(reverse==0 || reverse==1);
    assert(s->texels>0 && isfinite(s->texels));
    ++lamps;
}
static unsigned char *tag(unsigned start,size_t n,const char *label) {
    for (size_t i=start;i+4<=n;i++)
        if (!memcmp(data+i,label,4)) return data+i+4;
    return NULL;
}
static unsigned visit(SectionTree *tree, SectionStats *s, unsigned id, unsigned *n) {
    assert(id<s->nodes);
    RayNode *box=tree->node+id;
    if (box->lo[3]>0) {
        unsigned next=visit(tree,s,id+1,n);
        next=visit(tree,s,next,n);
        assert(next==(unsigned)box->lo[3]);
        return next;
    }
    assert((unsigned)box->hi[3]==*n+1);
    int size=-(int)box->lo[3];
    assert(size>=1 && size<=3);
    bool solid=true;
    while (size--) {
        assert(*n<s->faces);
        RayFace *f=tree->face+(*n)++;
        for (int j=0;j<128;++j)
            if (f->cut[j]!=UINT32_MAX) solid=false;
        for (int i=0;i<3;i++) {
            float a=f->a[i], b=a+f->ab[i], c=a+f->ac[i];
            assert(box->lo[i]<=fminf(a,fminf(b,c)) && box->hi[i]>=fmaxf(a,fmaxf(b,c)));
        }
    }
    assert(box->hi[3]-floorf(box->hi[3])==(solid ? 0.5f : 0.0f));
    return id+1;
}
// Restore, translate, animate and remove objects only in our private
// copy of guest RAM. Comparing the complete indexed tree catches stale
// leaves as well as a lost update hidden by an unchanged face count.
static unsigned read_ptr(const unsigned char *p) {
    uint32_t v;
    memcpy(&v,p,4);
    return v&0x1fffff;
}

static void exercise(unsigned char *m, RayTree *base, unsigned nodes,
                     const DynamicStats *initial, unsigned generation) {
    RayTree *trial=calloc(1,sizeof *trial);
    assert(trial);
    float eye[3]={0};
    DynamicStats s;
    unsigned tested=0;
    for (unsigned j=0;j<96;j++) {
        if (!initial->faces[j]) continue;
        unsigned char *obj=m+0x10d1d0+388*j;
        unsigned pose=read_ptr(obj+96);
        bool door=obj[322]==245;
        unsigned flag=door ? 2 : pose ? 1 : 4;
        if (tested&flag) continue;
        tested|=flag;
        unsigned char active=obj[384];
        obj[384]=0;
        dynamic_scene(m,vram,trial,eye,generation,&s);
        assert(!s.faces[j] && s.total+initial->faces[j]==initial->total);
        obj[384]=active;
        obj[50]^=4; // move X by 64 world units
        dynamic_scene(m,vram,trial,eye,generation,&s);
        assert(s.total==initial->total && memcmp(base->face,trial->face,s.total*sizeof(RayFace)));
        obj[50]^=4;
        unsigned char *parameter=door ? m+read_ptr(obj+100)+6 :
                                  pose ? m+pose+0x290+10 : obj+62;
        unsigned char old[2];
        memcpy(old,parameter,2);
        if (door) { parameter[0]=0; parameter[1]=8; } // half travel
        else parameter[1]^=4; // quarter turn
        dynamic_scene(m,vram,trial,eye,generation,&s);
        if (door) assert(s.travel[j]!=initial->travel[j]);
        assert(s.faces[j] && (s.total!=initial->total ||
               memcmp(base->face,trial->face,s.total*sizeof(RayFace))));
        memcpy(parameter,old,2);
        assert(dynamic_scene(m,vram,trial,eye,generation,&s)==nodes);
        assert(!memcmp(base->node,trial->node,nodes*sizeof(RayNode)));
        assert(!memcmp(base->face,trial->face,s.total*sizeof(RayFace)));
    }
    assert(tested==((initial->actors?1u:0)|(initial->doors?2u:0)|(initial->props?4u:0)));
    free(trial);
}

// Hatching callback 0x807ac. Force three fractional times in a private
// copy of the slot's egg. The guest normally swaps the vertex pointer
// only while the egg is on screen.
static void morph_test(unsigned char *m,unsigned generation) {
    for (unsigned j=0;j<96;j++) {
        unsigned char *o=m+0x10d1d0+388*j;
        if (!o[384] || o[322]!=18 || o[323]) continue;
        unsigned char *state=m+read_ptr(o+100);
        unsigned char old[12];
        memcpy(old,state+12,12);
        unsigned key[3]={0,1,0};
        RayTree *tree=calloc(1,sizeof *tree);
        assert(tree);
        float eye[3]={0};
        DynamicStats stats;
        RayFace *last=NULL;
        unsigned n=0;
        for (int step=0;step<3;step++) {
            key[2]=step*2048;
            memcpy(state+12,key,sizeof key);
            assert(dynamic_scene(m,vram,tree,eye,generation,&stats));
            assert(stats.morphs && stats.faces[j] && (!last || n==stats.total));
            n=stats.total;
            if (last) assert(memcmp(last,tree->face,n*sizeof *last));
            else last=malloc(n*sizeof *last);
            assert(last);
            memcpy(last,tree->face,n*sizeof *last);
        }
        key[1]=65535;
        memcpy(state+12,key,sizeof key);
        dynamic_scene(m,vram,tree,eye,generation,&stats);
        assert(!stats.faces[j]);
        memcpy(state+12,old,sizeof old);
        free(last);
        free(tree);
    }
}

static void write16(uint8_t *p,unsigned v) {
    p[0]=(uint8_t)v;
    p[1]=(uint8_t)(v>>8);
}
static void pointer32(uint8_t *p,unsigned v) {
    write16(p,v);
    write16(p+2,0x8000|(v>>16));
}

// Two quads in a synthetic alcove. A luminous patch straddles the
// diagonal, so the two triangles must contribute exactly one source.
static void test_recess(void) {
    enum { MAP=0x10000,V=MAP+64,Q=V+8*12,SPLIT=V+12*12 };
    uint8_t *m=calloc(1,1<<21);
    assert(m);
    pointer32(m+0xa4758,MAP);
    pointer32(m+MAP,V);
    pointer32(m+MAP+4,Q);
    pointer32(m+MAP+8,Q);
    pointer32(m+MAP+32,SPLIT+36);
    write16(m+MAP+40,8);
    write16(m+MAP+44,2);
    write16(m+MAP+50,1);
    for (unsigned face=0;face<2;face++) {
        uint8_t *q=m+Q+12*face,*uv=m+0xb94c8+16*face;
        write16(q+8,16*face);
        write16(q+10,0x4000);
        write16(uv+6,256);
        write16(uv+12,1);
        for (unsigned j=0;j<4;j++) {
            unsigned vertex=face*4+j;
            uint8_t *p=m+V+vertex*12,*t=uv+(j==3 ? 10 : j*4);
            write16(q+j*2,vertex*3);
            write16(p,(j&1)*128);
            write16(p+2,(j>>1)*128);
            write16(p+4,face*32);
            memset(p+8,90,3);
            t[0]=face*64+(j&1)*63;
            t[1]=(j>>1)*63;
        }
    }
    LightRooms rooms={0};
    SectionLamp lamp;
    float eye[3]={64,64,200};
    for (int axis=0;axis<3;axis++) {
        for (int y=0;y<64;y++) for (int x=0;x<64;x++) {
            vram[1024*y+x]=x>=24 && x<40 && y>=24 && y<40 ? 0x7fff : 0x8421;
            vram[1024*y+64+x]=(axis==2 || ((axis ? y : x)&4)) ? 0x8421 : 0;
        }
        section_raster_lamps(m,vram);
        unsigned want=axis==2 ? 0 : 1;
        assert(section_lamps(m,&rooms,eye,&lamp,1)==want);
        SectionStats st;
        SectionTree *tree=section_build(m,vram,&st,NULL,true);
        assert(tree);
        free(tree);
        SectionLamp pair[2];
        assert(section_lamps(m,&rooms,eye,pair,2)==want);
        if (!want) continue;
        assert(fabsf(lamp.pos[0]-64)<.01f && fabsf(lamp.pos[1]-64)<.01f);
        // A luminous 16 by 16 block on a 128-unit plane with a 63
        // texel UV span. The shadow sampler needs the emitting area,
        // independent of the visibility radius and cutout orientation.
        float side=16.f*128.f/63.f;
        assert(fabsf(lamp.aperture*lamp.aperture*3.14159265f-side*side)<.1f);
        assert(fabsf(pair[0].aperture-lamp.aperture)<.001f);
        assert(lamp.normal[2]>.99f && lamp.pos[2]>0 && lamp.pos[2]<3);
        assert(!section_lamps(m,&rooms,eye,&lamp,0));
        for (int j=0;j<4;j++) memset(m+V+12*j+8,0,3);
        assert(!section_lamps(m,&rooms,eye,&lamp,1));
        for (int j=0;j<4;j++) memset(m+V+12*j+8,90,3);
        write16(m+Q+10,0);
        section_raster_lamps(m,vram);
        assert(!section_lamps(m,&rooms,eye,&lamp,1));
        write16(m+Q+10,0x4000);

        // Split this one fixture into two neighbouring identical
        // panels. They must share a single light at the housing centre.
        write16(m+MAP+44,3);
        write16(m+MAP+40,12);
        pointer32(m+MAP+4,SPLIT);
        pointer32(m+MAP+8,SPLIT);
        memcpy(m+SPLIT,m+Q,24);
        memcpy(m+SPLIT+24,m+Q,12);
        for (unsigned j=0;j<4;j++) {
            uint8_t *p=m+V+12*j;
            memcpy(m+V+96+12*j,p,12);
            write16(p,(j&1)*64);
            write16(m+V+96+12*j,64+(j&1)*64);
            write16(m+SPLIT+24+2*j,3*(j+8));
        }
        section_raster_lamps(m,vram);
        assert(section_lamps(m,&rooms,eye,pair,2)==1);
        assert(fabsf(pair[0].pos[0]-64)<.01f);
        assert(fabsf(pair[0].aperture-lamp.aperture)<.001f);
        tree=section_build(m,vram,&st,NULL,true);
        assert(tree);
        free(tree);
        assert(section_lamps(m,&rooms,eye,pair,2)==1);
        assert(fabsf(pair[0].pos[0]-64)<.01f);
        for (unsigned j=0;j<4;j++) write16(m+V+12*j,(j&1)*128);
        memcpy(m+Q,m+SPLIT,24);
        write16(m+MAP+44,2);
        write16(m+MAP+40,8);
        pointer32(m+MAP+4,Q);
        pointer32(m+MAP+8,Q);
    }
    // Five identical housings compete for four shadow slots. Oscillating
    // across a tie should not make either outer lamp blink. Larger travel
    // should hand the slot to the new light without a full-power jump.
    enum { ROW=V+40*12 };
    pointer32(m+MAP+4,ROW);
    pointer32(m+MAP+8,ROW);
    pointer32(m+MAP+32,ROW+120);
    write16(m+MAP+40,40);
    write16(m+MAP+44,10);
    for (int y=0;y<64;y++) for (int x=0;x<64;x++)
        vram[1024*y+64+x]=(x&4) ? 0x8421 : 0;
    for (unsigned i=0;i<5;i++) {
        if (i) memcpy(m+V+i*96,m+V,96);
        for (unsigned j=0;j<8;j++) {
            write16(m+V+i*96+12*j,256*i+(j&1)*128);
            uint8_t *face=m+ROW+24*i+12*(j/4);
            write16(face+2*(j%4),3*(8*i+j));
            write16(face+8,16*(j/4));
            write16(face+10,0x4000);
        }
    }
    section_raster_lamps(m,vram);
    SectionLampHistory history={0};
    SectionLamp active[SECTION_PROJECTORS];
    for (unsigned tick=1;tick<=32;tick++) {
        eye[0]=tick<16 ? (tick&1 ? 575 : 577) : 780;
        unsigned n=section_projectors(m,&rooms,eye,active,&history,tick);
        assert(n==4);
        float left=0,right=0;
        for (unsigned i=0;i<n;i++) {
            if (active[i].pos[0]<100) left=active[i].power;
            if (active[i].pos[0]>1000) right=active[i].power;
        }
        if (tick<16) assert(left>.99f && !right);
        if (tick==19) assert(fabsf(left-.5f)<.001f && !right);
        if (tick==32) assert(!left && right>.99f);
        SectionLampHistory snapshot=history;
        section_projectors(m,&rooms,eye,active,&history,tick);
        assert(!memcmp(snapshot.gain,history.gain,sizeof snapshot.gain));
    }
    // A disconnected room must stop contributing even midway through
    // a handover. Time going backwards must discard the old winners.
    LightRooms closed={.count=2,.reachable=1,
        .box={{-3000,-3000,-3000,-2000,-2000,-2000},{-100,-100,-100,1300,200,200}}};
    SectionLampHistory copy=history;
    assert(!section_projectors(m,&closed,eye,active,&copy,33));
    eye[0]=320;
    copy=history;
    assert(section_projectors(m,&rooms,eye,active,&copy,2)==4);
    for (unsigned i=0;i<4;i++) assert(active[i].pos[0]<1000 && active[i].power>.99f);
    for (unsigned j=0;j<40;j++) memset(m+V+12*j+8,0,3);
    assert(!section_projectors(m,&rooms,eye,active,&history,33));
    free(m);
    memset(vram,0,sizeof vram);
}

// Small rigid triangle with interleaved signed positions and normals.
// Exercise matching independently of a disc image or a live renderer.
static void test_skin(void) {
    uint8_t *m=calloc(1,1<<21);
    assert(m);
    enum { MESH=0x10000, PART=0x10040, VERT=0x10100, FACE=VERT+36 };
    uint8_t *actor=m+0x10d1d0,*tile=m+0xb94c8;
    actor[384]=1;
    write16(actor+322,21);
    write16(m+0xa474c,1);
    pointer32(m+0xb91c8,MESH);
    pointer32(m+MESH+4,PART);
    pointer32(m+MESH+8,VERT);
    pointer32(m+MESH+12,FACE);
    write16(m+MESH+18,1);
    write16(m+MESH+20,2);
    m[MESH+22]=1;
    write16(m+PART+4,1);
    write16(tile,0x1040);
    write16(tile+2,89);
    write16(tile+6,19);
    write16(tile+10,0x1f4f);
    uint16_t uv[]={0x1040,0x104f,0x1f40};
    unsigned zone;
    const SkinOutlet *outlet;
    float edges[]={36,100,64},pos[3][3],n[3][3];
    for (unsigned c=0;c<3;c++) {
        write16(m+VERT+12*c+10,0xf000);
        write16(m+FACE+c*2,c*12);
        write16(m+FACE+8+4*c,uv[c]-0x1040);
    }
    write16(m+VERT+12,3);
    write16(m+VERT+24+2,4);
    section_coatings(m,true,true);
    assert(section_coating(19,89,0x1f4f1040)==COAT_ADULT);
    section_coatings(m,false,true);
    assert(!section_coating(19,89,0x1f4f1040));
    section_coatings(m,true,false);
    assert(section_coating(19,89,0x1f4f1040)==COAT_ADULT);
    assert(section_skin_face(19,89,uv,edges,pos,n,&zone,&outlet));
    assert(zone==1);
    assert(pos[1][0]==3 && pos[2][1]==4 && n[2][2]==-1);
    assert(!section_skin_face(18,89,uv,edges,pos,n,&zone,&outlet));
    assert(!section_skin_face(19,88,uv,edges,pos,n,&zone,&outlet));
    edges[0]=44;
    assert(!section_skin_face(19,89,uv,edges,pos,n,&zone,&outlet));
    edges[0]=36;
    // Duplicate atlas mapping with identical side ratios is ambiguous.
    memcpy(m+FACE+20,m+FACE,20);
    write16(m+PART+4,2);
    section_coatings(m,true,true);
    assert(!section_skin_face(19,89,uv,edges,pos,n,&zone,&outlet));
    write16(m+PART+4,1);
    write16(m+VERT+10,0);
    section_coatings(m,true,true);
    assert(!section_skin_face(19,89,uv,edges,pos,n,&zone,&outlet));
    write16(m+VERT+10,0xf000);
    write16(m+FACE,36);
    section_coatings(m,true,true);
    assert(!section_skin_face(19,89,uv,edges,pos,n,&zone,&outlet));
    write16(m+FACE,0);
    const unsigned types[]={
        COAT_EGG,COAT_HUGGER,COAT_BURSTER,COAT_ADULT,COAT_ADULT,COAT_NEWBORN,
        COAT_QUEEN,COAT_QUEEN,COAT_CLONE,COAT_CLONE,COAT_CLONE,COAT_CLONE,
        COAT_CLONE,COAT_CLONE,COAT_CLONE,0,COAT_EGG
    };
    for (unsigned i=0;i<sizeof(types)/sizeof(*types);i++) {
        write16(actor+322,18+i);
        section_coatings(m,true,true);
        assert(section_coating(19,89,0x1f4f1040)==types[i]);
        assert(section_coating(19,89,0x1e4e1141)==types[i]);
        assert(section_coating(19,88,0x1f4f1040)==0);
        assert(!(types[i]&(COAT_WATER|0xe1ffu)));
    }
    // The per-section bank follows the map, unlike shared actors.
    write16(actor+322,25);
    write16(m+0xb92c8+2*25,272);
    memcpy(tile+16*272,tile,16);
    section_coatings(m,true,true);
    assert(section_coating(19,89,0x1f4f1040)==COAT_QUEEN);
    write16(m+0xb92c8+2*25,SECTION_MATERIALS);
    section_coatings(m,true,true);
    assert(section_coating(19,89,0x1f4f1040)==0);
    write16(m+0xb92c8+2*25,0);
    actor[384]=0;
    pointer32(m+0xa49e8,0x10d4d8);
    section_coatings(m,true,true);
    assert(!section_grab_coating(19,89,0x1f4f1040));
    m[0x10d4d8+0x171]=9;
    section_coatings(m,true,true);
    assert(!section_coating(19,89,0x1f4f1040));
    assert(section_grab_coating(19,89,0x1f4f1040)==COAT_HUGGER);
    assert(!section_grab_coating(19,88,0x1f4f1040));
    m[0x10d4d8+0x171]=0;
    section_coatings(m,true,true);
    assert(!section_grab_coating(19,89,0x1f4f1040));
    assert(!section_skin_face(19,89,uv,edges,pos,n,&zone,&outlet));

    // Identical texture, different part. The reused tail tip must
    // not sample teeth, even if its three UVs are an exact match.
    enum { RIG=0x18000 };
    actor[384]=1;
    write16(actor+322,21);
    write16(m+0xa474c,11);
    pointer32(m+MESH+4,RIG);
    write16(m+MESH+16,25);
    write16(m+MESH+18,25);
    write16(m+MESH+20,318);
    m[MESH+22]=11;
    write16(m+FACE+6,8*16);
    memcpy(tile+8*16,tile,16);
    write16(tile+8*16,0x40);
    write16(tile+8*16+10,0x3f7f);
    for (int c=0;c<3;c++) uv[c]-=0x1000;
    unsigned keys[]={0,1,4,9,24},expected[]={2,6,3,1,4};
    for (int i=0;i<5;i++) {
        memset(m+RIG,0,25*12);
        write16(m+RIG+12*keys[i]+4,1);
        section_coatings(m,true,true);
        assert(section_skin_face(19,89,uv,edges,pos,n,&zone,&outlet) && zone==expected[i]);
    }
    write16(m+RIG+12+4,1);
    section_coatings(m,true,true);
    assert(!section_skin_face(19,89,uv,edges,pos,n,&zone,&outlet) && zone==1 && !outlet);

    // Both attachment points must be inside the authored dental patch.
    // Rotation changes across the two adult atlases. A one-sided match
    // must not emit a second strand at the local origin.
    memset(m+RIG,0,25*12);
    write16(m+RIG+12+4,1);
    for (int alt=0;alt<=1;alt++) {
        write16(actor+322,21+alt);
        write16(m+MESH+20,alt ? 382 : 318);
        for (int partial=0;partial<=1;partial++) {
            unsigned end=partial ? 8 : 16;
            unsigned patch[]={alt ? 57*256 : 36*256+56,
                              alt ? 57*256+end : (36+end)*256+56,
                              alt ? 62*256+8 : 44*256+61};
            for (int c=0;c<3;c++) {
                uv[c]=0x40+patch[c];
                write16(m+FACE+8+4*c,patch[c]);
            }
            section_coatings(m,true,true);
            assert(section_skin_face(19,89,uv,edges,pos,n,&zone,&outlet) && zone==6u+(unsigned)alt);
            if (partial) assert(!outlet);
            else {
                assert(outlet && outlet->kind==SKIN_LIP && outlet->mask==3);
                assert(outlet->point[0][0]<outlet->point[1][0]);
                assert(fabsf(outlet->point[1][1]-4.f*1.7f/5.f)<.001f);
            }
        }
    }
    free(m);
}

static void write_coord(uint8_t *p,int map) {
    uint32_t v=(uint32_t)map*4096u;
    write16(p,v);
    write16(p+2,v>>16);
}

// Two disjoint pools share an animated texture. A third sheet is
// directly above one of them. No game data required.
static void test_water(void) {
    enum { MAP=0x10000, VERT=MAP+64, QUADS=VERT+48*12 };
    uint8_t *m=calloc(1,1<<21);
    assert(m);
    pointer32(m+0xa4758,MAP);
    pointer32(m+MAP,VERT);
    pointer32(m+MAP+8,QUADS);
    write16(m+MAP+40,48);
    write16(m+0xb94c8+6,32);
    write16(m+0xb94c8+10,0x1f1f);
    for (int i=0;i<12;i++) {
        uint8_t *q=m+QUADS+12*i;
        write16(q+10,0x4200);
        for(int j=0;j<4;j++) {
            uint8_t *v=m+VERT+12*(4*i+j);
            write16(q+2*j,3*(4*i+j));
            write16(v,(i/4==1 ? 100 : -100)+16*(i%4+(j&1)));
            write16(v+2,i<4 ? -12 : i<8 ? 70 : 160);
            write16(v+4,16*(j>>1));
        }
    }
    float y,eye[3]={-78,-8,8};
    write16(m+MAP+44,3);
    section_coatings(m,true,true);
    assert(!section_water_level(eye,&y));
    write16(m+MAP+44,12);
    section_coatings(m,true,true);
    assert(section_water_level(eye,&y) && y==-12);
    section_coatings(m,true,false);
    assert(!section_water_level(eye,&y));
    section_coatings(m,false,true);
    assert(section_water_level(eye,&y) && y==-12);
    eye[1]=149;
    assert(section_water_level(eye,&y) && y==160);
    eye[0]=0;
    assert(!section_water_level(eye,&y));
    eye[0]=153;
    assert(section_water_level(eye,&y) && y==70);
    RebornWake events;
    section_water_tick(m,1,1,&events);
    float above[]={-78,180,8},below[]={-78,-40,8},blocked[]={-78,165,8};
    assert(!section_water_shot(above,blocked,1,1));
    assert(!section_water_shot(above,below,2,1));
    assert(section_water_shot(above,below,1,1));
    assert(section_water_shot(above,below,1,1)); // pellet cluster
    assert(section_water_shot(below,above,1,1));
    section_water_tick(m,1,2,&events);
    assert(events.v[0][0]==2 && events.v[1][2]==160 && events.v[2][2]==-12);
    assert(events.v[1][3]==-2);
    for(int i=3;i<=73;i++) section_water_tick(m,1,i,&events);
    assert(!events.v[0][0]);
    // A moving non-player actor. Idle frames and teleports leave no wake.
    uint8_t *o=m+0x10d1d0;
    o[384]=1;
    write16(o+322,21);
    pointer32(o+96,0x20000);
    write_coord(o+48,100);
    write_coord(o+52,70);
    write_coord(o+56,8);
    section_water_tick(m,1,74,&events);
    section_water_tick(m,1,75,&events);
    assert(!events.v[0][0]);
    write_coord(o+48,121);
    section_water_tick(m,1,76,&events);
    assert(events.v[0][0]==1 && events.v[1][0]==121 && events.v[1][3]==0);
    assert(events.direction[0][0]==1 && events.direction[0][1]==0);
    assert(events.bow[2]==0); // no player bow on the NPC's trail
    pointer32(m+0xa49e8,0x10d1d0);
    section_water_tick(m,2,77,&events);
    assert(!events.v[0][0]);
    write_coord(o+48,360);
    section_water_tick(m,2,78,&events);
    write_coord(o+48,121);
    section_water_tick(m,2,79,&events);
    assert(!events.v[0][0]);
    write_coord(o+52,135);
    section_water_tick(m,2,80,&events);
    write_coord(o+52,112);
    section_water_tick(m,2,81,&events);
    assert(events.v[0][0]==1 && events.v[1][3]==-1); // crossed on descent
    section_water_tick(m,2,81,&events); // repeated render, same tick
    assert(events.v[0][0]==1 && events.v[1][3]==-1);
    section_water_reset();
    write_coord(o+52,-15);
    section_water_tick(m,2,82,&events);
    write_coord(o+48,142);
    section_water_tick(m,2,83,&events);
    assert(!events.v[0][0]); // swimming well below the surface
    for (int i=0;i<WATER_SLOTS+5;i++) {
        unsigned tick=84+4*i;
        section_water_tick(m,2,tick,&events);
        assert(section_water_shot(above,below,2,tick));
        section_water_tick(m,2,tick+1,&events);
        assert(events.v[0][0]<=WATER_SLOTS);
    }
    assert(events.v[0][0]==WATER_SLOTS && events.v[WATER_SLOTS][3]==-2);
    section_water_tick(m,2,1,&events); // clock discontinuity on reload
    assert(!events.v[0][0]);
    section_water_reset();
    write_coord(o+52,70);
    section_water_tick(m,2,2,&events);
    write_coord(o+48,136);
    section_water_tick(m,2,3,&events);
    assert(events.v[0][0]==0 && events.bow[2]>0);
    assert(events.bow[0]==-1.f && events.bow[1]==0.f);
    assert(events.v[0][1]==136 && events.v[0][2]==8 && events.v[0][3]==70);
    RebornWake repeat;
    section_water_tick(m,2,3,&repeat);
    assert(memcmp(&repeat,&events,sizeof events)==0);
    for(int i=4;i<24;i++) section_water_tick(m,2,i,&events);
    assert(!events.bow[2]); // stopping fades the crest
    write_coord(o+48,142);
    section_water_tick(m,2,24,&events);
    assert(events.bow[0]==1.f && events.bow[2]>0);
    write_coord(o+52,0);
    section_water_tick(m,2,25,&events);
    assert(!events.bow[2]);
    section_water_reset();
    // Tight diagonal shore. The dry corner is inside the tile AABB.
    write16(m+VERT+12*28,158);
    section_coatings(m,true,true);
    eye[2]=1;
    assert(!section_water_level(eye,&y));
    float bank[]={153,0,1};
    section_water_tick(m,3,1,&events);
    assert(!section_water_shot(eye,bank,3,1));
    section_water_reset();
    eye[2]=12;
    assert(section_water_level(eye,&y) && y==70);
    write16(m+QUADS+7*12,65535);
    section_coatings(m,true,true);
    assert(!section_water_level(eye,&y));
    write16(m+0xb94c8+12,1);
    section_coatings(m,true,true);
    eye[0]=-78;
    assert(!section_water_level(eye,&y));
    free(m);
}

// Three disjoint boxes. Two portal records for the first door, then
// a separate shut opening to the third room. No disc data needed.
static void test_openings(void) {
    uint8_t *m=calloc(1,1<<21);
    assert(m);
    enum { MAP=0x10000, ROOMS=0x11000, PORTALS=0x12000, STATE=0x13000 };
    pointer32(m+0xa4758,MAP);
    pointer32(m+MAP+28,PORTALS);
    pointer32(m+MAP+32,ROOMS);
    write16(m+MAP+48,3);
    write16(m+MAP+50,3);
    for (unsigned i=0;i<3;i++) {
        uint8_t *r=m+ROOMS+40*i;
        write16(r+20,i==2 ? 3 : i);
        write16(r+22,i==2 ? 0 : i+1);
        write16(r+28,100*i);
        write16(r+34,100*i+99);
        write16(r+36,99);
        write16(r+38,99);
        write16(m+PORTALS+32*i+6,i==2 ? 2 : 1-i);
    }
    write16(m+PORTALS+64+14,1);
    uint8_t *o=m+0x10d1d0;
    o[384]=1;
    write16(o+322,245);
    pointer32(o+100,STATE);
    pointer32(m+STATE+20,PORTALS);
    pointer32(m+STATE+24,PORTALS+32);
    LightRooms s;
    const float a[]={50,50,50}, b[]={150,50,50}, c[]={250,50,50}, outside[]={550,50,50};
    section_light_rooms(&s,m,a);
    assert(s.reachable==1 && !section_light_reachable(&s,b));
    assert(section_light_reachable(&s,outside));
    section_light_rooms(&s,m,b);
    assert(s.reachable==2 && !section_light_reachable(&s,a));
    assert(section_panel_aperture(&s,a)==0 && section_panel_aperture(&s,b)==1);
    write16(m+STATE+6,512);
    section_light_rooms(&s,m,a);
    assert(section_panel_aperture(&s,b)==.5f && section_panel_aperture(&s,a)==1);
    assert(section_panel_aperture(&s,outside)==1);
    // A second unblocked path beats the partly open panel.
    write16(m+PORTALS+64+14,0);
    write16(m+PORTALS+64+6,0);
    section_light_rooms(&s,m,a);
    assert(section_panel_aperture(&s,b)==1);
    write16(m+PORTALS+64+14,1);
    write16(m+PORTALS+64+6,2);
    write16(m+STATE+6,2048);
    section_light_rooms(&s,m,a);
    assert(s.reachable==3 && section_light_reachable(&s,b) && !section_light_reachable(&s,c));
    const float right[]={1,0,0}, left[]={-1,0,0};
    // Same target and view. With no contiguous space across the
    // centreline even a reachable side room gets less priority.
    LightRooms line={.count=3,.reachable=7,
        .box={{0,0,0,128,99,99},{128,0,0,1024,99,99},{1024,0,0,1600,99,99}}};
    const float far_point[]={1100,50,50};
    section_rank_rooms(&line,a,right);
    float direct=section_panel_priority(&line,far_point);
    line.box[1][1]=600;
    line.box[1][4]=699;
    section_rank_rooms(&line,a,right);
    assert(section_panel_priority(&line,far_point)<direct*0.25f);
    assert(section_light_reachable(&line,far_point));
    section_rank_rooms(&s,a,right);
    float towards=section_panel_priority(&s,b);
    assert(section_panel_priority(&s,a)==1 && towards>0);
    assert(section_panel_priority(&s,outside)==1);
    section_rank_rooms(&s,a,left);
    assert(section_panel_priority(&s,b)<towards && section_panel_priority(&s,b)>0);
    assert(!section_light_reachable(&s,c));
    write16(m+STATE+6,0);
    section_light_rooms(&s,m,a);
    assert(s.reachable==1);
    write16(m+ROOMS+22,4);
    section_light_rooms(&s,m,a);
    assert(!s.reachable && section_light_reachable(&s,b));
    free(m);
}

static void test_cached_door(void) {
    RayTree *tree=calloc(1,sizeof *tree);
    assert(tree);
    const float eye[]={0,0,0};
    RayFace wall={.a={200,0,0},.ab={60,0,0},.ac={0,60,0}}, wing=wall;
    wing.a[0]=0;
    wing.a[3]=0x2646464;
    RayFace raster=wing;
    raster.a[3]=0;
    raster.ab[0]=45;
    unsigned nodes,kept;
    for (unsigned t=1;t<=6;t++) {
        ray_scene_begin(1,t,eye);
        if (t==5) wing.ab[0]=54;
        if (t<6) ray_scene_door(&wing,1);
        if (t<5) {
            ray_scene_add(&wall);
            ray_scene_add(&raster);
        }
        size_t bytes=ray_scene_build(tree,&nodes,&kept);
        if (t==6) {
            assert(kept==1 && bytes==offsetof(RayTree,face)+sizeof(RayFace));
            assert(tree->face[0].a[0]==200);
        }
        if (t==5) {
            assert(kept==1 && bytes==offsetof(RayTree,face)+2*sizeof(RayFace));
            assert(tree->face[0].a[0]==200 || tree->face[1].a[0]==200);
        }
    }
    ray_scene_reset();
    free(tree);
}

static SDL_GPUTexture *no_upload(const uint16_t *v,int w,int h) {
    (void)v; (void)w; (void)h;
    assert(0);
    return NULL;
}

static void test_paint(uint8_t *ram,const SectionTree *tree,const SectionStats *s) {
    SectionUpdate update;
    const SectionPaint *p=section_update(ram,vram,&update);
    assert(!update.colors && !update.changes && update.vertices);
    for (unsigned i=0;i<s->faces;i++) {
        const uint32_t *id=tree->face[i].texel;
        assert(id[0]<SECTION_MATERIALS);
        for(unsigned k=1;k<4;k++) assert(id[k]<update.vertices);
    }
    unsigned start;
    memcpy(&start,ram+0xa4758,4);
    uint8_t *v=ram+(start&0x1fffffff)+64;
    uint32_t original=p->rgb[0];
    assert(original==(v[8] | v[9]<<8 | (uint32_t)v[10]<<16));
    v[8]^=31;
    section_update(ram,vram,&update);
    assert(update.colors && !update.changes && p->rgb[0]==(original^31));
    v[8]^=31;
    section_update(ram,vram,&update);
    assert(update.colors && p->rgb[0]==original);

    // Switch a live atlas cell and then switch back without touching
    // the BVH or paging in any raster texture. Only mutate this copy.
    unsigned index=tree->face[0].texel[0];
    unsigned base=0xb94c8+16*(ram[0xa474c]+256*ram[0xa474d]);
    uint8_t *record=ram+base+16*index;
    uint8_t old[12];
    memcpy(old,record,12);
    for (unsigned i=1;i<s->faces;i++) {
        unsigned other=tree->face[i].texel[0];
        if (!memcmp(p->tile[other],p->tile[index],sizeof p->tile[0])) continue;
        memcpy(record,ram+base+16*other,12);
        section_update(ram,vram,&update);
        assert(!update.colors && update.changes==1 && update.changed[0]==index);
        for (unsigned k=0;k<SECTION_SIDE*SECTION_SIDE;k++) {
            assert(((p->tile[other][k]^p->tile[index][k])&0xffffff)==0);
            assert(p->tile[index][k]>>24);
        }
        memcpy(record,old,12);
        section_update(ram,vram,&update);
        assert(update.changes==1);
        for (unsigned k=0;k<SECTION_SIDE*SECTION_SIDE;k++)
            assert(((p->tile[index][k]^tree->paint.tile[index][k])&0xffffff)==0);
        break;
    }
    texcache_init(1,no_upload,NULL);
    unsigned page=old[6]+256*old[7],clut=old[2]+256*old[3];
    if (((page>>7)&3)<2) {
        texcache_write((clut&63)*16,(clut>>6)&511,1,1,false);
        section_update(ram,vram,&update);
        bool found=false;
        for (unsigned k=0;k<update.changes;++k) found|=update.changed[k]==index;
        assert(found);
        section_update(ram,vram,&update);
        assert(!update.changes);
    }
    texcache_shutdown();
}

static void test_model_priority(void) {
    uint8_t *m=calloc(1,1<<21);
    assert(m);
    const unsigned slots=0x10d1d0;
    pointer32(m+0xa49e8,slots);
    for (unsigned t=0;t<256;t++) m[0x990fc+24*t+15]=255;
    const unsigned types[]={12,23,13,13,18,182};
    const unsigned distance[]={0,1401,1200,560,2310,852};
    for (unsigned i=0;i<sizeof types/sizeof types[0];i++) {
        unsigned obj=slots+388*i,t=types[i];
        m[obj+384]=1;
        write16(m+obj+322,t);
        write16(m+obj+48,(distance[i]<<12)&65535);
        write16(m+obj+50,distance[i]>>4);
        m[0x990fc+24*t+15]=1;
    }
    m[0x990fc+24*50+15]=1;
    pointer32(m+0xb91c8+4,0x10000);
    write16(m+0x10000+20,570);
    ModelCursor cursor={0};
    section_prioritize_models(m,&cursor,true);
    assert(cursor.resident_count==3);
    assert(cursor.residents[0]==13 && cursor.residents[1]==50 && cursor.residents[2]==23);
    cursor.group=cursor.face=12;
    section_prioritize_models(m,&cursor,false);
    assert(cursor.resident_count==4 && !cursor.group && !cursor.face);
    assert(cursor.residents[0]==13 && cursor.residents[1]==182 &&
           cursor.residents[2]==23 && cursor.residents[3]==18);

    // Restore ahead of an encounter without a live squad. Include the
    // common weapon and creature before alternate costumes, once each.
    for (unsigned i=1;i<6;i++) m[slots+388*i+384]=0;
    m[0x990fc+24*21+15]=1;
    m[0x990fc+24*13+15]=37;
    pointer32(m+0xb91c8+4*37,0x10000);
    section_prioritize_models(m,&cursor,true);
    assert(cursor.resident_count==4);
    assert(cursor.residents[0]==12 && cursor.residents[1]==50 &&
           cursor.residents[2]==21 && cursor.residents[3]==13);
    section_prioritize_models(m,&cursor,false);
    assert(!cursor.resident_count);

    // The common quad does not require an actor. Read actual UV bounds
    // and palette, skip changing cells, and leave no pending second copy.
    const uint8_t tile[16]={2,5,7,0,33,5,42,0,2,36,33,36,1};
    memcpy(m+0xb94c8,tile,sizeof tile);
    write16(m+0xa474c,1);
    TextureKey key;
    cursor=(ModelCursor){0};
    assert(section_next_texture(m,&cursor,&key,false));
    assert(key.tpage==42 && key.clut==7 && key.uv_rect==0x24210502u);
    assert(!section_next_texture(m,&cursor,&key,false));
    section_prioritize_models(m,&cursor,true);
    assert(!section_next_texture(m,&cursor,&key,false));
    cursor=(ModelCursor){0};
    m[0xb94c8+12]=0;
    assert(!section_next_texture(m,&cursor,&key,false));
    cursor=(ModelCursor){0};
    m[0xb94c8+12]=1;
    m[0xb94c8+8]=3;
    assert(!section_next_texture(m,&cursor,&key,false));
    free(m);
}

int main(int argc, char **argv) {
    // A one-texel diagonal crosses both 32-bit words on every row,
    // including the last bit. Neither coarse colour nor STP can fill it.
    uint16_t grille[64*64];
    for (unsigned i=0;i<64*64;i++)
        grille[i]=(i/64==i%64) ? 0 : (i&1 ? 0x8000 : 0x7fff);
    PanelSeed seed=texcache_proxy(grille,64,64,0,0);
    for (unsigned i=0;i<64*64;i++)
        assert(((seed.cut[i/32]>>(i%32))&1u)==(i/64!=i%64));
    test_recess();
    test_model_priority();
    test_skin();
    test_water();
    test_openings();
    test_cached_door();
    if (argc==1) return 0;
    puts("fixture,rooms,triangles,quads,faces,nodes,materials,emitter_candidates,actors,doors,props,skipped,live_faces,thin,sprites,layer_nodes");
    for (int i=1;i<argc;i++) {
        FILE *file=fopen(argv[i],"rb");
        assert(file);
        size_t n=fread(data,1,sizeof data,file);
        fclose(file);
        unsigned char *m=tag(0,n,"MEM ");
        assert(m && m+2097152<=data+n);
        unsigned char *g=tag((unsigned)(m-data)+2097152,n,"GPU ");
        assert(g && g+sizeof vram<=data+n);
        memcpy(vram,g,sizeof vram);
        ModelCursor cursor={0};
        TextureKey key;
        unsigned checked=0;
        /* Optional work must pause and resume without losing the next key. */
        while (section_next_texture(m,&cursor,&key,false))
            assert(++checked<=10*RAY_LIMIT);
        ModelCursor paused=cursor;
        assert(!section_next_texture(m,&cursor,&key,false));
        assert(cursor.group==paused.group && cursor.face==paused.face);
        while (section_next_texture(m,&cursor,&key,true)) {
            unsigned r=key.uv_rect;
            assert((r&255)<=((r>>16)&255) && ((r>>8)&255)<=(r>>24));
            assert(++checked<=18*RAY_LIMIT);
        }
        assert(!section_next_texture(m,&cursor,&key,true));
        lamps=0;
        SectionStats s;
        SectionStats hw;
        SectionTree *rq=section_build(m,vram,&hw,NULL,true);
        assert(rq && hw.nodes==1 && hw.faces);
        // Both unchanged material hits and STP-only changes between
        // preload and draw must match a fresh build byte for byte.
        SectionScratch reuse={0};
        for (unsigned changed=0;changed<2;changed++) {
            if (changed) for (unsigned k=0;k<sizeof vram/sizeof *vram;k++) vram[k]^=0x8000;
            section_prewarm(m,vram);
            if (changed) for (unsigned k=0;k<sizeof vram/sizeof *vram;k++) vram[k]^=0x8000;
            SectionStats after;
            SectionTree *warm=section_build(m,vram,&after,NULL,true);
            assert(warm && hw.bytes==after.bytes && !memcmp(rq,warm,hw.bytes));
            free(warm);
            SectionTree *next=section_rebuild(&reuse,m,vram,&after,NULL,true);
            assert(next && hw.bytes==after.bytes && !memcmp(rq,next,hw.bytes));
            memset(next->face,0xff,hw.faces*sizeof *next->face);
        }
        free(reuse.tree);
        free(rq);
        SectionTree *tree=section_build(m,vram,&s,emitter,false);
        assert(s.faces==hw.faces && s.materials==hw.materials && s.bytes==hw.bytes);
        assert(!memcmp(s.surface,hw.surface,s.materials*sizeof s.surface[0]));
        assert(tree && s.faces==s.triangles+2*s.quads);
        test_paint(m,tree,&s);
        assert(s.materials && s.materials<=SECTION_MATERIALS);
        for (unsigned j=0;j<s.materials;j++) {
            uint32_t r=s.surface[j].uv_rect;
            assert((r&255)<=((r>>16)&255) && ((r>>8)&255)<=(r>>24));
            assert((s.surface[j].tpage&0x180)!=0x180);
        }
        unsigned total=0;
        assert(visit(tree,&s,0,&total)==s.nodes && total==s.faces);
        RayTree *live=calloc(1,sizeof *live);
        DynamicStats moving;
        float eye[3]={0};
        unsigned nodes=dynamic_scene(m,vram,live,eye,i,&moving);
        // Empty rooms and some transition states have no dynamic tree.
        // The static MAP is still required and fully validated above.
        assert((nodes!=0)==(moving.total!=0) && moving.total<=RAY_LIMIT);
        if (!nodes) {
            DynamicStats rt;
            assert(!dynamic_scene_build(m,vram,live,eye,i,&rt,true));
            assert(!rt.total && !moving.actors && !moving.doors && !moving.props);
        }
        exercise(m,live,nodes,&moving,i);
        LayerStats layer=section_layers(live,nodes,moving.total,s.translucent,0,NULL);
        assert(layer.glass==s.translucent && layer.sprites<=256);
        assert(layer.nodes+nodes<=RAY_NODES);
        assert(layer.sparks<=64 && layer.glass+layer.sprites+layer.sparks+moving.total<=RAY_LIMIT);
        unsigned char enabled[32];
        memcpy(enabled,m+0xa9018,32);
        uint8_t energy[8], line[40];
        memcpy(energy,m+0xa8688,sizeof energy);
        memcpy(line,m+0xb6248,sizeof line);
        memset(m+0xa8688,0,sizeof energy);
        memset(m+0xa9018,0,32);
        LayerStats clear=section_layers(live,nodes,moving.total,s.translucent,0,NULL);
        assert(!clear.sprites && layer.glass==clear.glass);
        if (moving.total+clear.glass<RAY_LIMIT) {
            RayFace *strip=live->face+moving.total;
            memset(strip,0,sizeof *strip);
            strip->ab[0]=strip->ac[1]=1;
            strip->mask[0]=1;
            strip->mask[1]=2;
            LayerStats fx=section_layers(live,nodes,moving.total,s.translucent,1,NULL);
            assert(fx.nodes && fx.glass==clear.glass && !fx.sprites);
            unsigned matches=0;
            for (unsigned j=0;j<=fx.glass;j++) matches+=strip[j].mask[1]==2;
            assert(matches==1);
        }
        if (moving.total+clear.glass<RAY_LIMIT) {
            uint8_t *q=m+0xb6248;
            memset(q,0,sizeof line);
            q[35]=0x52;
            q[38]=255;
            q[17]=32; // 2.0 world units on X
            assert(!section_layers(live,nodes,moving.total,s.translucent,0,NULL).sparks);
            m[0xa8688]=1;
            assert(section_layers(live,nodes,moving.total,s.translucent,0,NULL).sparks==1);
            q[35]=0x50;
            assert(!section_layers(live,nodes,moving.total,s.translucent,0,NULL).sparks);
            q[35]=0x52;
            q[17]=0;
            assert(!section_layers(live,nodes,moving.total,s.translucent,0,NULL).sparks);
        }
        memcpy(m+0xa8688,energy,sizeof energy);
        memcpy(m+0xb6248,line,sizeof line);
        memcpy(m+0xa9018,enabled,32);
        morph_test(m,i);
        printf("%d,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u\n",i-1,s.rooms,s.triangles,s.quads,s.faces,s.nodes,s.materials,lamps,
               moving.actors,moving.doors,moving.props,moving.skipped,moving.total,layer.glass,layer.sprites,layer.nodes);
        free(live);
        free(tree);
        // Reject a bad word index even if the table itself is in RAM.
        if (s.triangles) {
            uint32_t map, tri;
            memcpy(&map,m+0xa4758,4);
            memcpy(&tri,m+(map&0x1fffff)+4,4);
            memset(m+(tri&0x1fffff),255,2);
            assert(section_build(m,vram,&s,NULL,false)==NULL);
        }
        // Reject corrupt pointers in the private in-memory copy.
        memset(m+0xa4758,255,4);
        assert(section_build(m,vram,&s,NULL,true)==NULL);
    }
    return 0;
}
