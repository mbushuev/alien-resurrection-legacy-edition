// Single render-thread effect. No game state, resources or RNG writes.
// Fit each outlet to the same interpolated rigid pose as the coating.
// Only the best-conditioned visible triangle of a part drives the pair.
enum { DRIP_SITES=20, DRIP_DROPS=24 };
typedef struct {
    float p[2][3],rgb[3],quality;
    unsigned kind;
} DripSite;

typedef struct {
    float root[3],swing[3],rgb[3],length;
    uint64_t seen,release,snap;
    unsigned key,seed,period,side;
    bool pulling;
} DripThread;

typedef struct {
    float start[3],rgb[3],radius,floor;
    uint64_t born;
    unsigned kind;
    bool landed;
} DripDrop;

static struct {
    DripSite site[DRIP_SITES];
    DripThread thread[DRIP_SITES];
    DripDrop drop[DRIP_DROPS];
    unsigned count,generation,epoch;
    uint64_t frame;
} drips;

static float drip_distance2(const float a[3],const float b[3]) {
    float x=a[0]-b[0],y=a[1]-b[1],z=a[2]-b[2];
    return x*x+y*y+z*z;
}

static void drip_pose(const SkinOutlet *o,const HwVertex *v,float local[3][3],
                      float src[3][3],float dst[3][3],const float edges[3]) {
    const Stage6FrameState *s=stage6_get_frame();
    if (v->view_pos[2]>s->world_to_gte_scale*780.f) return;
    float scale=sqrtf(edges[0]/drip_distance2(local[0],local[1]));
    float quality=fminf(edges[0],fminf(edges[1],edges[2]));
    DripSite site={.kind=o->kind,.quality=quality,.rgb={v->r,v->g,v->b}};
    for (int i=0;i<2;i++) {
        float d[3],q[3];
        for (int k=0;k<3;k++) d[k]=o->point[i][k]-local[0][k];
        float x=panel_dot(src[0],d),y=panel_dot(src[1],d),z=panel_dot(src[2],d);
        for (int k=0;k<3;k++)
            q[k]=v->view_pos[k]+scale*(x*dst[0][k]+y*dst[1][k]+z*dst[2][k])/(k==1 ? s->metric_y : 1);
        for (int k=0;k<3;k++)
            site.p[i][k]=panel_dot(s->view_to_world[k],q)+s->view_to_world[k][3];
    }
    float span=drip_distance2(site.p[0],site.p[1]);
    if (!(span>.5f && span<100.f*100.f)) return;
    for (unsigned i=0;i<drips.count;i++) {
        DripSite *m=drips.site+i;
        if (m->kind==o->kind && drip_distance2(m->p[0],site.p[0])<12.f*12.f) {
            if (quality>m->quality) *m=site;
            return;
        }
    }
    if (drips.count<DRIP_SITES) drips.site[drips.count++]=site;
}

// One vertical segment query per release. The loaded MAP stores edges
// (not absolute B/C) and normalized UVs. Retain the 64x64 cutout test
// through grates even with hardware RT, which has no CPU BVH.
static float drip_hit(const float p[3],const float a[3],const float ab[3],const float ac[3],
                      const RayFace *map,float best) {
    float x=p[0]-a[0],z=p[2]-a[2];
    float det=ab[0]*ac[2]-ab[2]*ac[0];
    if (fabsf(det)<1e-5f) return best;
    float u=(x*ac[2]-z*ac[0])/det,v=(z*ab[0]-x*ab[2])/det;
    if (u<0 || v<0 || u+v>1) return best;
    float h=a[1]+u*ab[1]+v*ac[1];
    if (h>=p[1] || h<=best) return best;
    if (map) {
        unsigned bit=0;
        for (int k=0;k<2;k++) {
            float t=(1-u-v)*map->uv[0][k]+u*map->uv[1][k]+v*map->uv[2][k];
            bit|=(unsigned)fminf(63,fmaxf(0,64*t))<<(6*k);
        }
        if (!(map->cut[bit>>5]&(1u<<(bit&31)))) return best;
    }
    return h;
}

static float drip_floor(const float p[3],const Stage6FrameState *s) {
    float best=-1e8f,water;
    if (section_water_level(p,&water) && water<p[1]) best=water;
    bool mapped=H.section && H.section_scratch.tree;
    if (mapped) for (unsigned i=0;i<H.section_stats.faces;i++) {
        const RayFace *f=H.section_scratch.tree->face+i;
        float x=p[0]-f->a[0];
        if ((x<0 && x<f->ab[0] && x<f->ac[0]) || (x>0 && x>f->ab[0] && x>f->ac[0])) continue;
        best=drip_hit(p,f->a,f->ab,f->ac,f,best);
    }
    // Visible solid props and actors can intercept a drop above the MAP.
    // Also works without Path Tracing. Do not seal a masked sheet.
    for (unsigned i=0;i<H.ndraws;i++) {
        const DrawCmd *d=H.draws+i;
        if (d->layer!=LAYER_WORLD_3D || !d->depth || d->blend!=-1 || d->image) continue;
        if (mapped && !covered_draw(d)) continue;
        for (unsigned j=d->first;j+2<d->first+d->count;j+=3) {
            const HwVertex *v=H.verts+j;
            if (v[0].view_pos[3]<.5f || v[1].view_pos[3]<.5f || v[2].view_pos[3]<.5f ||
                (v->info[0]&COAT_ORGANIC)) continue;
            float t[3][3];
            for (int c=0;c<3;c++) for (int k=0;k<3;k++) {
                const float *r=s->view_to_world[k];
                t[c][k]=panel_dot(r,v[c].view_pos)+r[3]-(c ? t[0][k] : 0);
            }
            best=drip_hit(p,t[0],t[1],t[2],NULL,best);
        }
    }
    return best;
}

// Narrow premultiplied strips in the existing depth-tested liquid pass.
// Width is in world units with analytic subpixel coverage in the distance.
typedef struct { float x,y,q[3],px; } DripPoint;

static bool drip_project(const DrawCmd *d,const float p[3],DripPoint *v) {
    for (int k=0;k<3;k++) v->q[k]=panel_dot(g_camera.view[k],p)+g_camera.view[k][3];
    float scale=stage6_get_frame()->world_to_gte_scale;
    if (v->q[2]<scale*8.f) return false;
    float f=g_camera.h/v->q[2];
    v->px=f*scale;
    v->x=384.f*(d->sx/384)+g_camera.pivot[0]+v->q[0]*f*g_ws_k;
    v->y=g_camera.pivot[1]+v->q[1]*f;
    return true;
}

static void drip_quad(const DripPoint *a,const DripPoint *b,float ra,float rb,
                      float height,const float rgb[3],float alpha) {
    if (H.nverts+6>MAX_VERTS) return;
    float dx=(b->x-a->x)/g_ws_k,dy=b->y-a->y;
    float len=sqrtf(dx*dx+dy*dy);
    if (height==0 && len<.005f) return;
    float nx=height ? 1.f : dy/len,ny=height ? 0.f : -dx/len;
    for (int i=0;i<6;i++) {
        static const unsigned corner[]={0,1,2,2,1,3};
        bool end=(corner[i]&2)!=0;
        float u=(corner[i]&1)?1.f:-1.f,v=end?1.f:-1.f;
        const DripPoint *p=end?b:a;
        float radius=p->px*(end?rb:ra);
        float w=fmaxf(.25f,radius);
        float coverage=alpha*fminf(1.f,radius*4.f);
        H.verts[H.nverts++]=(HwVertex){
            .x=p->x+nx*u*w*g_ws_k,.y=p->y+ny*u*w+height*v*p->px,
            .view_pos={p->q[0],p->q[1],p->q[2],1.f},.normal={0,1,0},
            .w=p->q[2]/64.f+.001f,.u=u,.v=v,.r=rgb[0],.g=rgb[1],.b=rgb[2],
            .a=(uint8_t)(coverage*255.f),.info={1024,height?0x4450:0x534c}};
    }
}

static void drip_bead(const DrawCmd *d,const float p[3],float r,float h,
                      const float rgb[3],float alpha) {
    DripPoint a;
    if (drip_project(d,p,&a)) drip_quad(&a,&a,r,r,h,rgb,alpha);
}

static void drip_release(const DripThread *t,const float tip[3],float r,const Stage6FrameState *s) {
    for (int i=0;i<DRIP_DROPS;i++) {
        DripDrop *b=drips.drop+i;
        if (b->kind) continue;
        b->kind=t->key;
        b->landed=false;
        b->born=drips.frame;
        memcpy(b->start,tip,sizeof b->start);
        memcpy(b->rgb,t->rgb,sizeof b->rgb);
        b->radius=r;
        // If the strand has already touched another surface, deposit
        // there instead of releasing a second drop underneath it.
        float origin[3]={tip[0],t->root[1],tip[2]};
        b->floor=drip_floor(origin,s);
        b->start[1]=fmaxf(b->start[1],b->floor+r);
        if (g_trace_lighting)
            LOGI("drip","release %llu %d %u %.3f %.3f %.3f %.3f",
                 (unsigned long long)drips.frame,i,b->kind,tip[0],b->start[1],tip[2],b->floor);
        break;
    }
}

static void drip_fall(const DrawCmd *d) {
    for (int i=0;i<DRIP_DROPS;i++) {
        DripDrop *b=drips.drop+i;
        if (!b->kind) continue;
        float age=(float)(drips.frame-b->born);
        float p[3]={b->start[0],b->start[1]-age*(.36f+.128f*age),b->start[2]};
        float r=b->radius;
        if (p[1]<=b->floor+r) {
            float contact=(sqrtf(.36f*.36f+.512f*fmaxf(0,b->start[1]-b->floor-r))-.36f)/.256f;
            float t=fminf(1,(age-contact)/12.f);
            if (g_trace_lighting && !b->landed)
                LOGI("drip","impact %llu %d %u %.3f %.3f %.3f",
                     (unsigned long long)drips.frame,i,b->kind,p[0],b->floor,p[2]);
            b->landed=true;
            p[1]=b->floor+.14f;
            drip_bead(d,p,r*(1.4f+2*t),r*.38f,b->rgb,.61f*(1.f-t));
            if (t>=1.f) b->kind=0;
        } else if (age>=56) b->kind=0;
        else {
            float fade=fminf(1,(56-age)*.1f);
            drip_bead(d,p,r,r*(1.25f+fminf(2.1f,.13f*age)),b->rgb,.94f*fade);
        }
    }
}

static void drip_cycle(DripThread *t,const DripSite *site) {
    // One active meniscus per part, chosen at deposition, not per frame.
    bool lip=site->kind==SKIN_LIP;
    t->pulling=false;
    t->seed=t->seed*1664525u+1013904223u;
    t->period=(lip?80:196)+(t->seed>>24)%(lip?65:174);
    t->length=(lip?9.f:1.9f)+(float)((t->seed>>8)&255)*(lip?.046f:.008f);
    t->side=(t->seed>>21)&1;
    if (!lip && fabsf(site->p[0][1]-site->p[1][1])>6)
        t->side=site->p[1][1]<site->p[0][1];
    memcpy(t->root,site->p[t->side],sizeof t->root);
    memset(t->swing,0,sizeof t->swing);
}

static void drip_feed(const DrawCmd *d,const Stage6FrameState *s,const DripSite *site) {
    bool lip=site->kind==SKIN_LIP;
    DripThread *t=NULL,*empty=NULL;
    float best=64*64;
    for (int i=0;i<DRIP_SITES;i++) {
        DripThread *m=drips.thread+i;
        if (!m->key || drips.frame-m->seen>8) { if (!empty) empty=m; continue; }
        if (m->key!=site->kind || m->seen==drips.frame) continue;
        float d2=drip_distance2(site->p[m->side],m->root);
        if (d2<best) { t=m; best=d2; }
    }
    if (!t) {
        if (!empty) return;
        t=empty;
        *t=(DripThread){.key=site->kind,.seed=(unsigned)drips.frame*2246822519u+
            (unsigned)(t-drips.thread+1)*2654435769u+site->kind*733u};
        drip_cycle(t,site);
        t->release=drips.frame+(lip ? 45+(t->seed>>12)%44 : 34+(t->seed>>11)%151);
        memcpy(t->rgb,site->rgb,sizeof t->rgb);
    }
    const float *p=site->p[t->side];
    unsigned dt=(unsigned)(drips.frame-t->seen);
    t->seen=drips.frame;
    // Lift the jaw sharply and inertia pulls an already loaded neck
    // apart. Shorten its remaining lifetime once, without an instant
    // jump to the fully stretched length. Ignore cuts and tracking gaps.
    float rise=p[1]-t->root[1];
    if (lip && !t->snap && !t->pulling && dt && dt<=4 && rise>3.25f*dt &&
        rise<28.f*dt && t->release>drips.frame+7 &&
        (t->release<drips.frame+48 || (rise>8.f*dt && t->release<drips.frame+80))) {
        t->pulling=true;
        t->length*=fmaxf(.38f,1.f-.009f*(t->release-drips.frame));
        t->release=drips.frame+6;
        if (g_trace_lighting)
            LOGI("drip","lift %llu %.2f %u",(unsigned long long)drips.frame,rise,dt);
    }
    // Lag sideways as the head swings. Never connect two poses across
    // a visibility gap or a camera cut.
    for (int k=0;k<3;k++) {
        float delta=t->root[k]-p[k];
        t->swing[k]=dt<=4 ? fminf(5.f,fmaxf(-5.f,t->swing[k]*.81f+delta*.57f)) : 0;
        t->root[k]=p[k];
        t->rgb[k]+=.24f*(site->rgb[k]-t->rgb[k]);
    }
    float recoil=0;
    if (t->snap) {
        recoil=fmaxf(0,1.f-(drips.frame-t->snap)/7.f);
        if (recoil<=0) {
            drip_cycle(t,site);
            t->release=drips.frame+t->period;
            t->snap=0;
            return;
        }
    }
    float age=(float)(t->release>drips.frame ? t->release-drips.frame : 0);
    float phase=fminf(1,1-age/(lip?t->period:65.f));
    if (phase<=0) return;
    float grow=phase*phase;
    float length=t->length*(.10f+.62f*grow+.28f*grow*grow);
    float r=(lip?.47f:.28f)*(.85f+.26f*((t->seed>>16)&31)/31.f)*(.28f+.72f*phase);
    float alpha=fminf(1,phase*4.f)*(lip?.87f:.68f);
    if (recoil>0) {
        length*=recoil*recoil;
        alpha*=recoil;
    }
    float tip[3];
    DripPoint prev={0};
    float width=0;
    int steps=lip ? 6 : 2;
    bool valid=false;
    for (int i=0;i<=steps;i++) {
        float u=(float)i/steps,lag=u*u*fminf(1,length*.095f);
        for (int k=0;k<3;k++) tip[k]=p[k]+lag*t->swing[k];
        tip[1]-=length*u;
        // Thicken the meniscus at both ends. Pinch close to the bead.
        float w=(lip?.181f:.105f)*(.55f+2.5f*(1-u)*(1-u)+u*u*u*u);
        if (recoil>0) w*=1.f-.68f*u;
        float glint=alpha*(.69f+.31f*(1.f-u));
        if (i==steps-1) w*=.14f+.86f*fminf(1,age*.18f);
        DripPoint next;
        if (!drip_project(d,tip,&next)) { valid=false; continue; }
        if (valid) drip_quad(&prev,&next,width,w,0,t->rgb,glint);
        valid=true;
        width=w; prev=next;
    }
    if (t->snap) return;
    if (drips.frame>=t->release) {
        if (dt<=4) drip_release(t,tip,r,s);
        // The broken neck retracts on the same side before a new
        // deposition can begin. The bead now moves independently.
        t->snap=drips.frame;
    } else drip_bead(d,tip,r,r*(1.25f+.68f*grow),t->rgb,alpha);
}

static void drip_draw(const Stage6FrameState *s) {
    if (!g_camera.view_valid || !g_camera.h || !g_gpu_frame_counter || H.ndraws>=MAX_DRAWS) return;
    if (drips.generation!=H.section_generation || drips.epoch!=s->epoch ||
        g_gpu_frame_counter<drips.frame || g_gpu_frame_counter-drips.frame>8) {
        memset(drips.thread,0,sizeof drips.thread);
        memset(drips.drop,0,sizeof drips.drop);
        drips.generation=H.section_generation;
        drips.epoch=s->epoch;
        drips.frame=0;
    }
    if (drips.frame==g_gpu_frame_counter) return;
    if (!drips.count) {
        int i=0;
        while (i<DRIP_DROPS && !drips.drop[i].kind) ++i;
        if (i==DRIP_DROPS) return;
    }
    unsigned after=0;
    for (unsigned i=0;i<H.ndraws;i++) {
        const DrawCmd *d=H.draws+i;
        if ((d->layer==LAYER_WORLD_3D || d->layer==LAYER_WATER) && d->depth &&
            (unsigned)d->sx<768 && d->sy<240) after=i+1;
    }
    if (!after) return;
    drips.frame=g_gpu_frame_counter;
    DrawCmd batch=H.draws[after-1];
    batch.first=H.nverts;
    batch.cached=batch.material=NULL;
    batch.image=0; batch.blend=1; batch.pass=2;
    batch.layer=LAYER_DRIP;
    for (unsigned i=0;i<drips.count;i++) {
        const DripSite *site=drips.site+i;
        drip_feed(&batch,s,site);
    }
    drip_fall(&batch);
    batch.count=H.nverts-batch.first;
    if (!batch.count) return;
    if (g_trace_lighting)
        LOGI("drip","batch %llu %u %u",(unsigned long long)drips.frame,drips.count,batch.count);
    memmove(H.draws+after+1,H.draws+after,(H.ndraws-after)*sizeof batch);
    H.draws[after]=batch;
    H.ndraws++;
    H.draw_count++;
}
