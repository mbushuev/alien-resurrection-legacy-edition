#version 450
#extension GL_GOOGLE_include_directive : require
// Stage 6 — Modern Per-Pixel Lighting, 2048x2048 Reverse-Z bilinear PCF Flashlight Shadows,
// Screen-Space Micro-Normal Bump, Energy-Conserving GGX/Fresnel Reflections & Fog.
layout(location = 0) noperspective in vec4 v_col;
layout(location = 1) in vec2 v_uv;
layout(location = 2) flat in uvec4 v_info;
layout(location = 3) in vec4 v_view_pos;
layout(location = 4) in vec3 v_normal;
layout(location = 5) in vec4 v_shadow_coord;
layout(location = 6) in vec3 v_world_pos;

layout(location = 0) out vec4 o_col;

layout(set = 2, binding = 0) uniform sampler2D vram;
layout(set = 2, binding = 1) uniform sampler2D decoded;
layout(set = 2, binding = 2) uniform sampler2D shadow_map;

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
    uint pad1;
};

layout(std430, set = 2, binding = 3) readonly buffer LightBuffer {
    GpuLight lights[64];
    uvec2 cells[];
} lb;

layout(std140, set = 3, binding = 0) uniform Stage6FragUni {
    vec3 camera_pos;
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
    uint pad1;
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
const uint F_DITHER_PS1      = 16u;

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

// Gather returns SW, SE, NE, NW. Compare before interpolation so a
// silhouette can move by fractions of a texel without interpolating depth.
float visibility(vec4 depths, vec2 uv, float receiver) {
    vec4 lit = step(depths, vec4(receiver));
    vec2 f = fract(uv / u.shadow_texel_size - 0.5);
    return mix(mix(lit.w, lit.z, f.x), mix(lit.x, lit.y, f.x), f.y);
}

float sample_flashlight_shadow(vec4 sc, float ndotl) {
    if (sc.w <= 0.001)
        return 1.0;
    vec3 proj = sc.xyz / sc.w;
    vec2 uv = vec2(proj.x * 0.5 + 0.5, 0.5 - proj.y * 0.5);
    if (any(greaterThan(abs(uv - 0.5), vec2(0.497))) || proj.z <= 0.0 || proj.z >= 1.0)
        return 1.0;

    // Reverse-Z depth + near/(far-near) is proportional to 1/z.
    // A constant depth offset would detach distant shadows quadratically.
    float q = proj.z + u.shadow_near_ratio;
    float receiver = proj.z + q * u.shadow_texel_size * (0.50 + 1.6 * (1.0 - clamp(ndotl, 0.0, 1.0)));
    vec4 depths = textureGather(shadow_map, uv);
    float center = visibility(depths, uv, receiver);
    // Estimate blocker separation from the center footprint. A fixed kernel
    // in the lamp's projection avoids screen-space rotation noise in motion.
    float gap = max(dot(max(depths - receiver, vec4(0.0)), vec4(0.25)) / q, 0.0);
    float radius = u.shadow_texel_size * (0.76 + 1.22 * smoothstep(0.0, 0.32, gap));
    vec2 dx = radius * vec2(0.924, 0.383);
    vec2 dy = vec2(-dx.y, dx.x);
    float edges = visibility(textureGather(shadow_map, uv + dx), uv + dx, receiver)
                + visibility(textureGather(shadow_map, uv - dx), uv - dx, receiver)
                + visibility(textureGather(shadow_map, uv + dy), uv + dy, receiver)
                + visibility(textureGather(shadow_map, uv - dy), uv - dy, receiver);
    return 0.24 * center + 0.19 * edges;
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
vec3 eval_ggx_specular(vec3 N, vec3 V, vec3 L, float roughness, vec3 F0) {
    float ndotv = max(dot(N, V), 0.001);
    float ndotl = max(dot(N, L), 0.0);
    if (ndotl <= 0.0)
        return vec3(0.0);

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

    vec3 F = F0 + (vec3(1.0) - F0) * pow(1.0 - vdoth, 5.0);
    vec3 spec = (D * G * F) / max(4.0 * ndotv * ndotl, 0.05);
    // Soft cap prevents harsh single-pixel aliasing sparkles on low-res PS1 geometry
    return min(spec, vec3(1.8)) * ndotl;
}

void main() {
    uint pflags = v_info.x >> 16;
    bool textured = (pflags & 1u) != 0u;
    bool raw      = (pflags & 2u) != 0u;
    bool semi     = (pflags & 4u) != 0u;
    bool setmask  = (pflags & 8u) != 0u;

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

    if (!raw && v_view_pos.w > 0.5 && (u.flags & F_ENABLE_LIGHTING) != 0u) {
        vec3 pos = v_view_pos.xyz;
        float cam_dist = length(pos - u.camera_pos);
        vec3 V = (u.camera_pos - pos) / max(cam_dist, 1e-5);

        // Geometric face normal facing camera
        vec3 face = cross(dFdx(pos), dFdy(pos));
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
        bool weapon = (u.flags & F_ENABLE_FOG) == 0u;
        float roughness = mix(0.78, weapon ? 0.53 : 0.56, finish);
        vec3 F0 = vec3(mix(0.029, 0.042, finish));

        // High-contrast texel edges (stencils, grilles) must not act as
        // polished bevels. Gradually widen the lobe as detail gets smaller.
        float edge = smoothstep(0.065, 0.33, fwidth(luma));
        float distant = smoothstep(1250.0, 6000.0, cam_dist);
        float bump = (textured ? 0.18 : 0.0) * (1.0 - distant) * (1.0 - 0.85 * edge);
        vec3 N = perturb_micro_normal(Ng, pos, luma, bump);
        roughness = min(0.90, roughness + 0.10 * edge + 0.075 * distant);

        vec3 lit_diff = max(baked, u.ambient_rgb);
        vec3 lit_spec = vec3(0.0);
        float baked_luma = dot(baked, luma_weights);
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
                float t = clamp(-dot(to_light, L.dir) / max(dot(L.dir, L.dir), 1e-5), 0.0, 1.0);
                to_light += L.dir * t;
            }
            float d2 = dot(to_light, to_light);
            if (d2 >= L.radius * L.radius || d2 < 1e-6) continue;
            bool beam = (L.flags & LIGHT_CAST_SHADOW) != 0u;
            if (!beam && L.mask != 0u && u.cell_count != 0u) {
                if (!have_cell) {
                    cell_lights = room_light_set(v_world_pos);
                    have_cell = true;
                }
                if ((cell_lights & L.mask) == 0u) continue;
            }

            vec3 ldir = to_light * inversesqrt(d2);
            float face_cos = clamp(dot(Ng, ldir), 0.0, 1.0);
            if (face_cos <= 0.0) continue;
            float horizon = smoothstep(0.0, 0.12, face_cos);
            float ndotl = clamp(dot(N, ldir), 0.0, 1.0) * horizon;
            float r2 = d2 / (L.radius * L.radius);
            float window = 1.0 - r2;
            float atten = window * window / (1.0 + (beam ? 1.85 : 2.4) * r2);
            vec3 tint = L.color;
            float reflectance = u.specular_strength * (beam ? 1.15 : 1.85);

            if (beam) {
                // Broad reflector spill with a soft, slightly warmer core.
                // Keep the entire footprint inside the shadow projection.
                float cosine = dot(-ldir, L.dir);
                if (cosine <= L.cos_outer) continue;
                float spill = smoothstep(L.cos_outer, L.cos_inner, cosine);
                float core = smoothstep(0.915, 0.999, cosine);
                atten *= spill * (0.34 + 0.66 * core);
                tint *= mix(vec3(0.965, 0.985, 1.0), vec3(1.075, 1.015, 0.98), core);
                if (weapon) atten *= 0.32;
                float visibility = ((u.flags & F_ENABLE_SHADOWS) != 0u)
                    ? sample_flashlight_shadow(v_shadow_coord, face_cos) : 1.0;
                // Small diffuse fill only where the original room is lit.
                // Never reflect the direct beam through a shadow.
                lit_diff += tint * (0.012 * L.intensity * atten * min(baked_luma, 1.0) * ndotl);
                atten *= visibility;
                lit_diff += tint * (L.intensity * atten * ndotl) * (vec3(1.0) - F0);
            } else {
                // The native wall already includes its diffuse light. Bound
                // the supplemental per-pixel detail by the local illumination.
                float support = dot(baked, tint) / max(dot(tint, vec3(1.0)), 0.001);
                atten *= smoothstep(0.008, 0.18, support);
                vec3 direct = tint * (L.intensity * atten);
                lit_diff += min(direct * (0.16 * ndotl), baked * 0.18);
                if ((L.flags & LIGHT_SEGMENT) != 0u) reflectance *= 0.78;
            }

            if ((u.flags & F_ENABLE_SPECULAR) != 0u && atten > 0.0) {
                vec3 response = eval_ggx_specular(N, V, ldir, roughness, F0);
                lit_spec += tint * response * (reflectance * L.intensity * atten * horizon);
            }
        }

        // Original modulated PS1 colors are already display-referred.
        // Add reflected radiance in an approximate linear domain without
        // applying a second gamma curve to the game's diffuse image. A toe
        // limits the lift on almost black textures. A smooth cap on the
        // aggregate response protects seams lit by several overlapping lamps.
        vec3 diffuse = albedo * lit_diff;
        vec3 floor_rgb = diffuse + 0.075;
        vec3 reflected = 0.060 * lit_spec / (0.060 + lit_spec);
        vec3 combined = sqrt(floor_rgb * floor_rgb + reflected) - 0.075;
        vec3 high = max(combined - 0.60, vec3(0.0));
        vec3 film = min(combined, vec3(0.60)) + 0.40 * high / (high + 0.40);
        // Keep some of the original hue in bright painted signage and beacons.
        float peak = max(combined.r, max(combined.g, combined.b));
        float mapped = max(film.r, max(film.g, film.b));
        rgb = mix(film, combined * (mapped / max(peak, 1e-5)), 0.35);
    }

    if (v_view_pos.w > 0.5 && (u.flags & F_ENABLE_FOG) != 0u && u.fog_end > u.fog_start) {
        float cam_dist = length(v_view_pos.xyz - u.camera_pos);
        float fog_f = clamp((cam_dist - u.fog_start) / (u.fog_end - u.fog_start), 0.0, 0.78);
        rgb = mix(rgb, u.fog_rgb, fog_f * fog_f);
    }

    if ((u.flags & F_DITHER_PS1) != 0u) {
        const int psx[16] = int[16](-4,0,-3,1, 2,-2,3,-1, -3,1,-4,0, 3,-1,2,-2);
        ivec2 p = ivec2(gl_FragCoord.xy / max(u.scale, 1.0)) & 3;
        float d = float(psx[p.x + p.y * 4]);
        rgb = floor(clamp(rgb * 255.0 + d, 0.0, 255.0) / 8.0) / 31.0;
    }

    o_col = vec4(clamp(rgb, 0.0, 1.0), mask);
}
