/* NTSC-U MAP render lists. These are the textured surfaces, separate from
 * both the collision nodes and the view-dependent PSX ordering table. */
#include "section_scene.h"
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

enum { MATERIALS=512 };
typedef struct {
    PanelSeed seed;
    int x,y,w,h;
} Material;

static bool decode(Material *out, const uint8_t *uv, const uint16_t *vram, uint16_t *raw) {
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
    out->seed=texcache_proxy(raw,out->w,out->h,l,t);
    return true;
}

SectionTree *section_build(const uint8_t *ram, const uint16_t *vram,
                           SectionStats *s, SectionEmitter emit) {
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
    SectionTree *tree=calloc(1,bytes);
    if (!mat || !raw || !tree) goto fail;
    unsigned count=0;
    for (unsigned i=0;i<nt+nq;i++) {
        bool four=i>=nt;
        const uint8_t *poly=ram+(four ? quad+12*(i-nt) : tri+20*i);
        unsigned id=word(poly+(four ? 8 : 6));
        if ((id&15) || id/16>=MATERIALS) goto fail;
        const uint8_t *uv=ram+atlas+id;
        Material *item=mat+id/16;
        if (!item->w) {
            if (!decode(item,uv,vram,raw)) goto fail;
            s->materials++;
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
                // Original baked RGB is interleaved with mutable colour.
                xyz[k][3]=(float)(p[6] | p[7]<<8 | p[10]<<16);
                const uint8_t *st=uv+(corner==3 ? 10 : corner*4);
                f->uv[k][0]=(st[0]+0.5f-item->x)/item->w;
                f->uv[k][1]=(st[1]+0.5f-item->y)/item->h;
            }
            memcpy(f->texel,item->seed.tile,sizeof f->texel);
            memcpy(f->cut,item->seed.cut,sizeof f->cut);
            for (int k=0;k<64;k++)
                if ((f->texel[k]>>24)>114) f->mask[k>>5]|=1u<<(k&31);
            if (emit && item->seed.texels) {
                PanelSeed light=item->seed;
                light.u=(light.u-item->x)/item->w;
                light.v=(light.v-item->y)/item->h;
                light.texels/=item->w*item->h;
                light.variance_u/=item->w*item->w;
                light.variance_v/=item->h*item->h;
                int flip=(word(poly+(four ? 10 : 18))&0x4000)==0;
                emit(f,&light,flip^half);
            }
        }
    }
    s->rooms=nr; s->triangles=nt; s->quads=nq; s->faces=count; s->bytes=bytes;
    s->nodes=ray_scene_index(tree->node,tree->face,tree->face,count,true);
    if (!s->nodes) goto fail;
    free(mat);
    free(raw);
    return tree;
fail:
    free(mat);
    free(raw);
    free(tree);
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
    f->mask[0]=f->mask[1]=0;
    for (int k=0;k<64;k++)
        if ((f->texel[k]>>24)>114) f->mask[k>>5]|=1u<<(k&31);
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

static unsigned model_faces(RayFace *out,unsigned capacity,const uint8_t *obj,
                            unsigned type,Transform root) {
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
    Transform stack[33];
    stack[0]=root;
    int top=0;
    unsigned mask=word(obj+284) | ((uint32_t)word(obj+286)<<16), count=0;
    for (unsigned j=0;j<(pose ? joints : 1);j++) {
        const uint8_t *bone=ram+bones+12*j;
        unsigned part=obj[372];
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
                transform(xyz[c],stack+top,(int16_t)word(p),(int16_t)word(p+2),(int16_t)word(p+8));
                f->uv[c][0]=(t[8+4*c]+.5f)/mat->w;
                f->uv[c][1]=(t[9+4*c]+.5f)/mat->h;
            }
            finish_face(f,mat,pose ? 0x1606060 : 0x4606060);
        }
        if (pose) {
            int delta=(int16_t)word(bone+2);
            if (delta%32 || delta>0 || top+delta/32<0) return 0;
            top+=delta/32;
        }
    }
    return count;
}

// Solid moving geometry replaces the history-based local mesh in PT.
// Actors are rebuilt from current world state, even in a hidden room.
// If the cap is reached, prioritize nearer objects, never half a model.
unsigned dynamic_scene(const uint8_t *ram,const uint16_t *vram,RayTree *dest,
                       const float eye[3],unsigned generation,DynamicStats *stats) {
    *stats=(DynamicStats){0};
    if (!cache.valid || cache.epoch!=generation || cache.ram!=ram || cache.vram!=vram) {
        memset(cache.mats,0,sizeof cache.mats);
        cache.ram=ram;
        cache.vram=vram;
        cache.raw=scratch;
        cache.valid=true;
        cache.epoch=generation;
    }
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
        Transform root;
        for (int j=0;j<3;j++) {
            int32_t x;
            memcpy(&x,o+48+4*j,4);
            root.p[j]=floorf(x/4096.f+.5f);
        }
        rotate(&root,o+60,false);
        unsigned n=type==245 ? (count+12<=RAY_LIMIT ? door_faces(dest->face+count,o,root) : 0)
                             : model_faces(dest->face+count,RAY_LIMIT-count,o,type,root);
        if (!n) { stats->skipped++; continue; }
        stats->faces[i]=n;
        if (type==245) stats->doors++;
        else if (addr(o+96)) stats->actors++;
        else stats->props++;
        count+=n;
    }
    stats->total=count;
    return ray_scene_index(dest->node,dest->face,dest->face,count,false);
}
