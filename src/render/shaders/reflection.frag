#version 450
// Painted light fixtures often have no dynamic light node. Their
// positions come from the texture footprint on the original triangles.
#extension GL_GOOGLE_include_directive : require
#include "oled.glsl"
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
layout(set = 3, binding = 0, std140) uniform Lights {
    vec4 rect;
    vec4 cam;
    float inv_fade; float count; float metric_y; float eye_z;
    float shadow_near; float tan_half; float columns; float tile_size;
    float specular; float traced; vec2 reserved;
    Panel lamps[24];
} u;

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
float footprint(vec2 origin, vec2 st, vec2 tap, float depth, vec2 slope, vec2 atlas) {
    vec2 p = clamp(st + tap, vec2(0), vec2(u.tile_size - 1.001));
    vec2 base = floor(p);
    vec4 z = textureGather(panel_depth, (origin + base + 1.0) / atlas);
    vec4 plane = depth + dot(slope,base-st) + vec4(slope.y,slope.x+slope.y,slope.x,0);
    // The GTE raster and the immutable world use different subpixel
    // rounding. Bound the depth mismatch by a fraction of a tile
    // texel and a small world-space tolerance, even on a grazing deck.
    float eps = depth*(0.0025 + min(0.018,0.16*depth)) + 0.16*length(slope);
    vec4 test = smoothstep(vec4(-eps),vec4(eps),plane + eps - z);
    vec2 f = fract(p);
    return mix(mix(test.w,test.z,f.x),mix(test.x,test.y,f.x),f.y);
}

float visibility(int id, vec3 xyz, vec3 N, float size) {
    if (u.shadow_near <= 0.0 || xyz.z <= u.shadow_near) return 1.0;
    vec2 proj = xyz.xy / (xyz.z*u.tan_half);
    vec2 atlas = vec2(textureSize(panel_depth,0));
    vec2 origin = tile_origin(id);
    vec2 st = (proj*0.5+0.5)*u.tile_size-0.5;
    float q = u.shadow_near / xyz.z;
    vec2 slope = N.xy * (2.0*u.tan_half*u.shadow_near /
                           (u.tile_size*min(dot(N,xyz),-0.015*xyz.z)));
    float vis = footprint(origin,st,vec2(0),q,slope,atlas);
    // Penumbra grows with blocker separation, capped in atlas texels.
    vec2 tc = clamp(st,vec2(0),vec2(u.tile_size-1.001));
    vec4 depth = textureGather(panel_depth,(origin+floor(tc)+1.0)/atlas);
    vec2 f = fract(tc);
    // Measure separation from this receiver plane before averaging.
    // A tilted face in the same footprint must not become a blocker.
    vec4 plane = q + dot(slope,floor(tc)-st) + vec4(slope.y,slope.x+slope.y,slope.x,0);
    vec4 gap = max(depth-plane,vec4(0));
    float separation = mix(mix(gap.w,gap.z,f.x),mix(gap.x,gap.y,f.x),f.y);
    float radius = 0.76 + clamp(separation*size*u.tile_size/(u.shadow_near*12.0*u.tan_half),0.0,2.4);
    vec2 step0 = vec2(0.91,0.41)*radius;
    vec2 step1 = vec2(-step0.y, step0.x);
    vis += footprint(origin,st, step0,q,slope,atlas);
    vis += footprint(origin,st,-step0,q,slope,atlas);
    vis += footprint(origin,st, step1,q,slope,atlas);
    vis += footprint(origin,st,-step1,q,slope,atlas);
    return 0.2*vis;
}

// Approximate the path integral of a finite emitter's falloff along
// the visible camera segment. Test the closest part of that segment
// against the same shadow tile as the solid surface. No temporal jitter.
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
    float low = atan((lo-t)/width);
    float high = atan((hi-t)/width);
    float integral = (high-low) * extent/width;
    // Median of 1/(width^2 + (s-t)^2) avoids placing the shadow tap
    // inside the light itself when looking straight into a fixture.
    float sample_t = clamp(t+width*tan(0.5*(low+high)),lo,hi);
    vec3 delta = view*sample_t-to_light;
    float h = dot(delta,D);
    float front = smoothstep(0.0,0.42,h/width);
    if (front < 0.001) return 0.0;
    float visible = 1.0;
    if (u.shadow_near>0 && h>u.shadow_near) {
        // Outside a shadow tile visibility is unknown. Fade the shaft
        // out instead of restoring full intensity through the wall.
        vec2 p = vec2(dot(delta,T),dot(delta,B))/(u.tan_half*h);
        float rim = max(abs(p.x),abs(p.y));
        if (rim>=1.0) return 0.0;
        vec2 origin = tile_origin(id);
        vec2 st = (p*0.5+0.5)*u.tile_size-0.5;
        float lit = footprint(origin,st,vec2(0),u.shadow_near/h,vec2(0),vec2(textureSize(panel_depth,0)));
        visible = lit*(1.0-smoothstep(0.80,1.0,rim));
    }
    return front*visible*integral*(1.0-smoothstep(4.0,36.0,d2/a));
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
    float coat = smoothstep(0.255,0.64,finish);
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
    vec3 ray = reflect(incoming,n);
    nv = clamp(-dot(incoming,n),0.0,1.0);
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
        air += light.color_age.rgb * (light.color_age.w * scattering(light,i,incoming,path,vec3(0,0,u.eye_z)));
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
        float irradiance = emit*receive*area/(area+0.74*d2);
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
            // Project the specular ray onto the actual rectangular light.
            // On a miss, solve for the closest point of the projected
            // rectangle instead of rounding both ends to the same radius.
            // The projected smoothstep below is zero behind the ray.
            if (projected > 0.0) {
                vec2 along = vec2(dot(ray,T),dot(ray,B));
                vec2 offset = clamp(local.xy+along*max(0.0,projected),-half_size,half_size);
                // Constrained least squares in the plane normal to the ray.
                for (int pass_i=0; pass_i<2; ++pass_i) {
                    float t = (projected + along.y*offset.y + along.x*local.x) / max(0.001,1.0-along.x*along.x);
                    offset.x = clamp(local.x+along.x*max(0.0,t),-half_size.x,half_size.x);
                    t = (projected + along.x*offset.x + along.y*local.y) / max(0.001,1.0-along.y*along.y);
                    offset.y = clamp(local.y+along.y*max(0.0,t),-half_size.y,half_size.y);
                }
                vec3 to_patch = delta + offset.x*T + offset.y*B;
                vec3 miss = to_patch - ray*max(0.0,dot(to_patch,ray));
                float width = extent*0.24 + dist*(mix(0.078,0.034,coat)+0.040*strip);
                width *= 1.0-0.39*focus;
                float q = dot(miss,miss)/(width*width);
                spec = smoothstep(0.0,extent*0.5,projected)/((1.0+q)*(1.0+q));
            }
            float pool = 1.0/((1.0+radial)*(1.0+radial));
            // Include the broad reflection under long fluorescent tubes.
            // On end-on views their narrow image alone loses most of the
            // energy to the housing. Keep the skirt local to the footprint.
            float footprint_lobe = (0.36 + (0.42 + 0.15*aligned)*strip*strip)*pool;
            spec *= 1.0+0.52*focus;
            float lobe = footprint_lobe + 0.88*spec;
            float falloff = 1.0-mix(nv,clamp(abs(dot(incoming,D)),0.0,1.0),aligned);
            float energy = footprint_lobe * (0.16 + 0.84*falloff*falloff) + 0.88*spec*fresnel;
            // Suppress long low-intensity tails on rough panels.
            float glossy = u.specular * energy * smoothstep(0.0,0.075,lobe) * coat *
                           (extent/(extent+0.055*dist)) * smoothstep(0.0,extent*0.65,facing) * sqrt(emit);
            // Concentrate the extra energy at the image of the lamp.
            // Leave the rough, weak skirt alone to keep unlit decking matte.
            response = glossy * LAB_REFLECTION * (2.04 + 1.72*smoothstep(0.04,0.38,lobe));
            // A small luminous strip has little diffuse footprint but can
            // remain visible at grazing angles well beyond the near field.
            response *= 1.0 + 0.42*smoothstep(0.70,2.4,range)*smoothstep(0.05,0.42,spec);
        }
        if (weight*max(response,irradiance) < 0.00015) continue;
        vec3 local_n = vec3(dot(T,n),dot(B,n),dot(D,n));
        float vis = visibility(i,local,local_n,extent);
        vec3 lamp = light.color_age.rgb * (weight*vis);
        sum += lamp * response;
        direct += lamp * irradiance;
    }
    // Add diffuse energy in approximate linear light. Return only the
    // gain over the existing surface so overlapping lamps share one
    // shoulder. Preserve the black floor and clamp near-field peaks.
    vec3 pedestal = base + 0.040;
    vec3 fill = sqrt(pedestal*pedestal + 1.10*diffuse*direct) - pedestal;
    sum = valid*(sum + fill) + (0.135 * LAB_SHAFTS)*air/(1.0+0.35*air);
    if (u.traced>0.0) sum+=valid*environment_light(z,coat,plane_slope);
    // Mark temporally resolved section samples for the final filter.
    o_col = vec4(sum / (1.0 + 2.2 * max(sum.r,max(sum.g,sum.b))), u.traced>1.5 ? -z : z);
}
