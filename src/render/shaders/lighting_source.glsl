// Shared light contribution inside the accumulation loop. The caller
// supplies the original light index i and whether it is the player beam.
GpuLight L = lb.lights[i];
if ((L.flags & LIGHT_ACTIVE) == 0u)
    continue;

// A particle pulse has no guest vertex light or room mask. Require a
// visibility test even for the wide glossy lobe outside its diffuse pool.
bool effect = (L.flags & LIGHT_EFFECT) != 0u;
// Only the player's local muzzle can light the viewmodel without
// sampling room visibility at the depth of the wall behind it.
bool muzzle = weapon && (L.flags & LIGHT_MUZZLE) != 0u;
if (effect && !muzzle && (weapon || (!traced && L.shadow_slot == 0u))) continue;
vec3 to_light = L.pos - pos;
#ifndef TRACED_WORLD
// The viewmodel projection starts at the pivot rather than the
// guest projection origin. Lamps and panels need the same offset.
if (gun || muzzle) to_light.z-=u.fluid.z;
#endif
#if defined(TRACED_WORLD) && defined(VULKAN_VISIBILITY_FAST)
if (!beam && (L.flags & LIGHT_SEGMENT) != 0u) {
#else
if ((L.flags & LIGHT_SEGMENT) != 0u) {
#endif
    // Use the nearest point of a tube, including its end caps.
    vec3 span = L.dir * metric;
    float t = clamp(-dot(to_light * metric, span) / max(dot(span, span), 1e-5), 0.0, 1.0);
    to_light += L.dir * t;
}
#if !defined(TRACED_WORLD) || !defined(VULKAN_VISIBILITY_FAST)
bool beam = (L.flags & LIGHT_CAST_SHADOW) != 0u;
#endif
// Match the physical cone and surface normal used in the BVH.
// Only the depth lookup itself uses the stretched projection.
bool projected = beam && (!contrast || weapon);
vec3 incident = projected ? to_light : to_light * metric;
float d2 = dot(incident, incident);
// Resolve a lamp behind a perforated cover as a light in its own
// right. Occluders can remove only this source's contribution.
if ((L.flags & LIGHT_RECESS) != 0u) {
    if (weapon || semi || d2<1e-6 || d2>=L.radius*L.radius || (!traced && L.shadow_slot==0u)) continue;
    vec3 wi=incident*inversesqrt(d2);
    float facing=dot(-wi,normalize(L.dir*metric));
    float incidence=dot(surface_n,wi);
    if (facing<.34 || incidence<=0.) continue;
    float vis;
    if (traced) {
        if (group_index!=2u) {
            group_index=2u;
            group=gather_group(screen,pos.z,dz,rejectMask,group_index);
        }
        if (group.sum<=.001) continue;
        uint shift=10u+3u*(uint(-L.cos_inner)-1u);
        vis=dot(group.weights,vec4((group.masks>>shift)&7u))/(7.*group.sum);
    } else vis=room_visibility(-to_light,Ng,L.radius,L.shadow_slot,2.25);
    float r2=d2/(L.radius*L.radius);
    float cone=smoothstep(.34,.94,facing);
    float range=(1.-smoothstep(.08,.80,r2))/(1.+10.*r2);
    vec3 flux=L.color*(L.intensity*cone*range*vis*(1.-self_lit));
    // The disk integrates a bright core and a much dimmer surround.
    // Compress the very near field only, before applying visibility.
    float projectedArea=incidence/(1.+2.4*incidence);
    lit_diff+=flux*(17.*projectedArea*cavity);
    // The direct specular lobe shares the traced aperture. The actual
    // reflected lamp image comes from the first glossy hit in path_trace.
    if (contrast && (LIGHT_FLAGS & F_REFLECTIONS)!=0u && textured && !marking && !organic) {
        float align=max(0.,dot(reflect(-eye_dir,material_n),wi));
        float width=mix(.036,.18,roughness*roughness);
        float lobe=width/(width+1.-align);
        float coat=mix(.51*neutral,1.,smoothstep(.055,.91,finish))*(1.-.60*edge);
        emitters+=flux*(LAB_REFLECTION*coat*lobe*lobe*smoothstep(0.,.19,incidence)*2.25);
    }
    continue;
}
bool area_light = contrast && (LIGHT_FLAGS & F_REFLECTIONS) != 0u &&
                  !beam && !weapon && !organic && textured && !semi && !marking && finish>.055;
if (d2 >= (area_light ? 4.0 : 1.0)*L.radius*L.radius || d2 < 1e-6) continue;
if ((u.flags & F_SHAFTS)!=0u && beam && contrast && !weapon && !marking) {
    // In map mode beam_air tests the light depth along the shaft.
    // With PT the bound texture is visibility, not light depth.
    // Limit the far part of the haze at an occluded endpoint,
    // retaining the illuminated air between the eye and blocker.
    float transmittance = traced ? mix(0.35,1.0,soft.x) : 1.0;
    air += L.color * (0.070 * LAB_SHAFTS * L.intensity * transmittance *
                     beam_air(v_shadow_coord, cam_dist / L.radius));
}
vec3 ldir = incident * inversesqrt(d2);
float face_cos = clamp(dot(organic ? material_n : (projected ? Ng : surface_n), ldir), 0.0, 1.0);
if (face_cos <= 0.0) continue;
if (!beam && L.mask != 0u && u.cell_count != 0u) {
    if (!have_cell) {
        if (weapon) cell_lights=room_light_set(vec3(u.cube_axis[0].w,u.cube_axis[1].w,u.cube_axis[2].w));
        else cell_lights = (v_info.x & (1u<<31)) != 0u ? v_info.z : room_light_set(v_world_pos);
        have_cell = true;
    }
    if ((cell_lights & L.mask) == 0u) continue;
}

float horizon = smoothstep(0.0, 0.12, face_cos);
float ndotl = clamp(dot(projected ? N : material_n, ldir), 0.0, 1.0) * horizon;
float r2 = d2 / (L.radius * L.radius);
float window = 1.0 - r2;
float atten = window * window / (1.0 + (beam ? 1.55 : 2.4) * r2);
float visibility_room = 1.0;
vec3 tint = L.color;
float reflectance = u.specular_strength * (beam ? 1.15 : 1.85);

if (beam) {
    // Broad reflector spill with a soft, slightly warmer core.
    // Keep the entire footprint inside the shadow projection.
    float cosine = dot(-ldir, projected ? L.dir : normalize(L.dir * metric));
    if (cosine <= L.cos_outer) continue;
    float spill = smoothstep(L.cos_outer, L.cos_inner, cosine);
    float core = smoothstep(0.915, 0.999, cosine);
    if (contrast && !weapon) {
        // Wide, short range reflector and a collimated centre.
        // Both are shadowed by the same lens. Fade the reflector
        // with distance without adding unoccluded room fill.
        float reach = smoothstep(0.04, 0.42, cam_dist / L.radius);
        float lens = smoothstep(0.952, 0.995, cosine);
        float skirt = smoothstep(L.cos_outer, 0.950, cosine);
        float existing = max(room_base.r, max(room_base.g,room_base.b));
        // A wall square to the hot spot already gets the full
        // cosine response. Reserve some headroom on bright
        // face-on panels without starving the tunnel sides.
        float side = 1.0-smoothstep(0.48,0.96,face_cos);
        float flood = mix(0.25+0.20*side, 0.115, reach);
        float peak = mix(1.21+0.23*side,1.92,reach);
        // Preserve the central hot spot. Keep a wider pool
        // in the short, unlit part of a corridor.
        float shade = 1.0-smoothstep(0.06,0.32,dot(albedo*room_base,luma_weights));
        float fill = (0.45+0.67*side)*(1.0-reach)*shade;
        flood = min(flood*(1.0+fill),0.64*peak);
        atten *= skirt * mix(flood,peak,lens);
        // A little more throw on unlit walls without lifting
        // the ambient floor, safety lamps or first-person mesh.
        atten *= 1.0 + (0.15 + 0.30*reach)*(1.0-smoothstep(0.16,1.05,existing));
        atten *= (1.0-0.98*self_lit)/(1.0+0.60*existing);
        reflectance *= marking ? 0.85 : 1.08;
    } else {
        atten *= spill * (0.34 + 0.66 * core);
    }
    tint *= mix(vec3(0.965, 0.985, 1.0), vec3(1.075, 1.015, 0.98), core);
    if (weapon) atten *= 0.26;
    // Convert the 2.15 world-unit direct_rt lens to the current GTE
    // scale using STAGE6_LAMP_RANGE. The camera scale can vary by room.
    float lensRadius = L.radius * (2.15 / 3300.0);
    float visibility = traced ? soft.x : ((LIGHT_FLAGS & F_ENABLE_SHADOWS) != 0u)
        ? sample_flashlight_shadow(v_shadow_coord, Ng, -to_light, L.dir, lensRadius, trim) : 1.0;
#ifndef TRACED_WORLD
    if (!marking && (LIGHT_FLAGS & F_ENABLE_BOUNCE) != 0u && atten > 0.005 && v_shadow_coord.w > 0.01) {
        vec3 indirect = local_bounce(v_shadow_coord, Ng, -to_light, L.dir);
        lit_diff += tint * indirect * (L.intensity * atten);
    }
#endif
    // Deepen only the partially covered part of the footprint.
    // Keep fully lit texels and ambient light outside it intact.
    if (contrast) visibility*=mix(.39,1.,smoothstep(0.,1.,visibility));
    atten *= visibility;
    lit_diff += tint * (L.intensity * atten * ndotl * cavity * cavity) * (vec3(1.0) - F0);
} else {
    // The native wall already includes its diffuse light. Bound
    // the supplemental per-pixel detail by the local illumination.
    float support = dot(baked, tint) / max(dot(tint, vec3(1.0)), 0.001);
    if (contrast && !weapon) {
        // Smooth fade through the outer half of the same radius.
        // Keep the original BSP mask and shadow test for each light.
        float falloff = max(0.0, 1.0 - r2 * r2);
        atten = 1.30 * falloff * falloff / (1.0 + 2.0 * r2);
        if (!effect) atten *= smoothstep(0.006, 0.135, support);
        reflectance *= 1.15;
    } else {
        if (!muzzle) atten *= gun ? smoothstep(.003,.091,support) : smoothstep(0.008, 0.18, support);
    }
    if (!weapon && (traced || L.shadow_slot != 0u)) {
        float vis;
        if (traced) {
            if (group_index!=i/22u) {
                group_index=i/22u;
                group=gather_group(screen,pos.z,dz,rejectMask,group_index);
            }
            vis=source_visibility(group,i);
            // Missing plane coverage is unknown, not a clear path. Fade
            // only the extra pulse on silhouettes and newly exposed seams.
            if (effect) vis*=smoothstep(0.0,0.22,group.sum);
        } else vis=room_visibility(-to_light, Ng, L.radius, L.shadow_slot,0.73);
        // Never subtract a guessed shadow from the interpolated room
        // colour. In particular two lamps must not dim one another.
        visibility_room = vis;
        atten *= vis;
    }
    vec3 direct = tint * (L.intensity * atten);
    if (contrast && !weapon) {
        // Integrate a quadratic density kernel along the visible segment
        // from the surface to the eye, in units of the source radius.
        // For rho(t) = h² - (t-a)², h is the half-chord. The midpoint
        // form is exact even for a short, grazing segment. Bound the
        // estimate by the native room support and the same shadow ray.
        if ((u.flags & F_SHAFTS)!=0u && !semi && !marking && atten > 0.0) {
            float a = dot(incident, eye_dir)/L.radius;
            float h2 = max(0.0,1.0-r2+a*a);
            float h = sqrt(h2);
            float lo = max(0.0,a-h), hi = min(eye_range/L.radius,a+h);
            float span = max(0.0,hi-lo);
            float mid = 0.5*(hi+lo)-a;
            float column = span * max(0.0,h2-mid*mid-span*span/12.0);
            // Light in front of the eye scatters more towards the lens.
            float phase = 1.0+0.36*max(0.0,a);
            air += direct * (0.265 * LAB_SHAFTS * column * phase);
        }
        if (effect) lit_diff += direct * (ndotl * cavity * (1.0 - self_lit));
        else lit_diff += min(direct * (1.17 * ndotl), baked * 1.90);
    } else {
        if (muzzle) lit_diff+=direct*(.38*ndotl*cavity*(1.-F0));
        else if (gun) lit_diff+=min(direct*(.32*ndotl*cavity*(1.-F0)),baked*.41);
        else lit_diff += min(direct * (0.16 * ndotl), baked * 0.18);
    }
    if ((L.flags & LIGHT_SEGMENT) != 0u) reflectance *= 0.78;
}

// The broad footprint belongs to the source's projection
// on this receiver. Only the narrower glossy lobe follows
// the eye. Do both in isotropic space, before GTE stretch.
if (area_light && visibility_room > 0.0) {
    vec3 delta = to_light * metric;
    float height = max(0.0, dot(delta, surface_n));
    vec3 tangent = delta - height * surface_n;
    float radius = 0.29 * L.radius + height * 0.30;
    float local = dot(tangent,tangent) / (radius*radius);
    vec3 ray = reflect(-eye_dir, surface_n);
    // Diffuse falloff follows the point closest to the surface.
    // For specular, find the closest part of a luminous tube
    // to the reflected ray instead. Clamp at both end caps.
    vec3 highlight = delta;
    if ((L.flags & LIGHT_SEGMENT) != 0u) {
        vec3 start = (L.pos-pos)*metric;
        vec3 span = L.dir*metric;
        vec3 transverse = span-ray*dot(ray,span);
        float len2 = dot(transverse,transverse);
        if (len2 > 1e-5) {
            float t = clamp(-dot(start,transverse)/len2,0.0,1.0);
            vec3 nearest = start+t*span;
            if (dot(nearest,ray) > 0.0) highlight = nearest;
        }
    }
    float forward = max(0.0, dot(ray, highlight));
    vec3 miss = highlight - ray * forward;
    // Finite source size gives a minimum width. A rough coat spreads
    // the reflected cone further with distance, at lower peak energy.
    float roughCoat = smoothstep(0.43,0.79,roughness);
    float width = L.radius * 0.184 + forward * mix(0.053,0.164,roughCoat);
    float q = dot(miss, miss) / (width * width);
    float lobe = mix(1.0 / ((1.0+local)*(1.0+local)),
                     1.0 / ((1.0+q)*(1.0+q)), mix(0.94,0.85,roughCoat));
    // A broad return samples more of the occluded hemisphere.
    // Direct glossy paths already have their own visibility test.
    float open = mix(1.0,soft.y,mix(0.18,0.80,roughCoat));
    // A painted panel already has diffuse lighting above. Do not
    // add another broad patch with a nonzero minimum reflectivity.
    float coat = smoothstep(.055,.91,finish) * mix(.75,.29,roughCoat) *
                 (1.-.55*edge) * (1.-self_lit) * open;
    float reach = (1.0 - smoothstep(0.42, 4.0, r2)) * visibility_room;
    float core = smoothstep(0.04,0.38,lobe);
    float gain = LAB_REFLECTION * (.50+1.38*core) * lobe * coat * horizon * L.intensity * reach;
    // Increase the image of the source itself. A more distant
    // glint should not raise the whole brushed-metal floor.
    float gleam = 1.0/(1.0+q);
    float boost = ((L.flags & LIGHT_SEGMENT)!=0u ? 1.52 : 0.79) * (1.0-0.65*roughCoat);
    emitters += tint * (gain * (1.0 + boost * gleam));
}
if ((LIGHT_FLAGS & F_ENABLE_SPECULAR) != 0u && atten > 0.0) {
    float response = eval_ggx_specular(material_n, eye_dir,
                                      projected ? normalize(ldir*metric) : ldir, roughness, F0);
    if (organic) {
        // A clear interface resolves the image of each lamp. Use
        // its angular size and feather the boundary by the filtered
        // normal footprint. Keep the rest of the shell dark.
        float radius=clamp((beam ? .0020 : .023)*L.radius*inversesqrt(d2),.020,.145);
        float filterWidth=roughness*roughness*1.27+footprint*.93;
        float reach=radius+filterWidth;
        float cover=radius/reach;
        vec3 miss=ldir-reflect(-eye_dir,material_n);
        float slant=dot(miss,cross(material_n,u.cube_axis[1].xyz/metric));
        float dist=sqrt(max(0.,dot(miss,miss)-.73*slant*slant));
        float innerRadius=max(0.,radius-filterWidth);
        float disk=1.-smoothstep(innerRadius,reach,dist);
        vec3 bend=ldir-reflect(-eye_dir,filmN);
        // A convex meniscus spans a range of slopes within a pixel.
        // Project the lamp onto that short arc of reflected directions.
        // Limit its energy to the area intercepted by the finite source.
        vec3 arc=bend-miss;
        float span=dot(arc,arc);
        float t=clamp(-dot(miss,arc)/max(span,1e-6),0.,1.);
        float side=1.-smoothstep(innerRadius,reach+.055,length(miss+t*arc));
        float image=side*(.24+.76*t)*inversesqrt(1.+.32*span/(reach*reach));
        float aureole=reach*reach/(reach*reach+dist*dist);
        float bulb=20.*disk+1.67*aureole*aureole;
        // Reflect in the outer lens. A weaker return on the far lip
        // follows the incoming direction through the clear liquid.
        float glint=1.-smoothstep(innerRadius,reach+.145,length(bend));
        float rim=1.-smoothstep(.04,reach+.13,length(miss-.56*arc));
        // The narrow thread integrates more incoming directions than
        // the dome. Only its rolled edge catches the wide return.
        float sweep=1.-smoothstep(.035,.42+reach,length(miss+t*arc));
        float scatter=beadEdge*(image*4.+glint*6.5+rim*1.22)+
                      wetTrail*(1.07*sweep+.18*max(0.,dot(filmN,ldir)));
        // A convex liquid edge facing the lamp intercepts its spill,
        // while the opposite edge stays clear. No uniform rim.
        float flank=max(0.,dot(filmN-material_n,ldir));
        scatter+=beadEdge*1.05*flank*flank;
        bulb*=1.-.71*beadEdge;
        // The projected area of a wet ridge shrinks at grazing angles.
        // Its dielectric reflectivity rises, but the shoulder stays dark.
        float grazing=1.-clamp(dot(material_n,eye_dir),0.,1.);
        float gain=1.+4.2*grazing*grazing*grazing*grazing;
        response=coatWet*(.079*response+cover*cover*(beam ? .24 : 1.)*gain*(bulb+scatter));
        if (tissue==RIDGED_SHELL || tissue==HEAVY_SHELL || tissue==FLEXIBLE_SHELL || tissue==MEMBRANE) {
            // A broader, weaker return from the cuticle below the
            // liquid. Transmission falls on both passes at grazing.
            float pass=1.-pow(grazing,5.);
            response+=.124*pass*pass*eval_ggx_specular(cuticle,eye_dir,ldir,
                        .238+.58*roughness,.028);
        }
    }
    if (gun) response*=mix(.32,.84,finish);
    if (contrast && !organic && !weapon) {
        // Matte paint retains a faint dielectric catchlight. Sparse
        // glints on smoother parts survive without coating dark walls.
        response *= mix(.115,.56,smoothstep(.18,.93,finish))*(1.-self_lit);
    }
    if (contrast) response *= LAB_SPECULAR*1.50;
    lit_spec += tint * response * (reflectance * L.intensity * atten * horizon);
}
