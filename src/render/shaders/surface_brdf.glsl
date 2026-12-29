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
