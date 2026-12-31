#version 450
// Painted light fixtures often have no dynamic light node. Their
// positions come from the texture footprint on the original triangles.
#extension GL_GOOGLE_include_directive : require
#include "oled.glsl"
#include "skin.glsl"
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_col;
layout(set = 2, binding = 0) uniform sampler2D surface;
layout(set = 2, binding = 1) uniform sampler2D scene_tex;
layout(set = 2, binding = 2) uniform sampler2D panel_depth;
layout(set = 2, binding = 3) uniform sampler2D environment;
struct Panel {
    vec4 center_size;
    vec4 color_age;
    vec4 axis_u;
    vec4 axis_v;
};
struct PanelImage { vec4 rect; uvec4 texel[16]; };
layout(set = 3, binding = 0, std140) uniform Lights {
    vec4 rect;
    vec4 cam;
    float inv_fade; float count; float metric_y; float eye_z;
    float shadow_near; float tan_half; float columns; float tile_size;
    float specular; float traced; vec2 reserved;
    Panel lamps[24];
    PanelImage image[24];
    vec4 world[3];
    vec4 wake[20];
} u;

#define SECTION_PATH
#define WAKE_LIST u.wake
#include "water.glsl"

vec3 phosphor(int i,ivec2 ij) {
    int k=ij.x+ij.y*8;
    vec4 c=unpackUnorm4x8(u.image[i].texel[k>>2][k&3]);
    return c.rgb*c.a;
}

// Project the mirror ray into the same UV footprint as the light.
// Keep the diffuse skirt smooth. Only the focused image carries detail.
vec3 panel_image(int i,vec2 xy) {
    vec4 rect=u.image[i].rect;
    vec2 st=clamp((rect.xy+xy*vec2(abs(rect.z),rect.w))*8.0-0.5,0.0,6.999);
    ivec2 k=ivec2(st);
    vec2 f=fract(st);
    vec3 c=mix(mix(phosphor(i,k),phosphor(i,k+ivec2(1,0)),f.x),
               mix(phosphor(i,k+ivec2(0,1)),phosphor(i,k+ivec2(1)),f.x),f.y);
    return clamp(c*2.15+0.16,0.18,1.35);
}

// The raster pass indexes the atlas with integer division. A rounded
// reciprocal of the column count can put the first light of a row in
// the previous row, picking an unrelated occluder as panels reorder.
vec2 tile_origin(int id) {
    uint columns=uint(u.columns);
    uint row=uint(id)/columns;
    return vec2(uint(id)-row*columns,row)*u.tile_size;
}

// Inverse depth is affine across a planar receiver. Compare four
// neighbours against that plane to avoid floating and stair-stepped
// shadows on the deck. Never gather across a tile boundary.
float footprint(vec2 origin, vec2 st, vec2 tap, float depth, vec2 slope, vec2 atlas, out float separation) {
    vec2 p = clamp(st + tap, vec2(0), vec2(u.tile_size - 1.001));
    vec2 base = floor(p);
    vec4 z = textureGather(panel_depth, (origin + base + 1.0) / atlas);
    vec4 plane = depth + dot(slope,base-st) + vec4(slope.y,slope.x+slope.y,slope.x,0);
    // The GTE raster and the immutable world use different subpixel
    // rounding. Bound the depth mismatch by a fraction of a tile
    // texel and a small world-space tolerance, even on a grazing deck.
    float eps = depth*(0.0025 + min(0.018,0.16*depth)) + 0.16*length(slope);
    // 1 - smoothstep(-eps, eps, plane + eps - z). Evaluate coverage
    // directly in blocker space. All four samples share one scale.
    vec4 occlusion = smoothstep(vec4(0), vec4(2.0*eps), z-plane);
    vec2 f = fract(p);
    vec4 w=vec4((1.0-f.x)*f.y,f.x*f.y,f.x*(1.0-f.y),(1.0-f.x)*(1.0-f.y));
    // Estimate the blocker distance from the same gather used for PCF.
    // The return value and the radius share slope bias and tap weights.
    vec4 blocked=w*occlusion;
    float coverage=dot(blocked,vec4(1.0));
    separation=dot(blocked,max(z-plane-eps,vec4(0)))/max(coverage,0.35);
    return 1.0-coverage;
}

float visibility(int id, vec3 xyz, vec3 N, vec2 diameter) {
    if (u.shadow_near <= 0.0 || xyz.z <= u.shadow_near) return 1.0;
    vec2 proj = xyz.xy / (xyz.z*u.tan_half);
    vec2 atlas = vec2(textureSize(panel_depth,0));
    vec2 origin = tile_origin(id);
    vec2 st = (proj*0.5+0.5)*u.tile_size-0.5;
    float q = u.shadow_near / xyz.z;
    vec2 slope = N.xy * (2.0*u.tan_half*u.shadow_near /
                           (u.tile_size*min(dot(N,xyz),-0.015*xyz.z)));
    float gap, unused;
    float vis = footprint(origin,st,vec2(0),q,slope,atlas,gap);
    // Tile axes follow the fixture. Each side projects its own width
    // onto the receiving plane. A strip cannot blur across its short
    // axis as much as a square panel of the same area.
    vec2 radius = 0.58 + min(vec2(2.65),diameter*(gap*u.tile_size/(u.shadow_near*12.0*u.tan_half)));
    vec2 step0 = vec2(0.91,0.41)*radius;
    vec2 step1 = vec2(-0.41,0.91)*radius;
    float ring = footprint(origin,st, step0,q,slope,atlas,unused)
               + footprint(origin,st,-step0,q,slope,atlas,unused)
               + footprint(origin,st, step1,q,slope,atlas,unused)
               + footprint(origin,st,-step1,q,slope,atlas,unused);
    return 0.28*vis + 0.18*ring;
}

// Two equal-energy intervals, each with its own angle, extinction
// and shadow. A single median visibility made an entire beam pop as
// a pipe crossed the ray. No frame-dependent jitter or history here.
float air_tap(int id, vec3 delta, vec3 T, vec3 B, vec3 D, float width, float travel, float along) {
    float h = dot(delta,D);
    float front = smoothstep(0.0,0.42,h/width);
    if (front < 0.001) return 0.0;
    float visible = 1.0;
    if (u.shadow_near>0 && h>u.shadow_near) {
        vec2 p = vec2(dot(delta,T),dot(delta,B))/(u.tan_half*h);
        float rim = max(abs(p.x),abs(p.y));
        if (rim>=1.0) return 0.0;
        vec2 st = (p*0.5+0.5)*u.tile_size-0.5;
        float ignored;
        float lit = footprint(tile_origin(id),st,vec2(0),u.shadow_near/h,vec2(0),
                              vec2(textureSize(panel_depth,0)),ignored);
        visible = lit*(1.0-smoothstep(0.80,1.0,rim));
    }
    float mu = along * inversesqrt(max(1e-6,dot(delta,delta)));
    float phase = 0.96/(1.0-0.28*clamp(mu,-1.0,1.0));
    return front*visible*phase*exp2(-0.105*travel*u.inv_fade);
}

// Clip to the visible portion of the finite haze volume.
float scattering(Panel light, int id, vec3 view, float path, vec3 eye) {
    vec3 to_light = (light.center_size.xyz-eye)*vec3(1.0,u.metric_y,1.0);
    float t = dot(to_light,view);
    float extent = light.center_size.w;
    if (t <= 0.0 || t > path+extent*6.0) return 0.0;
    vec3 offset = view*t - to_light;
    float d2 = dot(offset,offset);
    float a = extent*extent;
    if (d2>36.0*a) return 0.0;
    vec3 T=light.axis_u.xyz, B=light.axis_v.xyz, D=cross(T,B);
    // Clip the view segment to the finite haze volume and the emitting
    // side of the panel. Integrating both sides painted a bright ring
    // behind wall lamps. The closest point alone misses head-on light.
    float limit = sqrt(max(0.0,36.0*a-d2));
    float lo = max(0.0,t-limit);
    float hi = min(path,t+limit);
    float slope = dot(view,D);
    float origin_h = dot(to_light,D);
    if (slope > 0.0001) lo = max(lo,origin_h/slope);
    if (slope < -0.0001) hi = min(hi,origin_h/slope);
    if (lo >= hi) return 0.0;
    float width = sqrt(d2+a);
    // Signed angle between (width,lo-t) and (width,hi-t). Computing
    // atan2(cross,dot) once also avoids subtracting two close angles.
    float arc=atan((hi-lo)*width,width*width+(lo-t)*(hi-t));
    float integral=arc*extent/width;
    // In angle space the inverse-square integral is uniform.
    // Bisect normalised endpoint vectors to get the quarter angles
    // without evaluating two additional tangent functions.
    vec2 a0=normalize(vec2(width,lo-t)), a1=normalize(vec2(width,hi-t));
    vec2 mid=normalize(a0+a1);
    vec2 sample_t=t+width*(vec2(a0.y,a1.y)+mid.y)/(vec2(a0.x,a1.x)+mid.x);
    sample_t=clamp(sample_t,lo,hi);
    float first=air_tap(id,view*sample_t.x-to_light,T,B,D,width,sample_t.x,t-sample_t.x);
    float second=air_tap(id,view*sample_t.y-to_light,T,B,D,width,sample_t.y,t-sample_t.y);
    return 0.5*(first+second)*integral*(1.0-smoothstep(4.0,36.0,d2/a));
}

// Resolve the lower-resolution radiance with depth-aware weights.
// Avoid bleeding background radiance onto a foreground object.
vec3 environment_light(float z, float coat, vec2 slope) {
    vec2 grid=vec2(textureSize(environment,0));
    vec2 st=v_uv*grid-0.5;
    float total=0.0;
    vec3 sum=vec3(0);
    if(u.traced>1.5) {
        // The section history is already denoised at 480x270. A
        // plane-correct bilinear gather avoids another Gaussian and
        // does not reject the far half of a sloping deck footprint.
        vec2 f=fract(st);
        for(int i=0;i<4;i++) {
            vec2 tap=vec2(i&1,i>>1);
            vec2 w=mix(1.0-f,f,tap);
            vec4 r=textureLod(environment,(floor(st)+tap+0.5)/grid,0);
            float err=abs(abs(r.w)*(1.0+dot(slope/grid,tap-f))-z)/z;
            float weight=w.x*w.y*(1.0-smoothstep(0.006,0.032,err));
            sum+=weight*r.rgb;
            total+=weight;
        }
        return sum/max(0.001,total);
    }
    for (int j=-1;j<=1;++j)
        for (int i=-1;i<=1;++i) {
            vec2 p=floor(st+0.5)+vec2(i,j);
            vec4 r=textureLod(environment,(p+0.5)/grid,0.0);
            vec2 d=p-st;
            // Compare depths on the receiving plane as for section PT.
            // Raw Z would discard one side of a sloping floor every time
            // the local reflection footprint crossed a grid row.
            float err=abs(abs(r.w)*(1.0+dot(slope/grid,d))-z)/z;
            // Quadratic B-spline weights approach zero smoothly at the
            // boundary of the 3x3 neighbourhood, including on grid changes.
            vec2 a=abs(d);
            vec2 edge=max(vec2(0),vec2(1.5)-a);
            vec2 basis=mix(0.75-a*a,0.5*edge*edge,greaterThan(a,vec2(0.5)));
            // Retain a narrower highlight on polished receivers.
            float w=basis.x*basis.y*exp2(-0.6*coat*dot(d,d))*
                    (1.0-smoothstep(0.015,0.055,err));
            sum+=r.rgb*w;
            total+=w;
        }
    return sum/max(0.001,total);
}

#include "receiver_tap.glsl"

void main() {
    o_col = vec4(0);
    vec2 page = u.rect.xy + v_uv * u.rect.zw;
    vec2 offset;
    vec4 s=receiver_tap(page,u.cam.zw,offset);
    float finish = length(s.xyz);
    if (s.w <= 0.0 || finish < 0.1) return;
    vec3 n = s.xyz / finish;
    vec3 eye = vec3((page - u.cam.xy) / u.cam.zw, 1.0);
    if (dot(n,eye) > 0) n = -n;
    float nv = -dot(eye,n) / length(eye);
    // The receiver stores a pigment-based estimate. A neutral grey
    // texel alone is insufficient evidence for a mirror finish.
    bool liquid=finish>1.25;
    bool skin=finish<.20;
    float gloss=skin ? receiver_gloss(finish) : 1.;
    if (skin) finish=1.;
    float coat = smoothstep(.268,.80,finish);
    float smoothFilm = smoothstep(.61,.97,finish);
    float range = s.w * length(eye) * u.inv_fade;
    float valid = (1.0 - smoothstep(2.4,6.1,range)) * smoothstep(0.015,0.06,nv);
    if (valid <= 0.0) return;

    float z = s.w * (1.0 + clamp(dot(n.xy,offset) / dot(n,eye), -0.05, 0.05));
    vec2 plane_slope = n.xy*u.rect.zw/(u.cam.zw*min(-0.002,dot(n,eye)));
    vec3 pos = eye*z;
    // Reconstruct depth in the raster basis first. Undo pixel aspect
    // for distances and apply the inverse transpose to the normal.
    vec3 metric = vec3(1.0,u.metric_y,1.0);
    n = normalize(n/metric);
    vec3 incoming = (pos-vec3(0,0,u.eye_z))*metric;
    float path = max(length(incoming),1e-5);
    incoming /= path;
    vec3 air = vec3(0);
    // Reconstruct the physical receiver first. Only the optical normal
    // follows the waves, never the shadow lookup or the depth plane.
    vec3 optical=n;
    if (liquid) {
        vec4 point=vec4(pos,1.);
        vec2 xz=vec2(dot(u.world[0],point),dot(u.world[2],point));
        vec3 surface=interface_waves(xz,u.reserved.y);
        vec2 slope=surface.xy+disturbance(vec3(xz.x,dot(u.world[1],point),xz.y),surface).xy;
        vec3 up=u.world[1].xyz;
        vec3 wave=(up+u.world[0].xyz*slope.x+u.world[2].xyz*slope.y)/metric;
        if (dot(wave,wave)>1e-12) optical=normalize(dot(wave,n)<0. ? -wave : wave);
    }
    vec3 ray = reflect(incoming,optical);
    nv = clamp(-dot(incoming,optical),0.0,1.0);
    vec3 sum = vec3(0);
    // Diffuse response follows the original coloured surface. Use the
    // scene before weapon and lens overlays to avoid any feedback loop.
    vec4 scene = textureLod(scene_tex,page / vec2(384,240),0);
    float pigment = max(0.0,2.0*scene.a-1.0);
    vec3 base = scene.rgb;
    vec3 tint = base / max(0.08,max(base.r,max(base.g,base.b)));
    vec3 diffuse = pigment * mix(vec3(1), tint, 0.32);
    vec3 direct = vec3(0);
    float fresnel = 0.16 + 0.84 * (1.0-nv) * (1.0-nv);
    for (int i = 0; i < int(u.count); ++i) {
        Panel light = u.lamps[i];
        if ((int(u.reserved.x)&2)!=0) air += light.color_age.rgb * (light.color_age.w * scattering(light,i,incoming,path,vec3(0,0,u.eye_z)));
        vec3 delta = (light.center_size.xyz - pos)*metric;
        float facing = dot(n,delta);
        float extent = light.center_size.w;
        float d2 = dot(delta,delta);
        if (facing <= 0.0 || d2 > 14.44/(u.inv_fade*u.inv_fade)) continue;
        vec3 T = light.axis_u.xyz, B = light.axis_v.xyz;
        vec3 D = cross(T,B);
        vec3 local = vec3(-dot(T,delta),-dot(B,delta),-dot(D,delta));
        float axis = max(abs(local.x),abs(local.y));
        if (local.z <= 0.4*axis || local.z < 0.015*extent) continue;
        float dist = sqrt(max(d2,1.0));
        float coverage = smoothstep(0.40,0.53,local.z/max(1.0,axis));
        float emit = clamp(local.z/dist,0.0,1.0);
        float receive = clamp(facing/dist,0.0,1.0);
        float weight = coverage * light.color_age.w * (1.0-smoothstep(1.4,3.8,dist*u.inv_fade));
        float area = extent*extent;
        bool display = u.image[i].rect.z<0.0;
        float irradiance = emit*receive*area/(area+0.74*d2);
        // Return the broad part of the incident light as diffuse fill on
        // dry paint, without sharpening the image of the source.
        irradiance*=display ? .24 : .58;
        // Keep the projection footprint stationary. The glossy part
        // tracks the closest point of the luminous rectangle to the
        // reflection direction, broadened by the receiver roughness.
        // The broad footprint belongs to the emitter. Projecting it
        // down each receiver normal makes a shallow ramp look like a
        // second lamp along the entire seam. Keep the mirror term below
        // on the true normal, including its material Fresnel response.
        // Blend back to the receiver plane for cross-lighting. A
        // wall fixture must not project its footprint along a floor.
        float response = 0.0;
        vec3 imprint=vec3(1);
        if (coat > 0.0 && u.specular > 0.0) {
            float aligned = smoothstep(0.82,0.96,-dot(D,n));
            vec3 tangent = delta - n*facing;
            float reach = extent*1.16 + 0.26*mix(facing,local.z,aligned);
            float radial = mix(dot(tangent,tangent),dot(local.xy,local.xy),aligned)/(reach*reach);
            vec2 half_size = vec2(light.axis_u.w, light.axis_v.w);
            // A thin strip has less angular coverage than a square
            // panel. Spread its response across the roughness footprint.
            float strip = 1.0-min(half_size.x,half_size.y)/max(1.0,max(half_size.x,half_size.y));
            // Concentrate the mirror core on polished steel, preserving
            // the rough shoulder and the footprint of the actual lamp.
            float focus = u.traced>1.5 ? smoothstep(0.14,0.91,coat) : 0.0;
            float projected = dot(delta,ray);
            float spec = 0.0;
            vec2 face_uv=vec2(0);
            // Project the specular ray onto the actual rectangular light.
            // On a miss, solve for the closest point of the projected
            // rectangle instead of rounding both ends to the same radius.
            // The projected smoothstep below is zero behind the ray.
            if (projected > 0.0) {
                vec2 along = vec2(dot(ray,T),dot(ray,B));
                vec2 offset = clamp(local.xy+along*max(0.0,projected),-half_size,half_size);
                vec2 inv = 1.0/max(vec2(0.001),1.0-along*along);
                vec2 rhs = projected + along*local.xy;
                // Constrained least squares in the plane normal to the ray.
                for (int pass_i=0; pass_i<2; ++pass_i) {
                    float t = (rhs.x + along.y*offset.y)*inv.x;
                    offset.x = clamp(local.x+along.x*max(0.0,t),-half_size.x,half_size.x);
                    t = (rhs.y + along.x*offset.x)*inv.y;
                    offset.y = clamp(local.y+along.y*max(0.0,t),-half_size.y,half_size.y);
                }
                float plane = local.z/max(0.001,-dot(ray,D));
                face_uv=clamp((local.xy+along*plane)/half_size,-1.0,1.0);
                vec3 to_patch = delta + offset.x*T + offset.y*B;
                vec3 miss = to_patch - ray*max(0.0,dot(to_patch,ray));
                // The rectangle already represents source length. Do not
                // broaden a narrow strip across its short axis as well.
                float linear = smoothstep(0.76,0.95,strip);
                float width = extent*0.24 + dist*mix(mix(0.078,0.034,coat)+0.040*strip,
                                                       mix(0.025,0.015,coat),linear);
                width *= 1.0-0.39*focus;
                // Convolve the finite source with a roughness cone. Spread
                // broad fixtures without widening a tube into a wall of light.
                // The cuticle resolves the luminous rectangle itself.
                // Give its border a small footprint for moving receivers.
                if (skin) width=max(.016*dist,width*.32)/gloss;
                float blur=dist*(1.-smoothFilm)*mix(display ? .074 : .040,.010,linear);
                float spread=width+blur;
                float integral=(half_size.x+width)*(half_size.y+width)/
                               ((half_size.x+spread)*(half_size.y+spread));
                width=spread;
                float q = dot(miss,miss)/(width*width);
                spec = sqrt(integral)*smoothstep(0.0,extent*0.5,projected)/((1.0+q)*(1.0+q));
            }
            float pool = 1.0/((1.0+radial)*(1.0+radial));
            // Include the broad reflection under long fluorescent tubes.
            // On end-on views their narrow image alone loses most of the
            // energy to the housing. Keep the skirt local to the footprint.
            float footprint_lobe = (0.36 + (0.42 + 0.15*aligned)*strip*strip)*pool;
            // A subpixel slot has lower integrated energy than a CRT.
            // The old strip boost amplified both the true hit and its proxy.
            float slit=smoothstep(0.73,0.96,strip);
            spec *= (1.0+0.44*focus)*(1.0-0.31*slit);
            if (smoothFilm>0. && spec>0.008 && slit<1.0 && u.image[i].rect.z!=0.0)
                imprint=mix(imprint,panel_image(i,face_uv),smoothFilm*smoothstep(0.008,0.45,spec)*(1.0-slit));
            // Separate the image of the emitter from the much wider
            // diffuse footprint. Roughness broadens the image above.
            // Do not attenuate that integrated energy a second time.
            float falloff=1.-mix(nv,clamp(abs(dot(incoming,D)),0.,1.),aligned);
            float poolEnergy=footprint_lobe*(.16+.84*falloff*falloff);
            float lobe=footprint_lobe+.88*spec;
            float alignment=smoothstep(.018,.31,spec);
            float glaze=smoothstep(.258,.415,finish);
            // A colour texture only estimates finish. Dark steel can
            // reflect a lamp even if most of the artwork is black.
            float steel=glaze*mix(.45,1.,coat);
            float source=mix(display ? .50 : .68,display ? .66 : .86,smoothFilm);
            float narrow=1.+slit*mix(.48,.11,smoothFilm);
            float image=.88*spec*fresnel*steel*source*narrow;
            // Keep the broad footprint of lights near their specular
            // direction. Oblique steel still catches a soft lamp image.
            float skirt=poolEnergy*coat*(display ? .085 : .19);
            if (!liquid) {
                float focusWeight=smoothstep(.03,.44,spec);
                image*=mix(.95,display ? 1.04 : 1.13,focusWeight);
                skirt*=mix(.79,1.12,alignment);
            }
            float energy=liquid ? poolEnergy+.88*spec*fresnel :
                                  skirt+image*mix(.53,1.,alignment);
            // A wet dielectric catches the emitter, not the broad
            // footprint designed for rough decks.
            if (skin) energy=spec*gloss*(.76*gloss+1.26*pow(1.-nv,5.));
            float glossy = u.specular * energy * smoothstep(0.0,0.075,lobe) *
                           (extent/(extent+0.055*dist)) * smoothstep(0.0,extent*0.65,facing) * sqrt(emit);
            response=glossy*LAB_REFLECTION*(2.04+1.72*smoothstep(.04,.38,lobe));
            if (liquid && display) response*=.62;
            response *= 1.0 + 0.42*smoothstep(0.70,2.4,range)*smoothstep(0.05,0.42,spec);
        }
        if (weight*max(response,irradiance) < 0.00015) continue;
        vec3 local_n = vec3(dot(T,n),dot(B,n),dot(D,n));
        float vis = visibility(i,local,local_n,2.0*vec2(light.axis_u.w,light.axis_v.w));
        vec3 lamp = light.color_age.rgb * (weight*vis);
        sum += lamp * response * imprint;
        direct += lamp * irradiance;
    }
    // Add diffuse energy in approximate linear light. Return only the
    // gain over the existing surface so overlapping lamps share one
    // shoulder. Preserve the black floor and clamp near-field peaks.
    vec3 pedestal = base + 0.040;
    vec3 fill = sqrt(pedestal*pedestal + .67*diffuse*direct) - pedestal;
    sum = valid*(sum + fill) + (0.080 * LAB_SHAFTS)*air/(1.0+0.35*air);
    if (u.traced>0.0) sum+=valid*environment_light(z,coat,plane_slope);
    // Mark temporally resolved section samples for the final filter.
    // Preserve highlight headroom in the FP16 branch.
    // A near-monochromatic reflection has no neutral specular core.
    // Roll off that excess before the final grade in either output mode.
    float peak=max(sum.r,max(sum.g,sum.b));
    float narrow=smoothstep(0.35,0.84,(peak-max(min(sum.r,sum.g),min(max(sum.r,sum.g),sum.b)))/max(peak,0.01));
    vec3 resolved=sum/(1.0+mix((int(u.reserved.x)&1)!=0 ? 1.86 : 2.2,4.2,narrow)*peak);
    o_col = vec4(resolved, u.traced>1.5 ? -z : z);
}
