#include "../water_modes.h"
// Analytic normal of the displaced MAP surface. The raster receiver
// stores the rest normal, so add this derivative exactly once.
vec3 swell(vec2 p,float seconds) {
    vec3 wave=vec3(0.);
#define MODE(x,z,a,w,b) {vec2 k=vec2(x,z);float phase=dot(p,k)+w*seconds+b;wave+=a*vec3(-k*cos(phase),sin(phase));}
    WATER_MODES(MODE)
#undef MODE
    return wave;
}

#ifndef TRACED_WORLD
// Wake fronts travel in MAP space. The packed signed time is shared by
// the material, lens displacement and both reflection paths.
vec3 disturbance(vec3 pos,vec3 surface) {
    vec3 result=vec3(0.);
    // A low curved bow wave outside the near clip. Bend both reflected
    // and transmitted light using the same slopes as the forward pass.
    vec4 bow=WAKE_LIST[19];
    if(bow.z>0. && abs(pos.y-WAKE_LIST[0].w)<9.) {
        vec2 offset=pos.xz-WAKE_LIST[0].yz;
        vec2 side=vec2(-bow.y,bow.x);
        float along=dot(offset,bow.xy), across=dot(offset,side);
        float sideSlope=dot(surface.xy,side);
        float bend=surface.z*6.+sideSlope*7.;
        float r=along+.014*across*across-42.-bow.w-bend;
        if(abs(r)<34. && abs(across)<63.) {
            float e=bow.z*(1.-smoothstep(22.,63.,abs(across)));
            e*=1.-smoothstep(6.,34.,abs(r));
            // Fine creases follow the underlying chop. Avoid a uniform
            // bright arc when nearly parallel to the sheet.
            float curl=sin(dot(pos.xz,vec2(.39,-.23))+bend);
            float phase=r*.27+.66*curl;
            float cap=clamp(.66+3.*sideSlope+.62*surface.z+.35*curl,.08,1.22);
            result.xy+=(bow.xy+.028*across*side)*((.13*sin(phase)+.0038*r)*e);
            result.z+=e*cap*(.34+.92*max(0.,cos(phase)));
        }
    }
    for(int i=1;i<=int(WAKE_LIST[0].x);++i) {
        vec4 pulse=WAKE_LIST[i];
        if(abs(pos.y-pulse.z)>9.) continue;
        bool hit=pulse.w<0.;
        float age=hit ? -pulse.w-1. : pulse.w;
        vec2 delta=pos.xz-pulse.xy;
        float front=hit ? 4.+age*1.58 : 9.+age*.81;
        float band=(hit ? 12. : 15.)+.13*age;
        if(dot(delta,delta)>(front+band)*(front+band)+(hit ? 0. : 625.)) continue;
        float gain=1.;
        if(!hit) {
            // Successive short strokes overlap along the track. Only the
            // transverse crests travel outwards after the actor moves on.
            vec4 axes=WAKE_LIST[13+(i-1)/2];
            vec2 axis=(i&1)==1 ? axes.xy : axes.zw;
            float along=dot(delta,axis);
            if(abs(along)>=25.) continue;
            delta-=along*axis;
            gain=.39*(1.-smoothstep(1.,25.,abs(along)));
        }
        float d2=dot(delta,delta);
        float d=sqrt(d2+.25);
        float r=d-front;
        if(abs(r)>band) continue;
        float envelope=1.-(r*r)/(band*band);
        float energy=gain*(1.-smoothstep(5.,72.,age))*envelope*envelope;
        float phase=r*(hit ? .51 : .39);
        result.xy+=delta/d*(sin(phase)*energy*.122);
        result.z+=energy*max(0.,cos(phase));
    }
    return result;
}
#endif

// World-space gravity waves. Keep the large waves at grazing angles
// and filter short ripples as their footprint falls below a sample.
vec3 pool_waves(vec2 p,float seconds) {
    // Low frequency drift bends the wave fronts. No repetition at
    // quad boundaries, and no scrolling of an 8-bit texture tile.
    vec2 flow=sin(p*.012+p.yx*vec2(-.0081,.0057)+seconds*vec2(.29,-.41));
    p+=flow*17.;
    vec4 phase=p.x*vec4(.022,-.043,.064,.107)+p.y*vec4(.014,.015,.053,-.092)
              +seconds*vec4(.91,1.17,-1.43,1.98);
    #ifdef SECTION_PATH
    // Secondary rays and edge pixels may have divergent neighbours.
    vec4 weight=vec4(1.,1.,.94,.72);
#else
    vec4 weight=1.-smoothstep(vec4(.62),vec4(2.7),fwidth(phase));
#endif
    vec4 c=cos(phase+.78*sin(phase.yzwx*.54))*weight;
    c*=.8+.2*flow.xyxy;
    vec2 slope=vec2(dot(c,vec4(.058,-.039,.026,.014)),dot(c,vec4(.037,.014,.021,-.012)));
    float height=dot(c,vec4(.38,.32,.21,.09));
    return vec3(slope,height);
}

// Short ripples disperse faster than the swell. Modulation by the
// long crests breaks the regular spacing without per-frame noise.
// Keep these frequencies out of the underwater caustic calculation.
vec3 interface_waves(vec2 p,float seconds) {
    vec3 wave=pool_waves(p,seconds);
    vec3 motion=swell(p,seconds);
    wave.xy=.46*wave.xy+motion.xy;
    wave.z=.66*wave.z+.16*motion.z;
    vec2 phase=vec2(.196*p.x+.113*p.y,-.133*p.x+.255*p.y)
              +seconds*vec2(2.63,-3.04)+wave.z*vec2(3.1,-2.7);
    vec2 c=cos(phase);
    float chop=smoothstep(-.56,.76,wave.z);
    wave.xy*=1.10+.33*chop;
    // Break up parallel highlights on the long swells. Reuse the same
    // phase in the ray, reflection, surface and refraction passes.
    vec2 cap=sin(p.x*vec2(.051,-.069)+p.y*vec2(.087,.034)
                 +seconds*vec2(1.36,-1.01)+wave.z*2.8);
    wave.xy+=mat2(.026,.013,-.011,.022)*c*(.32+.68*chop);
    wave.xy+=mat2(.018,.031,-.025,.012)*cap;
    wave.z+=.16*cap.x+.12*cap.y;
    return wave;
}

#if !defined(TRACED_WORLD) && !defined(SECTION_PATH)
// The displaced MAP sheet owns coverage and depth. Premultiplied absorption
// leaves the actual geometry on the far side visible in both directions.
vec4 pool_surface(vec3 baked) {
    vec3 metric=vec3(1,max(.5,u.metric_y),1);
    vec3 V=normalize(-v_view_pos.xyz*metric);
    mat3 basis=mat3(u.cube_axis[0].xyz,u.cube_axis[1].xyz,u.cube_axis[2].xyz);
    vec3 ripple=interface_waves(v_world_pos.xz,u.fluid.x);
    vec3 response=disturbance(v_world_pos,ripple);
    ripple.xy+=response.xy;
    vec3 N=normalize((basis*vec3(ripple.x,1,ripple.y))/metric);
    if(dot(N,V)<0.) N=-N;
    float nv=clamp(dot(V,N),0.,1.);
    float under=(u.flags&F_WATER_PLANE)!=0u ? smoothstep(-4.,4.,u.fluid.y) : float(u.fluid.y>0.);
    float fresnel=.021+.979*pow(1.-nv,5.);
    // Critical cone for water to air. Keep the return soft at the
    // limit of the low-poly mesh, without blacking out the ceiling.
    float internal=under*(1.-smoothstep(.59,.74,nv));
    vec3 source=vec3(0);
    uint mask=u.cell_count>0u ? room_light_set(v_world_pos) : 0xffffffffu;
    for(uint i=0u;i<min(64u,u.light_count);++i) {
        GpuLight l=lb.lights[i];
        if(l.mask!=0u && (mask&l.mask)==0u) continue;
        vec3 delta=(l.pos-v_view_pos.xyz)*metric;
        if((l.flags&LIGHT_SEGMENT)!=0u) {
            vec3 span=l.dir*metric;
            delta+=span*clamp(-dot(span,delta)/max(1.,dot(span,span)),0.,1.);
        }
        float d2=dot(delta,delta);
        if(d2<1. || d2>=l.radius*l.radius) continue;
        vec3 L=delta*inversesqrt(d2);
        float f=1.-d2/(l.radius*l.radius);
        float gain=l.intensity*f*f;
        if((l.flags&LIGHT_CAST_SHADOW)!=0u) {
            float c=dot(normalize(l.dir*metric),-L);
            gain*=smoothstep(l.cos_outer,l.cos_inner,c);
        }
        float a=clamp(dot(reflect(-V,N),L),0.,1.);
        float spec=(u.flags&F_REFLECTIONS)!=0u ? pow(a,82.)+0.18*pow(a,14.) : 0.;
        source+=gain*l.color*(.028*abs(dot(N,L)) + spec*(.14+.62*fresnel));
    }
    float angle=fresnel+.42*internal;
    float fill=dot(baked,vec3(.24,.57,.19));
    // Grazing light traces the crest. A face-on view stays clear
    // enough to see the actual submerged structure through the sheet.
    float crest=smoothstep(.14,.86,ripple.z);
    float slope=smoothstep(.028,.125,length(ripple.xy));
    float clear=under-internal;
    float glint=smoothstep(.062,.143,length(ripple.xy))*crest;
    vec3 film=vec3(.63,.88,.96)*sqrt(fill)*(.065+.20*angle)
             *(.61+.32*ripple.z+.66*crest+1.03*crest*slope+.84*glint);
    float separation=(u.flags&F_WATER_PLANE)!=0u ? smoothstep(0.,32.,abs(u.fluid.y)) : 1.;
    // A crest directly on the lens must not turn into a screen-sized flare.
    film*=(1.-.58*clear)*mix(.14,1.,separation);
    float opacity=clamp(.087+.52*fresnel+.18*internal-.056*clear,.03,.61);
    // At the crossing the clipped sheet can occupy nearly the entire
    // lens with one wave sample. Keep its distant edge, fade the near cap.
    float edge=smoothstep(1.,28.,length(v_view_pos.xyz*metric)*u.fluid.z);
    // A narrow aerated rim that fades along with the refracted front.
    float rim=min(response.z,1.)*mix(.18,1.,max(separation,edge));
    film+=rim*vec3(.54,.80,.86)*(.055+.32*sqrt(fill));
    opacity+=rim*.15;
    return edge*vec4(film+source/(1.+1.6*source)*mix(.40,1.,separation),opacity);
}
#endif
