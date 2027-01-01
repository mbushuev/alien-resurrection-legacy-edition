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
#ifdef PANEL_STORE
layout(location=1) out vec4 panel_sum;
layout(location=2) out vec4 panel_direct;
layout(location=3) out vec4 panel_surface;
#endif
#ifdef PANEL_LOAD
layout(set=2,binding=4) uniform sampler2D saved_sum;
layout(set=2,binding=5) uniform sampler2D saved_direct;
layout(set=2,binding=6) uniform sampler2D saved_surface;
#endif
#if defined(PANEL_SPLIT) && defined(PANEL_LOAD)
layout(set=2,binding=7) uniform sampler2D fixed_depth;
#elif defined(PANEL_SPLIT)
layout(set=2,binding=4) uniform sampler2D fixed_depth;
#endif
#ifdef PANEL_BOUNDED
layout(set=2,binding=4) uniform sampler2D lower;
#endif
#if defined(PANEL_LOAD) && defined(PANEL_SPLIT)
#define PANEL_BINDING 8
#elif defined(PANEL_LOAD)
#define PANEL_BINDING 7
#elif defined(PANEL_BOUNDED) || defined(PANEL_SPLIT)
#define PANEL_BINDING 5
#else
#define PANEL_BINDING 4
#endif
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
    vec4 world[3];
    vec4 wake[20];
} u;
layout(set=2,binding=PANEL_BINDING,std430) readonly buffer Fixtures {
    Panel lamps[256];
    PanelImage image[256];
} fixtures;

// Derived once in upload_panels. Each array fits a 4 KiB SDL uniform slot.
layout(set=3,binding=1,std140) uniform Profile { vec4 shape[256]; } profile;
layout(set=3,binding=2,std140) uniform Basis { vec4 plane[256]; } axes;
#define SECTION_PATH
#define WAKE_LIST u.wake
#include "water.glsl"

vec3 phosphor(int i,ivec2 ij) {
    int k=ij.x+ij.y*8;
    vec4 c=unpackUnorm4x8(fixtures.image[i].texel[k>>2][k&3]);
    return c.rgb*c.a;
}

// Project the mirror ray into the same UV footprint as the light.
// Keep the diffuse skirt smooth. Only the focused image carries detail.
vec3 panel_image(int i,vec2 xy) {
    vec4 rect=fixtures.image[i].rect;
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

// One vector lane per ring tap, all four neighbours of each gather.
// Transpose before interpolating so independent reads can overlap.
vec4 blocker_coverage(vec4 z, vec4 plane, float inv_span) {
    vec4 t = clamp((z-plane)*inv_span,0.0,1.0);
    return t*t*(3.0-2.0*t);
}

// Depth from the immutable section and moving casters compose per tap,
// before any bias, coverage test, or interpolation.
vec4 read_depth(vec2 at) {
    vec4 moving=textureGather(panel_depth,at);
#ifdef PANEL_SPLIT
    return max(moving,textureGather(fixed_depth,at));
#else
    return moving;
#endif
}

float visibility(int id, vec3 xyz, vec3 N, vec2 diameter, float ringWeight) {
    if (u.shadow_near <= 0.0 || xyz.z <= u.shadow_near) return 1.0;
    vec2 proj = xyz.xy / (xyz.z*u.tan_half);
    vec2 atlas = vec2(textureSize(panel_depth,0));
#ifdef PANEL_SPLIT
    vec2 origin=tile_origin(int(axes.plane[id].w));
#else
    vec2 origin=tile_origin(id);
#endif
    vec2 st = (proj*0.5+0.5)*u.tile_size-0.5;
    float q = u.shadow_near / xyz.z;
    vec2 slope = N.xy * (2.0*u.tan_half*u.shadow_near /
                           (u.tile_size*min(dot(N,xyz),-0.015*xyz.z)));
    // Evaluate the central gather first. Its blocker separation sets
    // the radius. All five gathers use the same receiver bias.
    float eps = q*(0.0025 + min(0.018,0.16*q)) + 0.16*length(slope);
    float inv_span = 0.5/eps;
    float edge = u.tile_size - 1.001;
    vec2 p = clamp(st,0.0,edge);
    vec2 base = floor(p);
    vec4 z = read_depth((origin+base+1.0)/atlas);
    vec4 plane = q + dot(slope,base-st) + vec4(slope.y,slope.x+slope.y,slope.x,0);
    vec2 f = fract(p);
    vec4 w = vec4((1.0-f.x)*f.y,f.x*f.y,f.x*(1.0-f.y),(1.0-f.x)*(1.0-f.y));
    vec4 blocked = w*blocker_coverage(z,plane,inv_span);
    float cover = dot(blocked,vec4(1.0));
    if (ringWeight<=0.) return 1.0-cover;
    float gap = dot(blocked,max(z-plane-eps,vec4(0)))/max(cover,0.35);
    // Tile axes follow the fixture. Each side projects its own width
    // onto the receiving plane. A strip cannot blur across its short
    // axis as much as a square panel of the same area.
    vec2 radius = 0.58 + min(vec2(2.65),diameter*(gap*u.tile_size/(u.shadow_near*12.0*u.tan_half)));
    vec2 step0 = vec2(0.91,0.41)*radius;
    vec2 step1 = vec2(-0.41,0.91)*radius;
    // Match the original (+u,-u,+v,-v) order. Clamp each footprint
    // before floor so even the last 2x2 stays within this light's tile.
    vec4 px = clamp(st.x+vec4(step0.x,-step0.x,step1.x,-step1.x),0.0,edge);
    vec4 py = clamp(st.y+vec4(step0.y,-step0.y,step1.y,-step1.y),0.0,edge);
    vec4 bx = floor(px), by = floor(py);
    vec4 dx = px-bx, dy = py-by;
    vec4 a = read_depth((origin+vec2(bx.x,by.x)+1.0)/atlas);
    vec4 b = read_depth((origin+vec2(bx.y,by.y)+1.0)/atlas);
    vec4 c = read_depth((origin+vec2(bx.z,by.z)+1.0)/atlas);
    vec4 d = read_depth((origin+vec2(bx.w,by.w)+1.0)/atlas);
    // Inverse depth is affine on the receiver, including grazing floors.
    vec4 ref = q + (slope.x*(bx-st.x) + slope.y*(by-st.y));
    vec4 top = mix(blocker_coverage(vec4(a.x,b.x,c.x,d.x),ref+slope.y,inv_span),
                   blocker_coverage(vec4(a.y,b.y,c.y,d.y),ref+(slope.x+slope.y),inv_span),dx);
    vec4 bottom = mix(blocker_coverage(vec4(a.w,b.w,c.w,d.w),ref,inv_span),
                      blocker_coverage(vec4(a.z,b.z,c.z,d.z),ref+slope.x,inv_span),dx);
    float ring = 4.0-dot(mix(bottom,top,dy),vec4(1.0));
    return mix(1.0-cover,0.28*(1.0-cover)+0.18*ring,ringWeight);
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
#ifdef PANEL_STORE
    panel_surface=panel_sum=panel_direct=vec4(0);
#endif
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
    float focus = u.traced>1.5 ? smoothstep(0.14,0.91,coat) : 0.0;
    // Dark steel can still reflect a lamp even on near-black paint.
    float steel = smoothstep(.258,.415,finish)*mix(.45,1.,coat);
    float range_weight = .42*smoothstep(.70,2.4,range);
    float fresnel = 0.16 + 0.84 * (1.0-nv) * (1.0-nv);
    int first_light=0;
#ifdef PANEL_LOAD
    // Projection, lamp prefix and shadow atlas have matched on the CPU.
    // Validate the actual normal/material/depth sample as well. Water has
    // a moving optical normal even for a perfectly static receiver.
    ivec2 pixel=ivec2(gl_FragCoord.xy);
    if (!liquid && all(equal(s,texelFetch(saved_surface,pixel,0)))) {
        sum=texelFetch(saved_sum,pixel,0).xyz;
        direct=texelFetch(saved_direct,pixel,0).xyz;
#ifdef PANEL_SPLIT
        first_light=int(u.count);
#else
        first_light=max(PANEL_PREFIX,int(u.count)*3/4);
#endif
    }
#endif
    for (int i = first_light; i < int(u.count); ++i) {
#if defined(PANEL_STORE) && !defined(PANEL_SPLIT)
        if (i==max(PANEL_PREFIX,int(u.count)*3/4)) {
            panel_surface=s;
            panel_sum=vec4(sum,0);
            panel_direct=vec4(direct,0);
        }
#endif
        Panel light = fixtures.lamps[i];
        vec3 delta = (light.center_size.xyz - pos)*metric;
        float facing = dot(n,delta);
        float extent = abs(light.center_size.w);
        float d2 = dot(delta,delta);
        if (facing <= 0.0 || d2 > 14.44/(u.inv_fade*u.inv_fade)) continue;
        vec3 T = light.axis_u.xyz, B = light.axis_v.xyz;
        vec3 D = axes.plane[i].xyz;
        vec3 local = vec3(-dot(T,delta),-dot(B,delta),-dot(D,delta));
        float axis = max(abs(local.x),abs(local.y));
        if (local.z <= 0.4*axis || local.z < 0.015*extent) continue;
#ifdef PANEL_BOUNDED
        // The farthest filtered depth texel is less than 3.94 pixels
        // from st. Include twice the PCF bias and a rounding margin.
        // If even the minimum depth fully blocks the entire footprint,
        // neither the diffuse nor the glossy term can reach this pixel.
        if (local.z>u.shadow_near) {
            vec2 st=(local.xy/(local.z*u.tan_half)*.5+.5)*u.tile_size-.5;
            float lo=texelFetch(lower,ivec2(tile_origin(i)+clamp(st,0.,u.tile_size-1.))/8,0).x;
            vec3 ln=vec3(dot(T,n),dot(B,n),dot(D,n));
            vec2 slope=abs(ln.xy*(2.*u.tan_half*u.shadow_near/(u.tile_size*min(dot(ln,local),-.015*local.z))));
            float q=u.shadow_near/local.z;
            if (lo>q*1.043+dot(slope,vec2(4.5))) continue;
        }
#endif
        float dist = sqrt(max(d2,1.0));
        float coverage = smoothstep(0.40,0.53,local.z/max(1.0,axis));
        float emit = clamp(local.z/dist,0.0,1.0);
        float receive = clamp(facing/dist,0.0,1.0);
        float weight = coverage * light.color_age.w * (1.0-smoothstep(1.4,3.8,dist*u.inv_fade));
        float area = extent*extent;
        bool display = light.center_size.w<0.0;
        float irradiance = emit*receive*area/(area+0.74*d2);
        // Return the broad part of the incident light as diffuse fill on
        // dry paint, without sharpening the image of the source.
        irradiance*=display ? .24 : .58;
        // Bound both reflection lobes before the constrained projection.
        // A grazing mirror ray can still resolve a distant strip.
        float alongRay=max(0.,dot(delta,ray));
        vec3 closest=delta-ray*alongRay;
        float span=light.axis_u.w+light.axis_v.w;
        float skirt=extent*1.16+.26*max(facing,local.z);
        float outer=span+.50*extent+(.17-.07*coat)*dist;
        float tail=d2-max(local.z*local.z,facing*facing);
        float bright=profile.shape[i].z*weight;
        bool highlight=skin || liquid || (tail<3.5*skirt*skirt || dot(closest,closest)<outer*outer);
        if (!highlight && weight*irradiance<.00015) continue;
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
        if (highlight && coat > 0.0 && u.specular > 0.0) {
            float aligned = smoothstep(0.82,0.96,-dot(D,n));
            vec3 tangent = delta - n*facing;
            float reach = extent*1.16 + 0.26*mix(facing,local.z,aligned);
            float radial = mix(dot(tangent,tangent),dot(local.xy,local.xy),aligned)/(reach*reach);
            vec2 half_size = vec2(light.axis_u.w, light.axis_v.w);
            // A thin strip has less angular coverage than a square
            // panel. Spread its response across the roughness footprint.
            float strip = profile.shape[i].w;
            // Concentrate the mirror core on polished steel, preserving
            // the rough shoulder and the footprint of the actual lamp.
            float projected = alongRay;
            float spec = 0.0;
            vec2 face_uv=vec2(0);
            // Project the specular ray onto the actual rectangular light.
            // On a miss, solve for the closest point of the projected
            // rectangle instead of rounding both ends to the same radius.
            // The projected smoothstep below is zero behind the ray.
            if (projected > 0.0) {
                vec2 along = vec2(dot(ray,T),dot(ray,B));
                vec2 offset = clamp(local.xy+along*projected,-half_size,half_size);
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
                float linear = profile.shape[i].x;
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
            float slit=profile.shape[i].y;
            spec *= (1.0+0.44*focus)*(1.0-0.31*slit);
            if (smoothFilm>0. && spec>0.008 && slit<1.0 && fixtures.image[i].rect.z!=0.0)
                imprint=mix(imprint,panel_image(i,face_uv),smoothFilm*smoothstep(0.008,0.45,spec)*(1.0-slit));
            // Separate the image of the emitter from the much wider
            // diffuse footprint. Roughness broadens the image above.
            // Do not attenuate that integrated energy a second time.
            float falloff=1.-mix(nv,clamp(abs(dot(incoming,D)),0.,1.),aligned);
            float poolEnergy=footprint_lobe*(.16+.84*falloff*falloff);
            float lobe=footprint_lobe+.88*spec;
            float alignment=smoothstep(.018,.31,spec);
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
            response *= 1.0 + range_weight*smoothstep(0.05,0.42,spec);
        }
        if (weight*max(response,irradiance) < 0.00015) continue;
        // Keep the central 2x2 PCF even for dim spill. Bring in the outer
        // ring continuously, much earlier for visible mirror highlights.
        float ringWeight=smoothstep(.0022,.0038,bright*max(response*8.,irradiance));
        vec3 local_n = vec3(dot(T,n),dot(B,n),dot(D,n));
        float vis = visibility(i,local,local_n,2.0*vec2(light.axis_u.w,light.axis_v.w),ringWeight);
        vec3 lamp = light.color_age.rgb * (weight*vis);
        sum += lamp * response * imprint;
        direct += lamp * irradiance;
    }
#if defined(PANEL_STORE) && defined(PANEL_SPLIT)
    panel_surface=s;
    panel_sum=vec4(sum,0);
    panel_direct=vec4(direct,0);
#endif
    // Add diffuse energy in approximate linear light. Return only the
    // gain over the existing surface so overlapping lamps share one
    // shoulder. Preserve the black floor and clamp near-field peaks.
    vec3 pedestal = base + 0.040;
    vec3 fill = sqrt(pedestal*pedestal + .67*diffuse*direct) - pedestal;
    sum = valid*(sum + fill);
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
