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
    uint pad0;
    uint pad1;
};

layout(std430, set = 2, binding = 3) readonly buffer LightBuffer {
    GpuLight lights[];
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
    uint pad0;
    uint pad1;
} u;

#include "common.glsl"
#include "world_texel.glsl"

const uint LIGHT_ACTIVE      = 1u;
const uint LIGHT_SPOT        = 2u;
const uint LIGHT_CAST_SHADOW = 4u;

const uint F_ENABLE_LIGHTING = 1u;
const uint F_ENABLE_SHADOWS  = 2u;
const uint F_ENABLE_SPECULAR = 4u;
const uint F_ENABLE_FOG      = 8u;
const uint F_DITHER_PS1      = 16u;

const float PI = 3.14159265;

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
    float ndoth = max(dot(N, H), 0.0);
    float vdoth = max(dot(V, H), 0.0);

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

        // Material estimation from texture albedo (no plastic chrome on rusty matte walls!)
        float luma = dot(albedo, vec3(0.299, 0.587, 0.114));
        float max_c = max(albedo.r, max(albedo.g, albedo.b));
        float min_c = min(albedo.r, min(albedo.g, albedo.b));
        float chroma = max_c - min_c;
        float warm_rust = clamp((albedo.r - albedo.b) * 2.2, 0.0, 1.0);
        // Cool metallic steel / damp dark bulkheads -> clear satin metal (roughness ~0.45..0.56)
        // Warm rust / matte grime / painted concrete -> matte (roughness ~0.76..0.88)
        float metal_hint = clamp((1.0 - warm_rust * 0.85) * (1.0 - chroma * 1.2) * smoothstep(0.04, 0.38, luma), 0.0, 1.0);
        float roughness = mix(0.80, 0.45, metal_hint);
        vec3 F0 = mix(vec3(0.03), vec3(0.055) + 0.095 * albedo, metal_hint);

        // Subtle screen-space procedural micro-normal bump from texture luma
        float bump_fade = 1.0 - smoothstep(1600.0, 6500.0, cam_dist);
        float bump_str = (textured ? 0.24 : 0.0) * bump_fade;
        vec3 N = perturb_micro_normal(Ng, pos, luma, bump_str);

        vec3 lit_diff = max(baked, u.ambient_rgb);
        vec3 lit_spec = vec3(0.0);

        float baked_luma = dot(baked, vec3(0.299, 0.587, 0.114));

        uint nlights = min(u.light_count, 64u);
        for (uint i = 0u; i < nlights; ++i) {
            GpuLight L = lb.lights[i];
            if ((L.flags & LIGHT_ACTIVE) == 0u)
                continue;

            vec3 to_light = L.pos - pos;
            float dist = length(to_light);
            if (dist >= L.radius || dist < 0.001)
                continue;

            vec3 ldir = to_light / dist;
            float ndotl_g = max(dot(Ng, ldir), 0.0);
            float ndotl_b = max(dot(N, ldir), 0.0);
            // Smooth horizon guard prevents bump normal from illuminating backfacing walls
            float ndotl = ndotl_b * smoothstep(0.0, 0.12, ndotl_g + 0.03);

            bool is_fl = (L.flags & LIGHT_CAST_SHADOW) != 0u;

            // Smooth physical inverse-square-like falloff with clean zero at L.radius
            float norm_d = dist / L.radius;
            float win = clamp(1.0 - norm_d * norm_d, 0.0, 1.0);
            float atten = (win * win) / (1.0 + (is_fl ? 0.95 : 1.8) * norm_d * norm_d);

            if ((L.flags & LIGHT_SPOT) != 0u) {
                float spot_cos = dot(-ldir, normalize(L.dir));
                float cone = smoothstep(L.cos_outer, L.cos_inner, spot_cos);
                atten *= cone;
                if (is_fl) {
                    atten *= 0.40 + 0.60 * smoothstep(0.93, 1.0, spot_cos);
                    if ((u.flags & F_ENABLE_FOG) == 0u)
                        atten *= 0.42; // nearby viewmodel, outside the lamp housing
                }
                if (atten <= 0.0001)
                    continue;
            }

            if (is_fl) {
                float sh = ((u.flags & F_ENABLE_SHADOWS) != 0u && ndotl_g > 0.0)
                    ? sample_flashlight_shadow(v_shadow_coord, ndotl_g) : 1.0;
                float bounce = 0.016 * atten * (0.30 + 0.70 * ndotl_g);
                vec3 direct = L.color * (L.intensity * atten * sh);
                lit_diff += direct * ndotl + L.color * (L.intensity * bounce);

                if ((u.flags & F_ENABLE_SPECULAR) != 0u && sh > 0.01 && ndotl_g > 0.0) {
                    vec3 spec = eval_ggx_specular(N, V, ldir, roughness, F0);
                    lit_spec += direct * spec * u.specular_strength;
                }
            } else {
                // Original vertex lighting approximates room visibility.
                // Keep diffuse contribution small to avoid lighting it twice.
                float l_sum = max(L.color.r + L.color.g + L.color.b, 0.20);
                float color_match = dot(baked, L.color) / l_sum;
                float room_occ = smoothstep(0.02, 0.22, max(baked_luma * 0.85, color_match));
                if (room_occ <= 0.001)
                    continue;

                vec3 contrib = L.color * (L.intensity * atten * room_occ);
                // Subtle per-pixel micro-bump contrast (native baked already carries main diffuse)
                lit_diff += contrib * (ndotl * 0.22);

                if ((u.flags & F_ENABLE_SPECULAR) != 0u && ndotl_g > 0.0) {
                    vec3 spec = eval_ggx_specular(N, V, ldir, roughness, F0);
                    // Clear, natural reflections from blinking corridor lamps / emergency beacons / muzzle flashes
                    lit_spec += contrib * spec * (u.specular_strength * 1.45);
                }
            }
        }

        // Subtle grazing ambient Fresnel sheen on damp industrial surfaces lit by room lights
        if ((u.flags & F_ENABLE_SPECULAR) != 0u && baked_luma > 0.06) {
            float fresnel_graz = pow(1.0 - clamp(dot(N, V), 0.0, 1.0), 4.5);
            lit_spec += baked * F0 * (fresnel_graz * (1.0 - roughness) * u.specular_strength * 0.40);
        }

        vec3 combined = albedo * lit_diff + lit_spec;
        // Clean filmic highlight roll-off (preserves deep Auriga blacks, prevents harsh white clip)
        vec3 high = max(combined - 0.60, vec3(0.0));
        rgb = min(combined, vec3(0.60)) + 0.40 * high / (high + 0.40);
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
