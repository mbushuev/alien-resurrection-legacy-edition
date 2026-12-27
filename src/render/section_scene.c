/* NTSC-U MAP render lists. These are the textured surfaces, separate from
 * both the collision nodes and the view-dependent PSX ordering table. */
#include "section_scene.h"
#include <stdlib.h>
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
    s->nodes=ray_scene_index(tree->node,tree->face,tree->face,count);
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
