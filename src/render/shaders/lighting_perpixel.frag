#version 450
#extension GL_GOOGLE_include_directive : require
// Stage 6 — Modern Per-Pixel Lighting, 2048x2048 Reverse-Z bilinear PCF Flashlight Shadows,
// Screen-Space Micro-Normal Bump, Energy-Conserving GGX/Fresnel Reflections & Fog.
#include "oled.glsl"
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
} u;

#include "common.glsl"
#include "world_texel.glsl"

const uint LIGHT_ACTIVE      = 1u;
const uint LIGHT_SEGMENT     = 8u;
const uint LIGHT_CAST_SHADOW = 4u;

const uint F_ENABLE_LIGHTING = 1u;
const uint F_ENABLE_SHADOWS  = 2u;
const uint F_ENABLE_SPECULAR = 4u;
const uint F_ENABLE_FOG      = 8u;
const uint F_CONTRAST = 64u;
const uint F_REFLECTIONS = 128u;
const uint F_ENABLE_BOUNCE = 32u;
const uint F_DITHER_PS1      = 16u;

// Only traced world batches have the direct visibility textures bound.
// Constant flags keep the atlas filters out of the hot fragment loop.
#ifdef TRACED_WORLD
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

// Reverse-Z on a triangle is affine in projected UV. Reconstruct the
// receiving plane at EACH gathered texel, including fractional offsets.
// SW, SE, NE, NW. Positive residuals are nearer than the surface.
vec4 blockers(vec4 depths, vec2 st, vec2 offset, float z, vec2 slope) {
    vec2 delta = floor(st + offset) - st;
    float first = z + dot(delta, slope);
    return depths - (first + vec4(slope.y, slope.x + slope.y, slope.x, 0.0));
}

float filtered_visibility(vec4 gap, vec2 st) {
    vec4 lit = step(gap, vec4(0.0));
    vec2 f = fract(st);
    return mix(mix(lit.w, lit.z, f.x), mix(lit.x, lit.y, f.x), f.y);
}

// Gather at the exact footprint centre. On hardware rounding sampler
// coordinates to fixed point, floor(uv * size) can disagree by one
// column with the actual gather at texel boundaries.
vec4 beam_depths(vec2 st) {
    return textureGather(shadow_map, (floor(st) + 1.0) * u.shadow_texel_size);
}

float beam_tap(vec2 st, vec2 off, float z, vec2 slope) {
    vec4 d = beam_depths(st + off);
    return filtered_visibility(blockers(d, st, off, z, slope), st + off);
}

float sample_flashlight_shadow(vec4 sc, vec3 Ng, vec3 ray, vec3 axis, bool trim) {
    if (sc.w <= 0.001) return 1.0;
    vec3 proj = sc.xyz / sc.w;
    vec2 uv = vec2(proj.x * 0.5 + 0.5, 0.5 - proj.y * 0.5);
    if (any(greaterThan(abs(uv - 0.5), vec2(0.497))) || proj.z <= 0.0 || proj.z >= 1.0)
        return 1.0;

    // Project the unperturbed face normal into the lamp basis. Avoid
    // derivatives across alpha tests and divergent light loops.
    vec3 right = normalize(vec3(axis.z, 0.0, -axis.x));
    vec3 down = cross(axis, right);
    float q = proj.z + u.shadow_near_ratio;
    float du = 2.0 * u.shadow_texel_size * u.lamp_tan_half;
    vec2 slope = vec2(dot(Ng, right), dot(Ng, down)) *
                 (du * q * sc.w / min(dot(Ng, ray), -0.01 * sc.w));
    // Allow only interpolation round-off and subpixel raster snapping.
    float z = proj.z + q * 0.000055 + 0.030 * length(slope);
    // Front and side strips share edges with each other and their backing.
    // Allow one small depth tolerance on the receiver only. Keep the same
    // shadow casters, including the rungs and objects in front of the rail.
    if (trim) z += q * min(0.012, 9.0 / max(sc.w, 1.0)) + 0.95 * length(slope);
    vec2 st = uv / u.shadow_texel_size - 0.5;
    vec4 gap = blockers(beam_depths(st), st, vec2(0), z, slope);
    float center = filtered_visibility(gap, st);
    bool soft = (LIGHT_FLAGS & F_CONTRAST) != 0u && !trim;
    if (soft) {
        // Estimate light size on BOTH sides of a silhouette. Bilinear
        // weighting keeps the radius continuous across shadow texels.
        float sum = 0.0;
        for (int i=0; i<4; ++i) {
            vec2 off = vec2((i&1)!=0 ? 1.65 : -1.65, (i&2)!=0 ? 1.65 : -1.65);
            vec4 g = blockers(beam_depths(st+off),st,off,z,slope);
            vec4 rel = clamp(g/q,vec4(0),vec4(0.42));
            vec2 f = fract(st+off);
            sum += mix(mix(rel.w,rel.z,f.x),mix(rel.x,rel.y,f.x),f.y);
        }
        float width = smoothstep(0.004,0.225,0.25*sum);
        // Fixed interleaved rings avoid frame noise and stay inside the
        // shadow map even at the edge of the light's usable projection.
        float r = 0.42 + 3.65 * width;
        vec2 a = r * vec2(0.48,0.18);
        vec2 b = vec2(-a.y,a.x);
        vec2 c = r * vec2(0.42,0.89);
        vec2 d = vec2(-c.y,c.x);
        float inner = beam_tap(st,a,z,slope) + beam_tap(st,-a,z,slope)
                    + beam_tap(st,b,z,slope) + beam_tap(st,-b,z,slope);
        float outer = beam_tap(st,c,z,slope) + beam_tap(st,-c,z,slope)
                    + beam_tap(st,d,z,slope) + beam_tap(st,-d,z,slope);
        return center * 0.12 + inner * 0.13 + outer * 0.09;
    }
    // Relative blocker separation (receiverZ / blockerZ - 1). Keep
    // contact edges tight, widen only behind a genuinely closer blocker.
    float separation = dot(max(gap, vec4(0.0)), vec4(0.25)) / q;
    float penumbra = smoothstep(0.0, 0.28, separation);
    float radius = (LIGHT_FLAGS & F_CONTRAST) != 0u ? 0.26 + 0.88 * penumbra
                                               : 0.38 + 1.85 * penumbra;
    vec2 dx = radius * vec2(0.924, 0.383);
    vec2 dy = vec2(-dx.y, dx.x);
    float edges = beam_tap(st, dx, z, slope) + beam_tap(st, -dx, z, slope)
                + beam_tap(st, dy, z, slope) + beam_tap(st, -dy, z, slope);
    return 0.24 * center + 0.19 * edges;
}

// Integrate an optically thin medium over the visible part of the ray.
// Interpolate in homogeneous light space, before the perspective divide.
// Use the same light depth as the receiver, so a grille can cut the beam.
float beam_air(vec4 end, float path) {
    if (path < 0.008) return 0.0;
    float sum = 0.0;
    for (int i=0; i<5; ++i) {
        vec4 sc = mix(v_lamp_eye, end, (float(i)+0.5)*0.20);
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
    return sum * 0.2 * (1.0-exp2(-6.0*path));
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

float room_visibility(vec3 ray, vec3 N, float radius, uint slot) {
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
        vec2 off = vec2((i&1)!=0 ? 0.73 : -0.73, (i&2)!=0 ? 0.73 : -0.73);
        vec2 p = clamp(st + off,vec2(0.0),vec2(size-1.001));
        vec4 z4 = textureGather(room_map,(origin + floor(p) + 1.0)/atlas);
        visibility += filtered_visibility(blockers(z4,st,p-st,receiver,slope),p);
    }
    return visibility * 0.2;
}

// Mikkelsen screen-space derivative micro-normal from texture luminance gradient
// Brings rivets, grates, corrugated steel floors, and xeno carapace into crisp per-pixel relief.
vec3 perturb_micro_normal(vec3 N, vec3 pos, float height, float strength) {
    if (strength <= 0.001)
        return N;
    vec3 dpdx = dFdx(pos);
    vec3 dpdy = dFdy(pos);
    float dhdx = clamp(dFdx(height), -0.35, 0.35);
    float dhdy = clamp(dFdy(height), -0.35, 0.35);

    vec3 r1 = cross(dpdy, N);
    vec3 r2 = cross(N, dpdx);
    float det = dot(dpdx, r1);
    if (abs(det) < 1e-4)
        return N;
    vec3 surf_grad = sign(det) * (dhdx * r1 + dhdy * r2) / max(abs(det), 1e-3);
    // Clamp perturbation length so sharp UV seams never flip the normal
    float glen = length(surf_grad);
    if (glen > 1.25)
        surf_grad *= (1.25 / glen);
    return normalize(N - surf_grad * strength);
}

// Physically based GGX Microfacet Specular BRDF (Trowbridge-Reitz + Smith-Schlick + Schlick Fresnel)
float eval_ggx_specular(vec3 N, vec3 V, vec3 L, float roughness, float F0) {
    float ndotv = max(dot(N, V), 0.001);
    float ndotl = max(dot(N, L), 0.0);
    if (ndotl <= 0.0)
        return 0.0;

    vec3 H = (L + V) / max(length(L + V), 1e-5);
    float ndoth = clamp(dot(N, H), 0.0, 1.0);
    float vdoth = clamp(dot(V, H), 0.0, 1.0);

    float a = roughness * roughness;
    float a2 = a * a;
    float denom = ndoth * ndoth * (a2 - 1.0) + 1.0;
    float D = a2 / max(PI * denom * denom, 1e-5);

    float k = (roughness + 1.0);
    k = (k * k) * 0.125;
    float Gv = ndotv / (ndotv * (1.0 - k) + k);
    float Gl = ndotl / (ndotl * (1.0 - k) + k);
    float G = Gv * Gl;

    // This dielectric response is achromatic. Apply the source tint
    // once after evaluating Schlick, including for coloured lights.
    float v = 1.0 - vdoth;
    float v2 = v*v;
    float F = F0 + (1.0 - F0) * (v2*v2*v);
    float spec = (D * G * F) / max(4.0 * ndotv * ndotl, 0.05);
    // Soft cap prevents harsh single-pixel aliasing sparkles on low-res PS1 geometry
    return min(spec, 1.8) * ndotl;
}

// UV handedness can flip between mirrored trims. Use the actual triangle
// derivatives for both axes. Degenerate UVs leave the face normal intact.
vec3 mapped_normal(vec3 N, vec2 slope, vec3 dx, vec3 dy, vec2 ux, vec2 uy) {
    float det = ux.x * uy.y - ux.y * uy.x;
    vec3 T = dx * uy.y - dy * ux.y;
    vec3 B = dy * ux.x - dx * uy.x;
    T -= N * dot(N, T);
    B -= N * dot(N, B);
    float tt = dot(T,T);
    float bb = dot(B,B);
    if (abs(det) < 1e-10 || min(tt, bb) < 1e-14) return N;
    T *= inversesqrt(tt);
    B *= inversesqrt(bb);
    return normalize(N - sign(det) * (T * slope.x + B * slope.y));
}

void main() {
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

    vec3 albedo = vec3(1.0);
    float mask = setmask ? 1.0 : 0.0;
    if (textured) {
        vec3 t;
        bool stp;
        if ((pflags & 128u) != 0u) {
            vec4 bounds = vec4((v_info.wwww >> uvec4(0u, 8u, 16u, 24u)) & 255u);
            vec2 extent = bounds.zw - bounds.xy + 1.0;
            vec2 uv = (v_uv - bounds.xy) / extent;
            ivec2 size = textureSize(decoded, 0);
            ivec2 center = clamp(ivec2(floor(uv * vec2(size))), ivec2(0), size - 1);
            float code = texelFetch(decoded, center, 0).a;
            vec4 colour = texture(decoded, uv);
            if (mapped)
                material = textureGrad(material_map, uv, duvdx / extent, duvdy / extent);
            if ((pflags & 256u) != 0u && max(length(dFdx(v_uv)), length(dFdy(v_uv))) <= 1.0)
                colour = jinc2(uv * vec2(size), size);
            if (code < 0.25) discard;
            stp = code > 0.75;
            t = clamp(colour.rgb / max(colour.a, 0.001), 0.0, 1.0);
        } else {
            uint texel = world_texel(vram, v_uv, v_info, u.scale);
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

    if (!raw && v_view_pos.w > 0.5 && (LIGHT_FLAGS & F_ENABLE_LIGHTING) != 0u) {
        vec3 pos = v_view_pos.xyz;
        float cam_dist = length(pos);
        vec3 V = -pos / max(cam_dist, 1e-5);

        // Geometric face normal facing camera
        vec3 face = cross(dpdx, dpdy);
        vec3 n = length(v_normal) > 0.001 ? v_normal : face;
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

        if (trim) {
            N = Ng;
            roughness = 0.83;
            cavity = 1.0;
        }
        vec3 metric = vec3(1.0, max(0.5,u.metric_y), 1.0);
        vec3 eye_delta = (vec3(0,0,u.eye_z)-pos)*metric;
        vec3 eye_dir = eye_delta / max(length(eye_delta),1e-5);
        vec3 surface_n = Ng/metric;
        surface_n /= max(length(surface_n),1e-6);
        vec3 material_n = N/metric;
        material_n /= max(length(material_n),1e-6);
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
        vec3 blocked_room = vec3(0.0);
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
            lit_diff*=soft.y*mix(0.81,1.0,soft.y);
        }
        VisibilityGroup group;
        uint group_index=3u;
        uint cell_lights = 0u;
        bool have_cell = false;

        uint nlights = min(u.light_count, 64u);
        for (uint i = 0u; i < nlights; ++i) {
            GpuLight L = lb.lights[i];
            if ((L.flags & LIGHT_ACTIVE) == 0u)
                continue;

            vec3 to_light = L.pos - pos;
            if ((L.flags & LIGHT_SEGMENT) != 0u) {
                // Use the nearest point of a tube, including its end caps.
                vec3 span = L.dir * metric;
                float t = clamp(-dot(to_light * metric, span) / max(dot(span, span), 1e-5), 0.0, 1.0);
                to_light += L.dir * t;
            }
            bool beam = (L.flags & LIGHT_CAST_SHADOW) != 0u;
            // Match the physical cone and surface normal used in the BVH.
            // Only the depth lookup itself uses the stretched projection.
            bool projected = beam && (!contrast || weapon);
            vec3 incident = projected ? to_light : to_light * metric;
            float d2 = dot(incident, incident);
            bool area_light = contrast && (LIGHT_FLAGS & F_REFLECTIONS) != 0u &&
                              !beam && !weapon && textured && !semi && !marking;
            if (d2 >= (area_light ? 4.0 : 1.0)*L.radius*L.radius || d2 < 1e-6) continue;
            if (beam && contrast && !weapon && !marking) {
                // In map mode beam_air tests the light depth along the shaft.
                // With PT the bound texture is visibility, not light depth.
                // Limit the far part of the haze at an occluded endpoint,
                // retaining the illuminated air between the eye and blocker.
                float transmittance = traced ? mix(0.35,1.0,soft.x) : 1.0;
                air += L.color * (0.070 * LAB_SHAFTS * L.intensity * transmittance *
                                 beam_air(v_shadow_coord, cam_dist / L.radius));
            }
            vec3 ldir = incident * inversesqrt(d2);
            float face_cos = clamp(dot(projected ? Ng : surface_n, ldir), 0.0, 1.0);
            if (face_cos <= 0.0) continue;
            if (!beam && L.mask != 0u && u.cell_count != 0u) {
                if (!have_cell) {
                    cell_lights = (v_info.x & (1u<<31)) != 0u ? v_info.z : room_light_set(v_world_pos);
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
                    float lens = smoothstep(0.933, 0.994, cosine);
                    float skirt = smoothstep(L.cos_outer, 0.925, cosine);
                    float existing = max(room_base.r, max(room_base.g,room_base.b));
                    // A wall square to the hot spot already gets the full
                    // cosine response. Reserve some headroom on bright
                    // face-on panels without starving the tunnel sides.
                    float side = 1.0-smoothstep(0.48,0.96,face_cos);
                    float flood = mix(0.35+0.27*side, 0.16, reach);
                    float peak = mix(0.98+0.22*side,1.58,reach);
                    // Preserve the central hot spot. Keep a wider pool
                    // in the short, unlit part of a corridor.
                    float shade = 1.0-smoothstep(0.06,0.32,dot(albedo*room_base,luma_weights));
                    float fill = (0.50+0.90*side)*(1.0-reach)*shade;
                    flood = min(flood*(1.0+fill),0.90*peak);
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
                float visibility = traced ? soft.x : ((LIGHT_FLAGS & F_ENABLE_SHADOWS) != 0u)
                    ? sample_flashlight_shadow(v_shadow_coord, Ng, -to_light, L.dir, trim) : 1.0;
#ifndef TRACED_WORLD
                if (!marking && (LIGHT_FLAGS & F_ENABLE_BOUNCE) != 0u && atten > 0.005 && v_shadow_coord.w > 0.01) {
                    vec3 indirect = local_bounce(v_shadow_coord, Ng, -to_light, L.dir);
                    lit_diff += tint * indirect * (L.intensity * atten);
                }
#endif
                // Deepen only the partially covered part of the footprint.
                // Keep fully lit texels and ambient light outside it intact.
                if (contrast) visibility*=mix(0.47,1.0,visibility);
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
                    atten *= smoothstep(0.006, 0.135, support);
                    reflectance *= 1.15;
                } else {
                    atten *= smoothstep(0.008, 0.18, support);
                }
                if (!weapon && (traced || L.shadow_slot != 0u)) {
                    float vis;
                    if (traced) {
                        if (group_index!=i/22u) {
                            group_index=i/22u;
                            group=gather_group(screen,pos.z,dz,rejectMask,group_index);
                        }
                        vis=source_visibility(group,i);
                    } else vis=room_visibility(-to_light, Ng, L.radius, L.shadow_slot);
                    // The guest already mixed the diffuse light into the
                    // vertices. Remove only a bounded estimate in the
                    // source's colour channels. Never darken the torch.
                    float removal = contrast ? 1.23 : 0.50;
                    blocked_room += tint * (removal * L.intensity * atten * ndotl * (1.0 - vis));
                    visibility_room = vis;
                    atten *= vis;
                }
                vec3 direct = tint * (L.intensity * atten);
                if (contrast && !weapon) {
                    air += direct * (0.18 * LAB_SHAFTS * min(1.0,cam_dist/L.radius));
                    lit_diff += min(direct * (1.17 * ndotl), baked * 1.90);
                } else {
                    lit_diff += min(direct * (0.16 * ndotl), baked * 0.18);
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
                float width = L.radius * 0.205 + forward * 0.088;
                float q = dot(miss, miss) / (width * width);
                float lobe = mix(1.0 / ((1.0+local)*(1.0+local)),
                                 1.0 / ((1.0+q)*(1.0+q)), 0.74);
                float coat = mix(0.40, 1.0, finish) * (1.0 - 0.25 * edge);
                float reach = (1.0 - smoothstep(0.42, 4.0, r2)) * visibility_room;
                float core = smoothstep(0.04,0.38,lobe);
                float gain = LAB_REFLECTION * (1.58+0.53*core) * lobe * coat * horizon * L.intensity * reach;
                // Increase the image of the source itself. A more distant
                // glint should not raise the whole brushed-metal floor.
                float gleam = 1.0/(1.0+q);
                float boost = ((L.flags & LIGHT_SEGMENT)!=0u ? 1.46 : 0.68);
                emitters += tint * (gain * (1.0 + boost * gleam));
            }
            if ((LIGHT_FLAGS & F_ENABLE_SPECULAR) != 0u && atten > 0.0) {
                float response = eval_ggx_specular(material_n, eye_dir,
                                                  projected ? normalize(ldir*metric) : ldir, roughness, F0);
                if (contrast) response *= LAB_SPECULAR*1.50;
                lit_spec += tint * response * (reflectance * L.intensity * atten * horizon);
            }
        }

        // Original modulated PS1 colors are already display-referred.
        // Add reflected radiance in an approximate linear domain without
        // applying a second gamma curve to the game's diffuse image. A toe
        // limits the lift on almost black textures. A smooth cap on the
        // aggregate response protects seams lit by several overlapping lamps.
        lit_diff -= min(blocked_room, contrast ? 0.85 * room_base : 0.45 * baked);
        if (contrast) lit_spec *= cavity * cavity;
        // Derive emission before adding the flashlight and highlights.
        // Only a bright, already luminous texel can qualify.
        float radiant=contrast && !weapon ? smoothstep(0.66,1.0,natural) : 0.0;
        vec3 diffuse = albedo * lit_diff+painted*(radiant*radiant*0.25*LAB_EMISSIVE);
        vec3 floor_rgb = diffuse + 0.075;
        float limit = contrast && !weapon && !marking ? 0.32 : 0.060;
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
    }

    if (v_view_pos.w > 0.5 && (LIGHT_FLAGS & F_ENABLE_FOG) != 0u && u.fog_end > u.fog_start) {
        float cam_dist = length(v_view_pos.xyz);
        float fog_f = clamp((cam_dist - u.fog_start) / (u.fog_end - u.fog_start), 0.0, 0.78);
        rgb = mix(rgb, u.fog_rgb, fog_f * fog_f);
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
