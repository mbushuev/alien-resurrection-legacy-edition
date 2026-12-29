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

float sample_flashlight_shadow(vec4 sc, vec3 Ng, vec3 ray, vec3 axis, float lensRadius, bool trim) {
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
        float coverage = 0.0;
        for (int i=0; i<4; ++i) {
            vec2 off = vec2((i&1)!=0 ? 1.65 : -1.65, (i&2)!=0 ? 1.65 : -1.65);
            vec4 g = blockers(beam_depths(st+off),st,off,z,slope);
            // Track coverage separately. A lit tap is not a blocker
            // sitting at the receiver.
            coverage += 1.0-filtered_visibility(g,st+off);
            vec4 rel = clamp(g/q,vec4(0),vec4(2.0));
            vec2 f = fract(st+off);
            sum += mix(mix(rel.w,rel.z,f.x),mix(rel.x,rel.y,f.x),f.y);
        }
        // Lens and receiver depth must be expressed in the same units.
        // Reverse-Z residual / q = (receiver - blocker) / blocker.
        // Limit the sparse outer ring to a four-texel footprint.
        float radius = (lensRadius / (du * sc.w)) * (sum / max(coverage,0.50));
        float width = radius / (radius+3.65);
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
