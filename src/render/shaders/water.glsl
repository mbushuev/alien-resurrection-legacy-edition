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
    vec2 phase=vec2(.196*p.x+.113*p.y,-.133*p.x+.255*p.y)
              +seconds*vec2(2.63,-3.04)+wave.z*vec2(3.1,-2.7);
    vec2 c=cos(phase);
    float chop=smoothstep(-.56,.76,wave.z);
    wave.xy*=1.10+.33*chop;
    wave.xy+=mat2(.026,.013,-.011,.022)*c*(.32+.68*chop);
    return wave;
}

#if !defined(TRACED_WORLD) && !defined(SECTION_PATH)
// The original MAP sheet owns coverage and depth. Premultiplied absorption
// leaves the actual geometry on the far side visible in both directions.
vec4 pool_surface(vec3 baked) {
    vec3 metric=vec3(1,max(.5,u.metric_y),1);
    vec3 V=normalize((vec3(0,0,u.eye_z)-v_view_pos.xyz)*metric);
    mat3 basis=mat3(u.cube_axis[0].xyz,u.cube_axis[1].xyz,u.cube_axis[2].xyz);
    vec3 ripple=interface_waves(v_world_pos.xz,u.fluid.x);
    vec3 N=normalize((basis*vec3(ripple.x,1,ripple.y))/metric);
    if(dot(N,V)<0.) N=-N;
    float nv=clamp(dot(V,N),0.,1.);
    float under=u.fluid.y;
    float fresnel=.021+.979*pow(1.-nv,5.);
    // Critical cone for water to air. Keep the return soft at the
    // limit of the low-poly mesh, without blacking out the ceiling.
    float internal=under*(1.-smoothstep(.56,.75,nv));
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
    vec3 film=vec3(.63,.88,.96)*sqrt(fill)*(.081+.23*angle)
             *(.66+.29*ripple.z+.74*crest+1.16*crest*slope);
    float opacity=clamp(.11+.57*fresnel+.23*internal,.08,.68);
    return vec4(film+source/(1.+1.6*source),opacity);
}
#endif
