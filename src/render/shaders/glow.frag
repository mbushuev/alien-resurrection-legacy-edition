#version 450
// First reduce the visible PSX display, then blur the energy in three octaves.
// Clamp every tap to this page. Adjacent VRAM includes the other framebuffer.
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_col;
layout(set = 2, binding = 0) uniform sampler2D src;
layout(set = 2, binding = 1) uniform sampler2D surface;
layout(set = 2, binding = 2) uniform sampler2D world_color;
layout(set = 3, binding = 0, std140) uniform Params {
    vec4 rect;
    vec4 page;
} u;

void main() {
    vec2 size = vec2(textureSize(src, 0));
    vec4 sum = vec4(0);
    if (u.rect.z < 0.0) {
        // Decouple the width of the horizontal kernel from the height
        // of a highlight. Suppress large uniform pools of reflected light.
        float broad = texture(surface, v_uv).a;
        vec4 seed = vec4(0);
        for (int i = -6; i <= 6; ++i) {
            vec2 p = v_uv + vec2(float(i)*1.5, 0.0)/size;
            float weight = 7.0 - abs(float(i));
            // Carry the source chromaticity alongside the highlight mask.
            vec4 core = texture(src,p);
            vec4 up = texture(src,p+vec2(0,1.3)/size);
            vec4 down = texture(src,p-vec2(0,1.3)/size);
            seed += weight * (core.a * vec4(core.rgb,1.0) +
                              0.23 * (up.a * vec4(up.rgb,1.0) + down.a * vec4(down.rgb,1.0)));
        }
        // A wall or a white-hot flame has a much larger footprint than
        // a lamp. Reject its edges as well as its centre.
        vec2 d = vec2(6.0) / size;
        float surround = max(max(texture(surface, v_uv + d).a, texture(surface, v_uv - d).a),
                             max(texture(surface, v_uv + vec2(d.x,-d.y)).a,
                                 texture(surface, v_uv + vec2(-d.x,d.y)).a));
        float compact = (1.0 - smoothstep(0.10, 0.36, broad)) *
                        (1.0 - smoothstep(0.20, 0.57, surround));
        float energy = max(0.0,seed.a/49.0 - 1.12*broad) * compact;
        sum = vec4(seed.rgb/max(0.0001,seed.a),1.0)*energy;
    } else if (u.rect.z > 0.0) {
        vec2 center = u.rect.xy + v_uv * u.rect.zw;
        vec2 step_px = u.rect.zw / vec2(384.0, 216.0) / 3.0;
        for (int j = -1; j <= 1; ++j)
            for (int i = -1; i <= 1; ++i) {
                vec2 p = clamp(center + vec2(i,j) * step_px,
                               u.rect.xy + 0.5, u.rect.xy + u.rect.zw - 0.5);
                vec3 c = texture(src, p / size).rgb;
                // Continue the world through the viewmodel. Never blur a
                // black cutout or turn the gun itself into a light source.
                float covered = 0.0, prelit = 1.0;
                if (u.page.z != 0.0) {
                    vec2 q = (u.page.xy + (p-u.rect.xy) * abs(u.page.zw) / u.rect.zw) / vec2(384.0,240.0);
                    if (u.page.w>0.0) covered = textureLod(surface, q, 0.0).r;
                    vec4 world = textureLod(world_color, q, 0.0);
                    if (world.a>0.0) prelit=smoothstep(0.36,0.68,dot(world.rgb,vec3(0.32,0.56,0.12)));
                    if (covered > 0.0) {
                        // Alpha now stores pigment in [0.5,1] on valid surfaces.
                        c = mix(c, world.rgb, covered * min(1.0,2.0*world.a));
                    }
                }
                // Keep the title's upper and lower strips out of the
                // optical pyramid, including the luminous logo.
                if (u.page.z<0.0) c*=smoothstep(0.27,0.30,min(v_uv.y,1.0-v_uv.y));
                float peak = max(c.r, max(c.g,c.b));
                // The blue coating catches hot luminous cores, not all
                // saturated paint. Preserve this signal through the pyramid.
                float energy = dot(c, vec3(0.32, 0.56, 0.12));
                float neutral = 1.0 - smoothstep(0.055, 0.19, max(c.r, c.g) - c.b);
                float core = smoothstep(0.765, 0.945, energy) * smoothstep(0.82, 0.96, peak) * neutral * prelit * (1.0 - covered);
                // A soft knee based on brightness instead of max-RGB alone.
                // Keep saturated filaments, without a wide halo on midtone paint.
                float key = mix(energy,peak,0.62);
                float bright = smoothstep(0.27,0.79,key);
                sum += vec4(c * bright, core);
            }
        sum /= 9.0;
    } else {
        for (int j = -1; j <= 1; ++j)
            for (int i = -1; i <= 1; ++i) {
                vec2 p = v_uv + vec2(i,j) * (5.0/3.0) / size;
                // At a 2:1 reduction these bilinear taps approximate the
                // separable [1 5 10 10 5 1] / 32 kernel on the source.
                float w = (i == 0 ? 0.625 : 0.1875) * (j == 0 ? 0.625 : 0.1875);
                sum += texture(src, clamp(p, 0.5 / size, 1.0 - 0.5 / size)) * w;
            }
    }
    o_col = sum;
}
