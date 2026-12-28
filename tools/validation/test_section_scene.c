/* Private NTSC-U fixtures only. Pass state paths, no game process required.
 * Link with section_scene.c, ray_scene.c and texcache.c. */
#include "section_scene.h"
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
    while (size--) {
        assert(*n<s->faces);
        RayFace *f=tree->face+(*n)++;
        for (int i=0;i<3;i++) {
            float a=f->a[i], b=a+f->ab[i], c=a+f->ac[i];
            assert(box->lo[i]<=fminf(a,fminf(b,c)) && box->hi[i]>=fmaxf(a,fmaxf(b,c)));
        }
    }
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

int main(int argc, char **argv) {
    assert(argc>1);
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
        lamps=0;
        SectionStats s;
        SectionTree *tree=section_build(m,vram,&s,emitter);
        assert(tree && s.faces==s.triangles+2*s.quads);
        unsigned total=0;
        assert(visit(tree,&s,0,&total)==s.nodes && total==s.faces);
        RayTree *live=calloc(1,sizeof *live);
        DynamicStats moving;
        float eye[3]={0};
        unsigned nodes=dynamic_scene(m,vram,live,eye,i,&moving);
        assert(nodes && moving.total<=RAY_LIMIT);
        exercise(m,live,nodes,&moving,i);
        LayerStats layer=section_layers(live,nodes,moving.total,s.translucent);
        assert(layer.glass==s.translucent && layer.sprites<=256);
        assert(layer.nodes+nodes<=RAY_NODES);
        assert(layer.glass+layer.sprites+moving.total<=RAY_LIMIT);
        unsigned char enabled[32];
        memcpy(enabled,m+0xa9018,32);
        memset(m+0xa9018,0,32);
        LayerStats clear=section_layers(live,nodes,moving.total,s.translucent);
        assert(!clear.sprites && layer.glass==clear.glass);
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
            assert(section_build(m,vram,&s,NULL)==NULL);
        }
        // Reject corrupt pointers in the private in-memory copy.
        memset(m+0xa4758,255,4);
        assert(section_build(m,vram,&s,NULL)==NULL);
    }
    return 0;
}
