#version 450
#extension GL_GOOGLE_include_directive : require
// Stage 6 — Modern Per-Pixel Lighting, 2048x2048 Reverse-Z bilinear PCF Flashlight Shadows,
// Screen-Space Micro-Normal Bump, Energy-Conserving GGX/Fresnel Reflections & Fog.
#include "oled.glsl"
#include "display_color.glsl"
layout(location = 0) noperspective in vec4 v_col;
layout(location = 1) in vec2 v_uv;
layout(location = 2) flat in uvec4 v_info;
layout(location = 3) in vec4 v_view_pos;
layout(location = 4) in vec3 v_normal;
layout(location = 5) in vec4 v_shadow_coord;
layout(location = 6) in vec3 v_world_pos;
layout(location = 7) flat in vec4 v_lamp_eye;

layout(location = 0) out vec4 o_col;

layout(set = 2, binding = 0) uniform sampler2D vram;
layout(set = 2, binding = 1) uniform sampler2D decoded;
layout(set = 2, binding = 2) uniform sampler2D shadow_map;
layout(set = 2, binding = 3) uniform sampler2D room_map;
#ifdef TRACED_WORLD
layout(set = 2, binding = 4) uniform sampler2D material_map;
#define LIGHT_BINDING 5
#else
layout(set = 2, binding = 4) uniform sampler2D surface_map;
layout(set = 2, binding = 5) uniform sampler2D material_map;
#define LIGHT_BINDING 6
#endif

struct GpuLight {
    vec3 pos;
    float radius;
    vec3 color;
    float intensity;
    vec3 dir;
    float cos_inner;
    float cos_outer;
    uint flags;
    uint mask;
    uint shadow_slot;
};

layout(std430, set = 2, binding = LIGHT_BINDING) readonly buffer LightBuffer {
    GpuLight lights[64];
    uvec2 cells[];
} lb;

layout(std140, set = 3, binding = 0) uniform Stage6FragUni {
    float metric_y, eye_z, pad0;
    float scale;
    vec3 ambient_rgb;
    float specular_strength;
    vec3 fog_rgb;
    float fog_start;
    float fog_end;
    float shadow_near_ratio;
    float shadow_texel_size;
    uint light_count;
    uint flags;
    uint pass;
    uint cell_count;
    float lamp_tan_half;
    vec4 cube_axis[3];
    vec4 fluid; // time, signed camera depth (+ underwater), inverse scale, sheet Y
    vec4 fog_box, medium;
#ifndef TRACED_WORLD
    vec4 lamps[20]; // five PanelLight rectangles, count in fluid.w
#endif
} u;

#include "common.glsl"
#include "world_texel.glsl"

const uint LIGHT_ACTIVE      = 1u;
const uint LIGHT_RECESS     = 32u;
const uint LIGHT_MUZZLE      = 64u;
const uint LIGHT_EFFECT      = 16u;
const uint LIGHT_SEGMENT     = 8u;
const uint LIGHT_CAST_SHADOW = 4u;

const uint F_ENABLE_LIGHTING = 1u;
const uint F_ENABLE_SHADOWS  = 2u;
const uint F_ENABLE_SPECULAR = 4u;
const uint F_ENABLE_FOG      = 8u;
const uint F_CONTRAST = 64u;
const uint F_WATER_PLANE = 1024u; // read u.flags even on specialized traced pipelines
const uint F_WATER_TINT = 2048u;
const uint F_SHAFTS = 4096u;
const uint F_SHAFTS_HIGH = 8192u;
const uint F_MATERIALS = 16384u;
const uint F_REFLECTIONS = 128u;
const uint F_ENABLE_BOUNCE = 32u;
const uint F_DITHER_PS1      = 16u;

// Only traced world batches have the direct visibility textures bound.
// Constant flags keep the atlas filters out of the hot fragment loop.
#if defined(TRACED_WORLD) && defined(TRACED_REFLECTIONS)
// Vulkan binds this variant only with both reflection switches enabled.
// Fold the two uniform branches inside the light loop, including the
// extended glossy radius. All material, fog and liquid tests stay live.
#define LIGHT_FLAGS (F_ENABLE_LIGHTING | F_ENABLE_FOG | F_CONTRAST | 256u | F_ENABLE_SPECULAR | F_REFLECTIONS)
#elif defined(TRACED_WORLD)
#define LIGHT_FLAGS (F_ENABLE_LIGHTING | F_ENABLE_FOG | F_CONTRAST | 256u | (u.flags & (F_ENABLE_SPECULAR | F_REFLECTIONS)))
#else
#define LIGHT_FLAGS u.flags
#endif
const float PI = 3.14159265;

// The guest writes one light set per BSP leaf. Test only once per
// fragment, after the first in-range room light. Cut planes are signed.
uint room_light_set(vec3 p) {
    uint index = 0u;
    for (int step_index = 0; step_index < 48; ++step_index) {
        if (index >= u.cell_count) break;
        uvec2 cell = lb.cells[index];
        uint axis = cell.x & 65535u;
        if (axis == 3u) return cell.y;
        float cut = float(int(cell.x) >> 16);
        index = p[axis] < cut ? cell.y & 65535u : cell.y >> 16;
    }
    return 0u;
}

float jinc(float radius2) {
    float z = -2.4674011 * radius2;
    float sum = 1.0;
    for (int k = 10; k > 0; --k)
        sum = 1.0 + sum * z / float(k * (k + 1));
    return sum;
}

vec4 jinc2(vec2 pos, ivec2 size) {
    vec4 sum = vec4(0.0);
    float weights = 0.0;
    ivec2 start = ivec2(floor(pos - 0.5)) - 1;
    for (int j = 0; j < 4; ++j) for (int i = 0; i < 4; ++i) {
        ivec2 p = start + ivec2(i, j);
        vec2 d = vec2(p) + 0.5 - pos;
        float r2 = min(dot(d, d), 4.0);
        float weight = jinc(r2) * (1.0 - 0.25 * r2);
        sum += texelFetch(decoded, clamp(p, ivec2(0), size - 1), 0) * weight;
        weights += weight;
    }
    return clamp(sum / max(0.001, weights), 0.0, 1.0);
}

#include "lamp_filter.glsl"

// Integrate an optically thin medium over the visible part of the ray.
// Interpolate in homogeneous light space, before the perspective divide.
// Use the same light depth as the receiver, so a grille can cut the beam.
float beam_air(vec4 end, float path) {
    if (path < 0.008) return 0.0;
    float sum = 0.0;
    bool high=(u.flags&F_SHAFTS_HIGH)!=0u;
    int taps=high ? 5 : 3;
    float stepLen=high ? .2 : 1./3.;
    for (int i=0; i<taps; ++i) {
        vec4 sc = mix(v_lamp_eye, end, (float(i)+0.5)*stepLen);
        if (sc.w <= 0.0) continue;
        vec3 p = sc.xyz/sc.w;
        float falloff = 1.0 - smoothstep(0.01,0.42,dot(p.xy,p.xy));
        if (falloff <= 0.0 || p.z <= 0.0 || p.z >= 1.0) continue;
        vec2 uv = vec2(0.5) + p.xy * vec2(0.5,-0.5);
        if ((LIGHT_FLAGS & F_ENABLE_SHADOWS) != 0u) {
            float depth = textureLod(shadow_map,uv,0.0).r;
            falloff *= 1.0 - smoothstep(0.0,0.035,(depth-p.z)/(p.z+u.shadow_near_ratio));
        }
        sum += falloff;
    }
    return sum * stepLen * (1.0-exp2(-6.0*path));
}

#ifndef TRACED_WORLD
// Sample a small reflective shadow map around the receiver. Reconstruct
// both positions in lamp space from reverse Z, with the receiver depth
// as unit length. The donor normal is octahedrally packed into 2x8 bits.
vec3 indirect_sample(vec2 uv, vec2 offset, float q, vec3 ray, vec3 Ng,
                     vec3 right, vec3 down) {
    vec2 sample_uv = uv + offset;
    ivec2 pixel = ivec2(sample_uv / u.shadow_texel_size);
    float depth = texelFetch(shadow_map, pixel, 0).r;
    vec4 packed_data = texelFetch(surface_map, pixel, 0);
    float z = q / (depth + u.shadow_near_ratio);
    vec3 other = z * (ray + 2.0 * u.lamp_tan_half * (right * offset.x + down * offset.y));
    vec3 delta = other - ray;
    float d2 = max(dot(delta, delta), 1e-6);
    vec3 dir = delta * inversesqrt(d2);
    vec2 p = packed_data.zw * 2.0 - 1.0;
    vec3 normal = vec3(p, 1.0 - abs(p.x) - abs(p.y));
    normal.xy -= clamp(-normal.z, 0.0, 1.0) * mix(vec2(-1), vec2(1), greaterThanEqual(p,vec2(0)));
    normal = normalize(normal);
    if (dot(normal, other) > 0.0) normal = -normal;
    float incidence = max(0.0, -dot(normal, normalize(other)));
    float transfer = max(0.0, dot(Ng, dir)) * max(0.0, -dot(normal, dir));
    // Reject distant discontinuities, back sides and coplanar samples.
    float falloff = 1.0 - smoothstep(0.0025, 0.0144, d2);
    uvec2 bytes = uvec2(round(packed_data.xy * 255.0));
    uint rgb = bytes.x + (bytes.y << 8);
    vec3 diffuse = vec3((uvec3(rgb) >> uvec3(11,5,0)) & uvec3(31,63,31)) / vec3(31,63,31);
    return diffuse * (transfer * incidence * falloff);
}

vec3 local_bounce(vec4 sc, vec3 normal, vec3 ray, vec3 axis) {
    vec3 proj = sc.xyz / sc.w;
    vec2 uv = vec2(0.5 + proj.x * 0.5, 0.5 - proj.y * 0.5);
    if (any(greaterThan(abs(uv - 0.5), vec2(0.46)))) return vec3(0);
    vec3 right = normalize(vec3(axis.z,0,-axis.x));
    vec3 down = cross(axis, right);
    float q = proj.z + u.shadow_near_ratio;
    vec3 sum = vec3(0);
    const vec2 taps[4] = vec2[4](vec2(0.024,0.009),vec2(-0.009,0.024),
                                 vec2(-0.024,-0.009),vec2(0.009,-0.024));
    for (int i = 0; i < 4; ++i)
        sum += indirect_sample(uv, taps[i], q, ray / sc.w, normal, right, down);
    return sum * ((LIGHT_FLAGS & F_CONTRAST) != 0u ? 0.22 : 0.125);
}

#endif

// Six 90 degree views in +X,-X,+Y,-Y,+Z,-Z order. The vertical
// faces use +X for "up", matching stage6_build_spot_matrix.
// The camera-space pass packs 22 exact visibility bits per fp32 channel.
// Gather only when this receiver actually needs a light, and reject
// neighbouring depth layers before filtering its emitter visibility.
// Interpolate only between points sharing both a normal and a plane.
// The unperturbed face owns the shadow, not the texture bump normal.
vec2 traced_soft(vec2 uv, vec3 pos, vec3 normal, vec2 dz, out uint rejectMask) {
    rejectMask=0u;
    vec4 r=textureLod(shadow_map,uv,0.0);
    if (r.z==0.0)
        return mix(r.xy,vec2(1),smoothstep(0.025,0.10,abs(r.w-pos.z)/max(1.0,pos.z)));
    ivec2 size=textureSize(shadow_map,0);
    vec2 st=uv*vec2(size)-0.5;
    ivec2 base=ivec2(floor(st));
    vec2 f=fract(st);
    vec2 sum=vec2(0);
    float total=0.0;
    for(int k=0;k<4;k++) {
        ivec2 tap=ivec2(k&1,k>>1);
        vec4 v=texelFetch(shadow_map,clamp(base+tap,ivec2(0),size-1),0);
        vec2 d=mix(1.0-f,f,vec2(tap));
        float err=abs(v.w*(1.0-dot(dz,vec2(tap)-f))-pos.z)/max(pos.z,1.0);
        float w=d.x*d.y*(1.0-smoothstep(0.005,0.035,err));
        if(v.z>0.0) {
            uint code=uint(v.z)-1u;
            vec3 n=vec3(code&7u,(code>>3u)&7u,code>>6u)-3.0;
            float same=smoothstep(0.73,0.95,dot(normal,normalize(n)));
            // Reuse this test for every point and line source. The
            // packed light mask and soft shadow use the same grid.
            if(same<0.5) rejectMask|=1u<<k;
            w*=same;
        }
        total+=w;
        sum+=w*v.xy;
    }
    // A subpixel sliver may fall between all four centres of the
    // visibility grid. Look one cell farther along each screen axis,
    // but accept only taps on this receiver with compatible slopes.
    if (total<0.15) {
        ivec2 at=ivec2(floor(st+0.5));
        ivec2 step_dir=ivec2(mix(vec2(-1),vec2(1),greaterThanEqual(f,vec2(0.5))));
        float extra=1.0-smoothstep(0.0,0.15,total);
        for (int k=0;k<4;k++) {
            ivec2 offset=k<2 ? ivec2(step_dir.x,k) : ivec2(k-2,step_dir.y);
            ivec2 q=k<2 ? ivec2(at.x,base.y)+offset : ivec2(base.x,at.y)+offset;
            q=clamp(q,ivec2(0),size-1);
            vec4 v=texelFetch(shadow_map,q,0);
            float err=abs(v.w*(1.0-dot(dz,vec2(q)-st))-pos.z)/max(pos.z,1.0);
            float w=extra*(1.0-smoothstep(0.004,0.020,err));
            w*=k==0 ? 1.0-f.y : k==1 ? f.y : k==2 ? 1.0-f.x : f.x;
            if(v.z>0.0) {
                uint code=uint(v.z)-1u;
                vec3 n=vec3(code&7u,(code>>3u)&7u,code>>6u)-3.0;
                w*=smoothstep(0.82,0.98,dot(normal,normalize(n)));
            }
            total+=w;
            sum+=w*v.xy;
        }
    }
    return total>0.001 ? sum/total : vec2(1);
}

// Source bits share four plane-tested samples. Lights in one group
// only need a different bit position, never another texture gather.
struct VisibilityGroup {
    uvec4 masks;
    vec4 weights;
    float sum;
};
VisibilityGroup gather_group(vec2 uv, float depth, vec2 dz, uint rejectMask, uint group) {
    vec2 grid=vec2(textureSize(room_map,0));
    vec2 st=uv*grid-0.5;
    ivec2 base=ivec2(floor(st));
    vec2 f=fract(st);
    VisibilityGroup g;
    g.sum=0.0;
    for(int k=0;k<4;k++) {
        ivec2 tap=ivec2(k&1,k>>1);
        vec4 v=texelFetch(room_map,clamp(base+tap,ivec2(0),ivec2(grid)-1),0);
        vec2 d=mix(1.0-f,f,vec2(tap));
        float err=abs(v.w*(1.0-dot(dz,vec2(tap)-f))-depth)/max(depth,1.0);
        float w=((rejectMask>>k)&1u)!=0u ? 0.0 : d.x*d.y*(1.0-smoothstep(0.004,0.026,err));
        g.masks[k]=uint(v[group]);
        g.weights[k]=w;
        g.sum+=w;
    }
    return g;
}

float source_visibility(VisibilityGroup g, uint id) {
    vec4 bits=vec4((g.masks>>(id%22u))&1u);
    return 1.0-dot(g.weights,bits)/max(g.sum,0.001);
}

float room_visibility(vec3 ray, vec3 N, float radius, uint slot, float spread) {
    mat3 basis = transpose(mat3(u.cube_axis[0].xyz, u.cube_axis[1].xyz, u.cube_axis[2].xyz));
    ray = basis * ray;
    // Inverse transpose of the scaled rotation in the room pass.
    if ((LIGHT_FLAGS & F_CONTRAST) != 0u) N.y /= max(0.25, u.metric_y*u.metric_y);
    N = normalize(basis * N);
    vec3 a = abs(ray);
    int k = a.x >= a.y && a.x >= a.z ? 0 : (a.y >= a.z ? 1 : 2);
    float z = a[k];
    if (z <= radius / 512.0) return 1.0;
    float s = sign(ray[k]);
    int face = 2 * k + (s < 0.0 ? 1 : 0);
    vec3 right = k == 2 ? vec3(s,0,0) : vec3(0,0,-s);
    vec3 down = k == 1 ? vec3(-1,0,0) : vec3(0,1,0);
    vec2 uv = 0.5 + 0.5 * vec2(dot(right, ray), dot(down, ray)) / z;
    vec2 atlas = vec2(textureSize(room_map, 0));
    float size = atlas.x / 3.0;
    vec2 origin = vec2(face % 3, face / 3 + 2 * (int(slot) - 1)) * size;
    vec2 st = uv * size - 0.5;
    float q = radius / (511.0 * z);
    vec2 slope = vec2(dot(N, right), dot(N, down)) *
                 (2.0 * q * z / (size * min(dot(N, ray), -0.01 * z)));
    float receiver = q - 1.0 / 511.0 + 0.00009 * q + 0.04 * length(slope);
    // Keep every footprint inside its tile, including the last texel.
    vec2 tc = clamp(st, vec2(0), vec2(size - 1.001));
    vec4 depths = textureGather(room_map, (origin + floor(tc) + 1.0) / atlas);
    vec4 gap = blockers(depths, st, tc - st, receiver, slope);
    float visibility = filtered_visibility(gap, tc);
    if ((LIGHT_FLAGS & F_CONTRAST) == 0u) return visibility;
    // Keep room-light filtering in the same cubemap face.
    for (int i=0; i<4; ++i) {
        vec2 off = vec2((i&1)!=0 ? spread : -spread, (i&2)!=0 ? spread : -spread);
        vec2 p = clamp(st + off,vec2(0.0),vec2(size-1.001));
        vec4 z4 = textureGather(room_map,(origin + floor(p) + 1.0)/atlas);
        visibility += filtered_visibility(blockers(z4,st,p-st,receiver,slope),p);
    }
    return visibility * 0.2;
}

#include "surface_brdf.glsl"
#define WAKE_LIST u.lamps
#include "water.glsl"
#include "skin.glsl"

// A contact line pins a film to the skin until a drop is heavy enough
// to slide. Use local texels so a turning limb carries its own anchors.
// xy = interface gradient, z = thickness, w = filtered footprint.
vec4 rivulet(vec2 uv, vec2 downhill, float pixel, float time, out float thread) {
    vec2 cell=floor(uv);
    vec3 r=fract(cell.xyx*vec3(.1031,.11369,.13787));
    r+=dot(r,r.yzx+19.19);
    r=fract((r.xxy+r.yzz)*r.zyx);
    vec2 q=fract(uv)-.5;
    // An integer number of cycles per 4096 s clock wrap. Each cell's
    // phase resets only when the liquid has thinned to zero.
    float cycle=fract(time*(floor(481.+381.*r.x)/4096.)+r.y);
    float mass=smoothstep(0.,.26,cycle)*(1.-smoothstep(.76,1.,cycle));
    float g2=dot(downhill,downhill);
    float mobility=smoothstep(.02,.72,g2)*(.53+.47*r.z);
    vec2 axis=downhill*inversesqrt(max(g2,1.e-5));
    vec2 side=vec2(-axis.y,axis.x);
    vec2 dp=q-(r.xy-.5)*.30+.257*mobility*axis;
    float along=dot(dp,axis);
    float travel=mobility*(.014*cycle+.508*smoothstep(.095,.84,cycle));
    float radius=(.039+.037*r.z*r.z)*(.55+.45*mass);
    // Drain across a few channels. Sparse flat cells stay smooth,
    // especially on the crown where repeated lenses read as sweat.
    float feed=smoothstep(.31,.82,r.x)*smoothstep(.02,.43,mobility);
    float fade=feed*mass*(1.-smoothstep(.48,1.68,pixel/radius));
    // Bend the tail along the same path as its tip. Stop it at the
    // point of deposition. On level patches the drop stays round.
    float bow=(r.x-.5)*along*(.33-along)*2.9*mobility;
    float across=dot(dp,side)-bow;
    float lag=travel-along;
    float stretch=mobility*smoothstep(.0,.27,cycle);
    float neck=stretch*smoothstep(0.,1.9*radius,lag);
    vec2 u=dp-travel*axis-side*bow;
    u-=axis*(dot(u,axis)*stretch*(.52+.15*neck));
    u+=side*(dot(u,side)*neck*1.18);
    vec2 h=u/radius;
    float rr=dot(h,h);
    float aa=clamp(pixel/radius,.07,1.1);
    float cap=1.-smoothstep(.75-.52*aa,1.+aa,rr);
    float width=radius*(.34+.26*smoothstep(0.,.38,along));
    // A viscous neck narrows towards the old contact line and has a
    // slight bulge where the tip pulled away.
    width*=1.+.32*(1.-smoothstep(0.,.082,abs(lag-.11)));
    float w=max(width,.68*pixel);
    float trail=stretch*smoothstep(-.01,.055,along)*smoothstep(0.,radius,lag)
               *min(1.,width/w)*(1.-smoothstep(.24,1.1,abs(across)/w));
    vec2 slope=-h*(.26+.19*min(rr,1.))*cap;
    slope-=side*(.45*across/w*(1.-cap)*trail);
    float guard=1.-smoothstep(.42,.5,max(abs(q.x),abs(q.y)));
    thread=trail*(1.-cap)*fade*guard;
    float film=max(cap,.89*trail);
    return vec4(slope,max(cap*(1.-.65*min(1.,rr)),.33*trail),film)*(fade*guard);
}

// The original head is rigid. A pair of thin, bowed bridges lives
// inside the painted tooth gap. Vary tension with the pose of the
// enamel relative to gravity. No screen mask or detached geometry.
float saliva(vec2 jaw, float pitch, float gape, float pixel) {
    float t=clamp((jaw.y-54.)/(2.5+2.*gape),0.,1.);
    float bow=t*(1.-t);
    float gap=smoothstep(0.,.075,bow);
    float width=.108-.048*gape+.39*(.25-bow);
    vec2 d=abs(jaw.x-vec2(4.4,10.7)-t*vec2(.68,-.47)-bow*vec2(2.2,-1.6)*pitch);
    float aa=max(.03,.57*pixel);
    vec2 strand=1.-smoothstep(vec2(width-aa),vec2(width+aa),d);
    return smoothstep(.14,.72,gape)*gap*max(strand.x,.73*strand.y)*min(1.,width/aa)*(1.-smoothstep(.42,1.12,pixel));
}

#ifndef TRACED_WORLD
// Finite rectangle against a rough reflection cone. Select the point
// nearest the mirror ray and integrate the footprint with a GGX tail.
// In particular, distant strips contribute less than nearby broad lamps.
vec3 gun_return(vec3 pos, vec3 n, vec3 eye, float roughness, float f0, inout vec3 diffuse) {
    vec3 ray=reflect(-eye,n);
    float fresnel=f0+(1.-f0)*pow(1.-clamp(dot(n,eye),0.,1.),5.);
    float spread=roughness*roughness;
    vec3 sum=vec3(0);
    for (int i=0;i<int(u.fluid.w);i++) {
        vec3 delta=u.lamps[4*i].xyz-pos;
        vec4 color=u.lamps[4*i+1], a=u.lamps[4*i+2], b=u.lamps[4*i+3];
        float range=max(1.,dot(delta,delta));
        float emit=-dot(cross(a.xyz,b.xyz),delta)*inversesqrt(range);
        float cosine=dot(n,delta)*inversesqrt(range);
        if (emit<=0. || cosine<=0.) continue;
        // Projected solid angle of a Lambertian rectangle. The game
        // paints the emitter in display RGB. Keep this fill in the
        // diffuse lighting term so dark paint still absorbs the light.
        float area=a.w*b.w*emit;
        float solid=area/(range+.98*area);
        diffuse+=color.rgb*(color.w*solid*cosine*2.35);
        vec3 offset=ray*max(0.,dot(ray,delta))-delta;
        vec3 h=delta+a.xyz*clamp(dot(offset,a.xyz),-a.w,a.w)
                    +b.xyz*clamp(dot(offset,b.xyz),-b.w,b.w);
        float t=dot(ray,h);
        if (t<=0. || dot(n,h)<=0.) continue;
        vec3 miss=h-t*ray;
        float w2=max(1.,spread*spread*range);
        // A thin strip may be shorter than the specular footprint in
        // only one dimension. Filter each half-extent independently.
        float blur=sqrt(w2);
        float coverage=min(1.,area/(max(a.w,blur)*max(b.w,blur)));
        float lobe=w2/(w2+dot(miss,miss));
        float facing=smoothstep(0.,.145,cosine);
        sum+=color.rgb*(color.w*coverage*lobe*lobe*facing);
    }
    return sum*(fresnel*LAB_REFLECTION*2.85);
}
#endif

void main() {
#ifndef TRACED_WORLD
    // Thin filaments and droplets share the premultiplied liquid pass.
    // The sampled skin illumination keeps the glints out of unlit black.
    if (v_info.x==1024u && (v_info.y==0x4450u || v_info.y==0x534cu)) {
        bool bead=v_info.y==0x4450u;
        float r=bead ? length(v_uv) : abs(v_uv.x);
        float rim=.56*smoothstep(.48,.86,r);
        float spec=bead ? length((v_uv+vec2(.32,.39))*vec2(.88,1.28)) : abs(v_uv.x+.25);
        float glint=1.-smoothstep(.04,bead?.40:.54,spec);
        float a=(1.-smoothstep(.63,1.,r))*v_col.a*(.39+.28*rim+.33*glint);
        o_col=vec4(v_col.rgb*vec3(.96,1.03,1.06)*(.44+.78*rim+1.84*glint)*a,a);
        return;
    }
    // Synthetic spray uses a dedicated marker, never a guest texel.
    if (v_info.x==1024u && v_info.y==0x5754u) {
        float r=dot(v_uv,v_uv);
        float a=(1.-smoothstep(.16,1.,r))*v_col.a;
        float shine=1.-smoothstep(.03,.36,dot(v_uv+vec2(.24,.37),v_uv+vec2(.24,.37)));
        o_col=vec4((v_col.rgb+shine*.28)*a,a);
        return;
    }
#endif
    uint pflags = v_info.x >> 16;
    bool textured = (pflags & 1u) != 0u;
    bool raw      = (pflags & 2u) != 0u;
    bool semi     = (pflags & 4u) != 0u;
    bool setmask  = (pflags & 8u) != 0u;

    bool contrast = (LIGHT_FLAGS & F_CONTRAST) != 0u;
    bool trim = (pflags & 1024u) != 0u;
    bool marking = trim || (pflags & 2048u) != 0u;
    bool mapped = contrast && (pflags & 512u) != 0u;
    vec4 material = vec4(128.0/255.0,128.0/255.0,0.0,1.0);
    vec3 dpdx = dFdx(v_view_pos.xyz), dpdy = dFdy(v_view_pos.xyz);
    vec2 duvdx = dFdx(v_uv), duvdy = dFdy(v_uv);
    if ((pflags & 16u) != 0u && texelFetch(vram, ivec2(gl_FragCoord.xy), 0).a > 0.5)
        discard;

    // The guest has no jaw bone. Separate the two painted rows by
    // at most one texel as the posed muzzle lifts. The warp goes to
    // zero inside the face patch, never sampling an adjacent UV island.
    vec2 sampleUV=v_uv, jaw=vec2(0.);
    float gape=0.;
    int zone=contrast && (v_info.x&TISSUE_MASK)==RIDGED_SHELL ? int(v_view_pos.w+.5) : 1;
    if (zone==6 || zone==7) {
        vec2 local=mod(v_uv,64.);
        jaw=zone==6 ? vec2(local.y-36.,local.x) : vec2(local.x,local.y-1.);
        vec3 fn=cross(dpdx,dpdy);
        if (dot(fn,v_view_pos.xyz)>0.) fn=-fn;
        vec3 scale=vec3(1.,1./max(.5,u.metric_y),1.);
        fn*=scale;
        float lift=dot(fn,u.cube_axis[1].xyz*scale)*inversesqrt(max(1e-14,dot(fn,fn)));
        gape=smoothstep(-.88,.27,lift);
        float inside=smoothstep(.0,2.,min(jaw.x,15.-jaw.x));
        float shift=inside*smoothstep(54.,56.8,jaw.y)*(1.-smoothstep(58.,61.9,jaw.y))*(1.-2.*gape);
        sampleUV+=zone==6 ? vec2(shift,0.) : vec2(0.,shift);
    }
    vec3 albedo = vec3(1.0);
    float mask = setmask ? 1.0 : 0.0;
    if (textured) {
        vec3 t;
        bool stp;
        if ((pflags & 128u) != 0u) {
            vec4 bounds = vec4((v_info.wwww >> uvec4(0u, 8u, 16u, 24u)) & 255u);
            vec2 extent = bounds.zw - bounds.xy + 1.0;
            vec2 uv = (sampleUV - bounds.xy) / extent;
            ivec2 size = textureSize(decoded, 0);
            ivec2 center = clamp(ivec2(floor(uv * vec2(size))), ivec2(0), size - 1);
            // Constant nearest class only. Keep the filtered alpha for RGB.
            float code = (v_info.x & 0x6000u) != 0u
                ? ((v_info.x & 0x4000u) != 0u ? 1.0 : 0.5)
                : texelFetch(decoded, center, 0).a;
            vec4 colour = texture(decoded, uv);
            if (mapped)
                material = textureGrad(material_map, uv, duvdx / extent, duvdy / extent);
            if ((pflags & 256u) != 0u && max(length(dFdx(v_uv)), length(dFdy(v_uv))) <= 1.0)
                colour = jinc2(uv * vec2(size), size);
            if (code < 0.25) discard;
            stp = code > 0.75;
            t = clamp(colour.rgb / max(colour.a, 0.001), 0.0, 1.0);
        } else {
            uint texel = world_texel(vram, sampleUV, v_info, u.scale);
            if (texel == 0u)
                discard;
            stp = (texel & 0x8000u) != 0u;
            t = vec3(float(texel & 31u), float((texel >> 5) & 31u), float((texel >> 10) & 31u)) / 31.0;
        }
        if (semi && u.pass == 1u && stp) discard;
        if (semi && u.pass == 2u && !stp) discard;
        albedo = t;
        mask = (stp || setmask) ? 1.0 : 0.0;
    }

    vec3 baked = !textured ? v_col.rgb : (raw ? vec3(1.0) : v_col.rgb * (255.0 / 128.0));
    vec3 rgb = albedo * baked;
#ifndef TRACED_WORLD
    if ((v_info.x&1024u)!=0u && u.pass==2u) {
        o_col=pool_surface(baked);
        return;
    }
#endif
    uint tissue=v_info.x&TISSUE_MASK;
    bool organic=contrast && tissue!=0u;

    if (!raw && v_view_pos.w > 0.5 && (LIGHT_FLAGS & F_ENABLE_LIGHTING) != 0u) {
        vec3 pos = v_view_pos.xyz;
        float cam_dist = length(pos);
        vec3 V = -pos / max(cam_dist, 1e-5);

        // Geometric face normal facing camera
        vec3 face = cross(dpdx, dpdy);
        vec3 n = !organic && length(v_normal) > 0.001 ? v_normal : face;
        vec3 Ng = n / max(length(n), 1e-6);
        if (dot(Ng, V) < 0.0)
            Ng = -Ng;

        // These are color textures, not metallic maps. Default to coated
        // diffuse surfaces. Only a modest variation in roughness is inferred
        // from the palette. Nothing gets a tinted mirror response from gray.
        const vec3 luma_weights = vec3(0.299, 0.587, 0.114);
        float luma = dot(albedo, luma_weights);
        float chroma = max(albedo.r, max(albedo.g, albedo.b)) -
                       min(albedo.r, min(albedo.g, albedo.b));
        float neutral = 1.0 - smoothstep(0.035, 0.22, chroma);
        float middle = smoothstep(0.06, 0.30, luma) * (1.0 - smoothstep(0.65, 0.93, luma));
        float finish = textured ? neutral * middle : 0.0;
        bool weapon = (LIGHT_FLAGS & F_ENABLE_FOG) == 0u;
        float roughness = mix(0.78, weapon ? 0.53 : 0.56, finish);
        float F0 = mix(0.029, 0.042, finish);

        // High-contrast texel edges (stencils, grilles) must not act as
        // polished bevels. Gradually widen the lobe as detail gets smaller.
        float edge = smoothstep(0.065, 0.33, fwidth(luma));
        float distant = smoothstep(1250.0, 6000.0, cam_dist);
        float bump = (textured ? 0.18 : 0.0) * (1.0 - distant) * (1.0 - 0.85 * edge);
        vec3 N;
        float cavity = 1.0;
        if (mapped) {
            vec2 slope = (material.rg * 255.0 - 128.0) / 128.0;
            float strength = (weapon ? 0.56 : 0.86) * (1.0 - 0.46 * distant);
            N = mapped_normal(Ng, slope * strength, dpdx, dpdy, duvdx, duvdy);
            finish = mix(finish, material.b, 0.62);
            roughness = mix(0.76, weapon ? 0.50 : 0.445, finish);
            cavity = material.a;
        } else {
            N = perturb_micro_normal(Ng, pos, luma, contrast ? 0.0 : bump);
        }
        roughness = min(0.90, roughness + 0.10 * edge + 0.075 * distant);

        // The original atlas has no metal IDs. Estimate exposed steel
        // from neutral midtones and the material cache. Keep dark grips,
        // skin and coloured paint rough, including at texture boundaries.
        bool gun=(u.flags&F_MATERIALS)!=0u && contrast && weapon && textured && !semi && !organic;
        if (gun) {
            float steel=neutral*smoothstep(.068,.32,luma)*(1.-smoothstep(.69,.96,luma));
            finish=steel*(.76+.24*finish);
            roughness=mix(.73,.29,finish)+.083*edge;
            F0=mix(.029,.088,finish);
#ifndef TRACED_WORLD
            // Only the shell of a physical crease can catch this light.
            // Zero channels are flat triangles or unpaired silhouettes.
            // Use distance derivatives to roll the normal on both faces.
            vec3 dx=dFdx(v_world_pos),dy=dFdy(v_world_pos);
            vec3 aa=min(vec3(1.4),.5*(abs(dx)+abs(dy)));
            vec3 k=step(vec3(.00001),v_world_pos)*
                (1.-smoothstep(-aa,vec3(1.)+aa,v_world_pos))/(1.+aa);
            if (dot(k,k)>0.) {
                vec3 tangent=cross(dpdy,Ng)*dot(dx,k)+cross(Ng,dpdx)*dot(dy,k);
                float roll=.66*min(1.,length(k));
                tangent*=sign(dot(face,Ng))*inversesqrt(max(dot(tangent,tangent),1e-9));
                N=normalize(N-roll*tangent);
                roughness=max(.27,roughness-.15*roll);
            }
#endif
        }
        // Dielectric fluid over the moving skin. Keep the plane normal
        // for shadow rejection, soften the coating across mesh seams.
        float coatWet=0.;
        float fluidGloss=1.;
        vec3 metric=vec3(1.,max(.5,u.metric_y),1.);
        vec3 filmN=Ng, cuticle=Ng;
        float strand=0.;
        float beadEdge=0., wetTrail=0.;
        float footprint=0.;
        if (organic) {
            vec3 smoothN=v_normal*inversesqrt(max(dot(v_normal,v_normal),1e-6));
            if (dot(smoothN,smoothN)<.5) smoothN=Ng;
            // An authored corner can turn away before the triangle is
            // culled. Approach the tangent continuously instead of
            // flipping the reflection to the opposite side of the limb.
            float facing=dot(smoothN,V);
            smoothN+=V*max(.012-facing,0.);
            smoothN=normalize(smoothN+Ng*(1.-smoothstep(.001,.009,dot(smoothN,smoothN))));
            float ridge=smoothstep(.012,.18,luma);
            float crest=smoothstep(.065,.39,luma);
            fluidGloss=skin_gloss(tissue,crest)*shell_gloss(float(zone));
            bool softTissue=tissue==PALE_TISSUE || tissue==SOFT_TISSUE || tissue==SOFT_LARVAL;
            // Compact folds on the larva, wide channels across the crown.
            // Scale the derivatives too so distant droplets stay filtered.
            float detail=tissue==FLEXIBLE_SHELL ? .72 : tissue==SOFT_LARVAL ? .80 :
                         tissue==MEMBRANE ? 1.24 : tissue==HEAVY_SHELL ? .82 : 1.;
            vec2 atlas=v_uv*detail;
            footprint=min(.16,length(fwidth(smoothN)));
            float spread=smoothstep(.015,.19,footprint);
            float pixel=detail*max(length(duvdx),length(duvdy));
            vec2 relief=mapped ? (material.rg*255.-128.)/128. : vec2(0.);
            // Smooth out subpixel streaks before the specular evaluation.
            float resolved=1.-smoothstep(.39,1.45,pixel);
            // Project world down onto the two posed texture axes.
            // Account for mirror UVs and vertical projection stretch.
            vec3 down=-u.cube_axis[1].xyz/metric;
            down*=inversesqrt(max(dot(down,down),1e-7));
            vec3 tu=(dpdx*duvdy.y-dpdy*duvdx.y)*metric;
            vec3 tv=(dpdy*duvdx.x-dpdx*duvdy.x)*metric;
            // The front of a curved skull spans several planar faces.
            // Remove their tilt before projecting the acceleration.
            vec3 shellN=smoothN/metric;
            shellN*=inversesqrt(max(dot(shellN,shellN),1.e-7));
            tu-=shellN*dot(tu,shellN);
            tv-=shellN*dot(tv,shellN);
            vec2 gravity=vec2(dot(tu,down),dot(tv,down)) *
                inversesqrt(max(vec2(dot(tu,tu),dot(tv,tv)),vec2(1e-14))) *
                sign(duvdx.x*duvdy.y-duvdy.x*duvdx.y);
            gravity*=inversesqrt(max(1.,dot(gravity,gravity)));
            if (zone==6 || zone==7) {
                strand=saliva(jaw,zone==6 ? gravity.y : gravity.x,gape,pixel);
            }
            // Keep the moving lens independent of the smooth substrate.
            // Project gravity before warping, so mirror seams do not
            // reverse the direction of travel.
            vec2 drift=mat2(.22,.19,-.32,.17)*atlas;
            vec2 p=atlas+vec2(.46,.39)*sin(drift);
            vec4 bead=rivulet(p*.063+.37,gravity,.063*pixel,u.fluid.x,wetTrail);
            // Ambient moisture follows the narrow grooves of the shell.
            float fold=max(1.-cavity,(1.-ridge)*smoothstep(.004,.035,luma));
            float well=fold*(zone>=6 ? 1. : zone==2 ? .91 : zone==5 ? .18 : .54);
            float volume=softTissue ? .52 : tissue==FLEXIBLE_SHELL ? .78 : 1.;
            // Let fluid pool between plates. The dome carries a smooth
            // specular reflection interrupted only by thin flow lines.
            float supply=volume*(zone==5 ? .13 : zone>=6 ? .53 : .53+.47*well);
            bead*=supply;
            wetTrail*=volume*(zone==5 ? .34 : 1.);
            vec2 ripple=.036*sin(drift)+.014*sin(p.yx*.94)+
                        .006*sin(mat2(.52,1.19,-1.28,.74)*p);
            vec2 baseSlope=relief*(.28-.12*ridge)*(1.-edge);
            cuticle=mapped_normal(smoothN,baseSlope,dpdx,dpdy,duvdx,duvdy)/metric;
            cuticle*=inversesqrt(max(dot(cuticle,cuticle),1e-7));
            float polish=zone==5 || zone>=6 ? .67 : 1.;
            vec2 slope=polish*(baseSlope*(1.-.61*well)+resolved*ripple*fluidGloss);
            slope+=gravity*(.055*well*resolved);
            N=mapped_normal(smoothN,slope,dpdx,dpdy,duvdx,duvdy);
            filmN=mapped_normal(smoothN,slope+bead.xy,dpdx,dpdy,duvdx,duvdy);
            beadEdge=bead.w;
            coatWet=min(1.,.74+.15*ridge+.29*bead.z+.25*well+strand)
                    *mix(1.,cavity,.45-.28*well);
            // Magnify the texture under the liquid, bounded to its own
            // tile. Leave alpha, depth and the silhouette untouched.
            if (bead.z>.005 && (pflags&128u)!=0u) {
                vec4 tile=vec4((v_info.wwww>>uvec4(0u,8u,16u,24u))&255u);
                vec2 extent=tile.zw-tile.xy+1.;
                vec2 at=clamp(sampleUV+bead.xy*(1.17*bead.z/detail)-tile.xy,
                              vec2(.5),extent-.5);
                vec4 under=textureGrad(decoded,at/extent,duvdx/extent,duvdy/extent);
                vec3 through=clamp(under.rgb/max(.001,under.a),0.,1.);
                albedo=mix(albedo,through,.68*bead.w*min(1.,2.*under.a));
            }
            roughness=.17-.078*coatWet+.026*edge+.097*spread+.056*distant+.023*(1.-resolved);
            roughness+=.165*(1.-fluidGloss);
            F0=.023;
            // Dark cuticle absorbs diffuse light under a clear layer.
            // Keep the pale teeth and flesh, and the colour of incident light.
            float shell=1.-smoothstep(.18,.53,luma);
            if (tissue==RIDGED_SHELL || tissue==HEAVY_SHELL) {
                albedo=mix(albedo,mix(albedo,vec3(luma),.61)*vec3(.71,.79,.86),shell);
                if (tissue==HEAVY_SHELL) albedo*=mix(vec3(.92,.86,.82),vec3(1.),crest);
            } else {
                // Keep the authored warm bones and membrane colours.
                // Absorption in thick folds, less in translucent ridges.
                float dense=tissue==MEMBRANE ? .69 : tissue==FLEXIBLE_SHELL ? .78 : .86;
                albedo*=mix(dense,1.,crest);
                if (softTissue) {
                    float thin=crest*(1.-smoothstep(.50,.90,luma));
                    albedo*=mix(vec3(1),vec3(1.07,.972,.945),thin);
                }
            }
            finish=0.;
        }
        if (trim) {
            N = Ng;
            roughness = 0.83;
            cavity = 1.0;
        }
        vec3 eye_delta = (vec3(0,0,u.eye_z)-pos)*metric;
        float eye_range = max(length(eye_delta),1e-5);
        vec3 eye_dir = eye_delta / eye_range;
        vec3 surface_n = Ng/metric;
        surface_n /= max(length(surface_n),1e-6);
        vec3 material_n = N/metric;
        material_n /= max(length(material_n),1e-6);
        if (organic) filmN=normalize(filmN/metric);
        // Clip the lens-to-receiver segment to the water half-space. The
        // lens may be dry while the floor is wet, or vice versa. Project
        // from the optical origin, not the rotating weapon pivot.
        bool sheet=(u.flags&F_WATER_PLANE)!=0u;
        bool waterColumn=(sheet || u.fluid.y>0.) && !weapon && !semi;
        float waterPath=0.,receiverDepth=u.fluid.y;
        if (waterColumn && sheet) {
            receiverDepth=u.fluid.w-v_world_pos.y;
            // Only receivers within the 3.46-unit crest envelope can
            // switch sides. Deep geometry uses the mean water level.
            if(abs(receiverDepth)<8.)
                receiverDepth+=swell(v_world_pos.xz,u.fluid.x).z*(1.-smoothstep(4.,8.,abs(receiverDepth)));
            float fraction=clamp(max(receiverDepth,u.fluid.y)/
                max(.001,abs(receiverDepth-u.fluid.y)),0.,1.);
            waterPath=length(pos*metric)*u.fluid.z*fraction;
            // Neutral MAP vertices lose up to three red codes to integer
            // truncation. Reapply the cast to baked light along the wet
            // segment only. The flashlight has separate transmission.
            if ((u.flags&F_WATER_TINT)!=0u) {
                float r=4.*baked.r;
                baked.r=min(2.,abs(r-baked.g)<.027 && abs(baked.b-baked.g)<.004 ? baked.g : r);
            }
            baked.r*=1.-.75*smoothstep(0.,172.,waterPath)*smoothstep(-88.,92.,u.fluid.y);
        }
        vec3 lit_diff = max(baked, u.ambient_rgb);
        // Preserve the artist's coloured ambient floor and bright signs.
        // Leave headroom for local light instead of brightening every wall.
        if (contrast && !weapon) {
            float peak = max(baked.r, max(baked.g, baked.b));
            float indirect = marking ? mix(0.64, 1.0, smoothstep(0.16, 0.92, peak))
                                     : mix(0.52, 1.08, smoothstep(0.18, 0.90, peak));
            lit_diff *= mix(indirect, 1.0, smoothstep(0.09,0.36,chroma)) * cavity;
        }
        // Estimate emission from the unlit artwork and the native light
        // alone. Do not feed reflected or flashlight energy into a lamp.
        vec3 painted=albedo*baked;
        float natural=max(painted.r,max(painted.g,painted.b));
        bool fixture=contrast && !weapon && !semi && !marking && (v_info.x&0x8000u)!=0u;
        float self_lit=fixture ? smoothstep(0.13,0.53,natural) :
                         (contrast && !weapon ? smoothstep(0.55,0.91,natural) : 0.0);
        vec3 room_base = lit_diff;
        vec3 lit_spec = vec3(0.0);
        vec3 emitters = vec3(0);
        vec3 air = vec3(0);
        // Vertex lighting carries diffuse fill. It cannot identify a
        // direction to a source, so do not give it a specular lobe.
        if (contrast && !weapon && textured && !semi && !marking) {
            float power = max(baked.r, max(baked.g, baked.b));
            float support = smoothstep(0.025, 0.62, power);
            // Cool the unlit steel just enough to separate it from warm
            // lamps, retaining the native hue of painted panels and alarms.
            float exposed = smoothstep(0.06,0.65,power);
            lit_diff *= mix(vec3(0.96,0.99,1.025), vec3(1), max(exposed,1.0-neutral));
            lit_diff += baked * cavity * (0.43 * support * (1.0 - smoothstep(0.75, 1.6, power)));
        }
        bool traced=(LIGHT_FLAGS&256u)!=0u;
        vec2 screen=gl_FragCoord.xy/max(u.scale,1.0);
        screen=vec2(mod(screen.x,384.0),screen.y)/vec2(384,240);
        vec2 soft=vec2(1);
        uint rejectMask=0u;
        // One visibility texel spans scale / 1.5 raster samples.
        vec2 dz=vec2(dpdx.z,dpdy.z)*(u.scale/(1.5*max(1.0,pos.z)));
        if (traced) {
            soft=traced_soft(screen,pos,Ng,dz,rejectMask);
            // A modest contact lift in occlusion, with no global exposure change.
            // Traced visibility measures the open hemisphere. Keep emission
            // and the subsequent direct lights separate from this term.
            lit_diff*=soft.y*mix(0.65,1.0,soft.y);
        }
        VisibilityGroup group;
        uint group_index=3u;
        uint cell_lights = 0u;
        bool have_cell = false;

        uint nlights = min(u.light_count, 64u);
#if defined(TRACED_WORLD) && defined(VULKAN_VISIBILITY_FAST)
        // stage6_sync_camera_lights puts the optional player lamp first.
        // Specialize its branch once, keeping the room loop small on RDNA.
        // Preserve the SSBO indices used by the packed visibility masks.
        uint firstRoom = nlights != 0u && (lb.lights[0].flags & LIGHT_CAST_SHADOW) != 0u ? 1u : 0u;
        if (firstRoom != 0u) do {
            const uint i = 0u;
            const bool beam = true;
#include "lighting_source.glsl"
        } while (false);
        for (uint i = firstRoom; i < nlights; ++i) {
            const bool beam = false;
#else
        for (uint i = 0u; i < nlights; ++i) {
#endif
#include "lighting_source.glsl"
        }

        // Original modulated PS1 colors are already display-referred.
        // Add reflected radiance in an approximate linear domain without
        // applying a second gamma curve to the game's diffuse image. A toe
        // limits the lift on almost black textures. A smooth cap on the
        // aggregate response protects seams lit by several overlapping lamps.
#ifndef TRACED_WORLD
        if (gun && (LIGHT_FLAGS & F_REFLECTIONS)!=0u && u.fluid.w>0.) {
            vec3 fill=vec3(0.);
            lit_spec+=gun_return(pos,material_n,eye_dir,roughness,F0,fill);
            lit_diff+=cavity*min(fill,.21*baked);
        }
#endif
        if (contrast) lit_spec *= cavity * cavity;
        if (organic && (LIGHT_FLAGS&F_ENABLE_SPECULAR)!=0u) {
            // Retain the tissue below the clear coat. Illumination
            // comes from actual lights and the traced environment.
            // The game bakes some fixtures into the vertex light.
            // Integrate that residual irradiance through the fluid
            // Fresnel term. No fixed sky direction or specular floor.
            float grazing=1.-clamp(dot(material_n,eye_dir),0.,1.);
            float fresnel=.021+.979*pow(grazing,5.);
            vec3 irradiance=min(max(lit_diff,vec3(0.)),vec3(.66));
            lit_spec+=irradiance*coatWet*coatWet*fresnel*(.009+.122*grazing*grazing);
            float fa=clamp(1.-abs(dot(filmN,eye_dir)),0.,1.);
            // A transparent core and a curved lip. Only the steep side
            // of a rivulet facing the room catches the grazing return.
            // Retain this response in rooms lit by vertices alone.
            float lip=smoothstep(.012,.19,fa-grazing)*beadEdge;
            float roll=max(0.,1.-dot(filmN,material_n));
            float fresnelEdge=.021+.979*pow(fa,5.);
            float edgeReturn=lip*(.38*fresnelEdge+.20*roll);
            lit_spec+=irradiance*(edgeReturn+(.026+.19*roll)*wetTrail)*coatWet;
            // Translucent thread only catches incident light. It cannot
            // glow in the dark or extend outside the original silhouette.
            lit_spec+=strand*(.38*irradiance+.67*min(lit_spec,vec3(.5)));
            lit_spec*=fluidGloss;
            lit_diff*=.96-.125*coatWet*min(fluidGloss,1.);
        }
        if (waterColumn) {
            float path=sheet ? waterPath : eye_range*u.fluid.z;
            vec2 floorPos=v_world_pos.xz+vec2(.56,-.28)*v_world_pos.y;
            // Advect the existing caustic ridges with the surface slope.
            vec3 motion=swell(floorPos,u.fluid.x);
            floorPos+=motion.xy*56.;
            vec3 wave=pool_waves(floorPos,u.fluid.x);
            // Cross the same refracted fronts with the opposing ripple.
            // A single second harmonic avoids evaluating a full second
            // swell on every covered pixel of every submerged polygon.
            vec2 crossPhase=mat2(.021,.054,.038,-.019)*(floorPos+wave.xy*138.);
            vec2 crossWave=sin(crossPhase+vec2(-1.17,.96)*u.fluid.x);
            vec2 line=abs(vec2(wave.z+.145,.42*crossWave.x+.30*crossWave.y-.125));
            vec2 band=1.-smoothstep(vec2(.008),vec2(.126,.094)+fwidth(line),line);
            float energy=dot(lit_diff,vec3(.24,.57,.19));
            float flash=dot(band*band,vec2(.49,.32))+.19*band.x*band.y;
            // Surface light belongs only on submerged receivers. The
            // short transition also covers the BSP probe's half-unit inset.
            float focus=1.+(flash-.048)*smoothstep(.025,.49,energy)*smoothstep(0.,2.,receiverDepth);
            vec3 transmission=exp(-path*vec3(.00095,.00031,.00024));
            lit_diff*=transmission*focus;
            lit_spec*=transmission;
            emitters*=transmission;
            air+=min(room_base,vec3(.64))*(1.-transmission.g)*vec3(.036,.115,.136);
        }
        // Derive emission before adding the flashlight and highlights.
        // Only a bright, already luminous texel can qualify.
        float radiant=contrast && !weapon ? smoothstep(0.66,1.0,natural) : 0.0;
        vec3 diffuse = albedo * lit_diff+painted*(radiant*radiant*0.25*LAB_EMISSIVE);
        vec3 floor_rgb = diffuse + 0.075;
        float limit = gun ? .157 : contrast && !weapon && !marking ? (organic ? 2.55 : .105) : .060;
        vec3 reflected = limit * lit_spec / (limit + lit_spec);
        vec3 combined = sqrt(floor_rgb * floor_rgb + reflected) - 0.075;
        combined += air / (1.0 + 5.0 * air);
        vec3 high = max(combined - 0.60, vec3(0.0));
        vec3 film = min(combined, vec3(0.60)) + 0.40 * high / (high + 0.40);
        // Keep some of the original hue in bright painted signage and beacons.
        float peak = max(combined.r, max(combined.g, combined.b));
        float mapped_peak = max(film.r, max(film.g, film.b));
        // A per-channel shoulder pulls illuminated warning paint towards
        // white. Compress more of that signal with a common RGB ratio.
        float preserve = 0.35;
        if (contrast && (pflags & 2048u) != 0u)
            preserve += 0.30 * smoothstep(0.10,0.30,chroma);
        rgb = mix(film, combined * (mapped_peak / max(peak, 1e-5)), preserve);
        // Keep the emitter colour independent of the tone curve on
        // diffuse paint. One shoulder bounds overlapping sources.
        float energy = max(emitters.r, max(emitters.g, emitters.b));
        rgb += emitters * ((1.0 - mapped_peak) * cavity / (1.0 + 2.8 * energy));
        // Preserve the energy before the SDR shoulder. Native VRAM and
        // PSX blending still use their original format. Pack the world
        // into that page, unroll it before the FP16 display resolve.
        if ((u.flags&512u)!=0u) {
            // Keep the same diffuse floor and material shoulder as SDR.
            // Extra radiance belongs to bright light, not haze or
            // the sum of multiple grazing reflections.
            vec3 wide=combined+emitters*(cavity/(1.0+2.8*energy));
            rgb=pack_light(sane(wide));
        }
    }

    if (v_view_pos.w > 0.5 && (LIGHT_FLAGS & F_ENABLE_FOG) != 0u && u.fog_end > u.fog_start) {
        float cam_dist = length(v_view_pos.xyz);
        float fog_f = clamp((cam_dist - u.fog_start) / (u.fog_end - u.fog_start), 0.0, 0.78);
        rgb = mix(rgb, u.fog_rgb, fog_f * fog_f);
        // Optional stage only. Integrate two crossing plumes up to the
        // first visible surface so the actor can pass through the mist.
        if (u.pad0>0.0) {
            float t=u.pad0;
            vec3 eye=vec3(u.cube_axis[0].w,u.cube_axis[1].w,u.cube_axis[2].w);
            vec3 centre=u.fog_box.xyz;
            vec3 dir=v_world_pos-eye;
            float dist=max(.001,length(dir));
            dir/=dist;
            float theta=t*(6.2831853*60./565.);
            float radius=152.+45.*sin(theta*.78);
            vec3 source=vec3(radius*cos(theta),105.+49.*sin(.74*theta),radius*sin(theta));
            float trans=1., sum=0.;
            // Disabling the local volume skips integration, not the emitter.
            if (u.medium.x>0.) {
                float mid=dot(centre-eye,dir);
                float start=max(0.,mid-u.fog_box.w);
                float stepLen=max(0.,min(dist,mid+u.fog_box.w)-start)/14.;
                // Pixels in front of the local volume have no path in it.
                for(int k=0;k<14 && stepLen>0.;k++){
                    vec3 p=eye-centre+dir*(start+(float(k)+.5)*stepLen);
                    float rho=0.;
                    for(int j=0;j<2;j++){
                        float side=j==0?1.:-1.;
                        float travel=221.+side*p.x;
                        // Outside the exact support of the two smoothsteps
                        // the plume contributes zero, including its warp.
                        if (travel<=0. || travel>=464.) continue;
                        vec3 q=p*.026;
                        q.x-=side*t*1.62;
                        q.y-=t*.48;
                        q.z+=.9*side;
                        vec3 warp=sin(q.yzx*1.32+cos(q.zxy*1.61));
                        float plume=.66+.34*sin(q.x+warp.y+sin(q.z+warp.x));
                        float width=clamp(29.+.24*travel,18.,106.);
                        vec2 offset=(p.yz-vec2(.13*travel+24.,side*43.)+warp.xz*22.)/width;
                        rho+=plume*exp(-dot(offset,offset))*smoothstep(0.,76.,travel)*
                             (1.-smoothstep(230.,464.,travel));
                    }
                    vec3 d=source-p;
                    float lit=9400./(4700.+dot(d,d));
                    float coverage=1.-exp(-rho*stepLen*u.medium.x*u.medium.y);
                    float phase=1.;
                    if (u.medium.w!=0.) {
                        float g=clamp(u.medium.w,-.9,.9);
                        float mu=dot(dir,d)*inversesqrt(max(.001,dot(d,d)));
                        phase=(1.-g*g)*pow(max(.01,1.+g*g-2.*g*mu),-1.5);
                    }
                    sum+=trans*coverage*(.064+.48*lit)*u.medium.z*phase;
                    trans*=1.-coverage;
                }
            }
            vec3 toLight=centre+source-eye;
            float along=dot(dir,toLight);
            vec3 offset=toLight-dir*along;
            float d2=dot(offset,offset);
            float glint=(along>0. && along<dist) ?
                (1.6*exp(-d2*.051)+.31*exp(-d2*.0037)) : 0.;
            rgb=rgb*trans+sum*vec3(.97,.96,.93)+glint*vec3(1.,.92,.76);
        }
    }

    if ((LIGHT_FLAGS & F_DITHER_PS1) != 0u) {
        const int psx[16] = int[16](-4,0,-3,1, 2,-2,3,-1, -3,1,-4,0, 3,-1,2,-2);
        ivec2 p = ivec2(gl_FragCoord.xy / max(u.scale, 1.0)) & 3;
        float d = float(psx[p.x + p.y * 4]);
        rgb = floor(clamp(rgb * 255.0 + d, 0.0, 255.0) / 8.0) / 31.0;
    } else if (contrast && !raw && !semi && !marking && (LIGHT_FLAGS & F_ENABLE_FOG) != 0u) {
        // Preserve sub-code gradients before the 8-bit scene target.
        // A page flip moves the same fragment by 384 native pixels.
        // Anchor the dither to the local raster, not the VRAM address.
        vec2 raster=gl_FragCoord.xy;
        raster.x=mod(raster.x,384.0*max(u.scale,1.0));
        float noise = fract(52.982 * fract(dot(raster, vec2(0.06711056,0.00583715))));
        rgb += (noise-0.5)/255.0;
    }

    o_col = vec4(clamp(rgb, 0.0, 1.0), mask);
}
