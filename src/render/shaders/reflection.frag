#version 450
// Painted light fixtures often have no dynamic light node. Their
// positions come from the texture footprint on the original triangles.
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_col;
layout(set = 2, binding = 0) uniform sampler2D surface;
struct Panel {
    vec4 center_size;
    vec4 color_age;
};
layout(set = 3, binding = 0, std140) uniform Lights {
    vec4 rect;
    vec4 cam;
    float inv_fade; float count; vec2 pad;
    Panel lamps[16];
} u;

void main() {
    o_col = vec4(0);
    vec2 page = u.rect.xy + v_uv * u.rect.zw;
    vec4 s = textureLod(surface, page / vec2(384,240), 0.0);
    float finish = length(s.xyz);
    if (s.w <= 0.0 || finish <= 0.255) return;
    vec3 n = s.xyz / finish;
    vec3 eye = vec3((page - u.cam.xy) / u.cam.zw, 1.0);
    if (dot(n,eye) > 0) n = -n;
    float nv = -dot(eye,n) / length(eye);
    float coat = smoothstep(0.255,0.64,finish);
    float range = s.w * length(eye) * u.inv_fade;
    float valid = (1.0 - smoothstep(1.6,4.0,range)) * smoothstep(0.015,0.06,nv);
    if (valid <= 0.0) return;

    vec2 samples = vec2(textureSize(surface,0)) / vec2(384.0,240.0);
    vec2 offset = (0.5 - fract(page * samples)) / (samples * u.cam.zw);
    float z = s.w * (1.0 + clamp(dot(n.xy,offset) / dot(n,eye), -0.05, 0.05));
    vec3 pos = eye*z;
    vec3 ray = reflect(normalize(eye),n);
    vec3 sum = vec3(0);
    for (int i = 0; i < int(u.count); ++i) {
        Panel light = u.lamps[i];
        vec3 delta = light.center_size.xyz - pos;
        float projected = dot(delta,ray);
        float extent = light.center_size.w;
        float facing = dot(n,delta);
        if (projected <= 0.0 || facing <= 0.0) continue;
        vec3 miss = delta - projected*ray;
        float width = extent*0.57 + projected*mix(0.065,0.032,coat);
        float q = dot(miss,miss) / (width*width);
        float lobe = 1.0 / (1.0 + q * (2.0 + q));
        float distance_fade = 1.0 - smoothstep(1.4,3.8,projected*u.inv_fade);
        float weight = smoothstep(0.0,extent*0.65,facing) * smoothstep(0.0,0.85,light.color_age.w);
        weight *= extent / (extent + 0.055*projected);
        sum += light.color_age.rgb * (weight*lobe*distance_fade);
    }
    float fresnel = 0.16 + 0.84 * (1.0-nv) * (1.0-nv);
    sum *= 0.68 * valid * fresnel * coat;
    o_col = vec4(sum / (1.0 + 2.2 * max(sum.r,max(sum.g,sum.b))), z);
}
