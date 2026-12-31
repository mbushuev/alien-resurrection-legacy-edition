#version 450
// Operate in screen UV, before the HD overlay. No history or random taps.
#extension GL_GOOGLE_include_directive : require
#include "oled.glsl"
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_col;
layout(set = 2, binding = 0) uniform sampler2D streaks;
layout(set = 2, binding = 1) uniform sampler2D mid_light;
layout(set = 2, binding = 2) uniform sampler2D surface;
layout(set = 2, binding = 3) uniform sampler2D world_color;
layout(set = 3, binding = 0, std140) uniform Lens {
    vec4 rect;
    vec4 cam;
    vec4 enable; // inverse room fade distance (zero disables geometry), lens, pixel aspect correction, bounce
    vec4 world[3];
    vec4 fluid; // time, depth below surface in MAP units, lamp intensity, surface present
    vec4 wake[20];
} u;

float edge(vec2 p) {
    vec2 d = min(p, 1.0 - p);
    return smoothstep(0.0, 0.045, min(d.x, d.y));
}

#include "receiver_tap.glsl"

vec4 receiver(vec2 p) {
    vec2 page = u.rect.xy + u.rect.zw * p;
    vec2 d;
    vec4 r=receiver_tap(page,u.cam.zw,d);
    // The nearest depth belongs to the centre of its own texel. Evaluate
    // that plane at this tap, or grazing coplanar samples cast horizontal
    // bands of contact shadow as the projected grid passes a row.
    float plane = dot(r.xyz,vec3((page-u.cam.xy)/u.cam.zw,1));
    if (abs(plane)>0.001) r.w *= 1.0+clamp(dot(r.xy,d)/plane,-0.05,0.05);
    return r;
}

// Integrate a bounded near field in eight directions. Only the rise
// above the previous horizon occludes the receiver. A bright neighbour
// has to face the receiver to send any diffuse energy back to it.
vec3 contact(vec3 eye, vec3 n, float z, vec2 focal) {
    vec3 units = vec3(1.0, max(0.5,u.enable.z),1.0);
    vec3 normal = normalize(n/units);
    vec3 here = eye * (z*u.enable.x) * units;
    float blocked = 0.0;
    vec3 transfer = vec3(0);
    vec2 dir = vec2(0.980785,0.195090);
    // One world unit here is the 480-unit fog start. Keep at least a
    // texel between samples and cap the radius in close-up views.
    float radius = clamp(0.355/(z*u.enable.x),0.035,0.25);
    for (int i=0; i<8; ++i) {
        float horizon = 0.0;
        for (int j=0; j<3; ++j) {
            float step_len = (j==0 ? 0.13 : (j==1 ? 0.43 : 0.95))*radius;
            vec2 shift = dir*step_len/units.xy;
            vec2 p = v_uv + shift*focal;
            float valid = edge(p);
            if (valid <= 0.0) continue;
            vec4 r = receiver(p);
            if (r.w <= 0.0 || dot(r.xyz,r.xyz) < 0.001) continue;
            vec3 other = (eye+vec3(shift,0.0)) * (r.w*u.enable.x) * units;
            vec3 delta = other-here;
            float distance2 = max(1e-8,dot(delta,delta));
            vec3 toward = delta*inversesqrt(distance2);
            float cosine = clamp(dot(normal,toward)-0.055,0.0,1.0);
            float angle = max(0.0,cosine-horizon);
            float range_weight = (1.0-smoothstep(0.004,0.158,distance2))*valid;
            blocked += angle*range_weight*(1.0-smoothstep(0.003,0.055,distance2));
            horizon = max(horizon,cosine*range_weight);
            if (angle > 0.0 && range_weight > 0.0 && u.enable.w > 0.0) {
                vec3 back = normalize(r.xyz/units);
                if (dot(back,other)>0) back = -back;
                float exchange = max(0.0,-dot(back,toward))*angle*range_weight;
                vec3 diffuse = textureLod(world_color,(u.rect.xy+u.rect.zw*p)/vec2(384,240),0).rgb;
                vec3 radiance = textureLod(mid_light,p,0.0).rgb;
                transfer += exchange*(diffuse*diffuse*0.95 + radiance*0.65);
            }
        }
        dir = mat2(0.707107,0.707107,-0.707107,0.707107)*dir;
    }
    vec4 scene = textureLod(world_color,(u.rect.xy+u.rect.zw*v_uv)/vec2(384,240),0);
    float pigment = max(0.0,2.0*scene.a-1.0);
    vec3 ambient = scene.rgb;
    // Do not crush black trim. Occlusion removes a share of the
    // underlying illumination and can never subtract a constant grey.
    vec3 occlusion = min(ambient*0.60,vec3(0.22)) * min(1.0,blocked*0.56*LAB_AO);
    // Vertex-lit dark recesses already contain baked shading. Fade the
    // contact term there, without changing the additive diffuse transport.
    occlusion*=smoothstep(.032,.20,max(ambient.r,max(ambient.g,ambient.b)));
    vec3 pedestal = ambient + 0.04;
    vec3 bounced = (0.30*pigment) * transfer / (1.0+transfer);
    return sqrt(pedestal*pedestal+bounced) - pedestal - occlusion;
}


vec3 indirect() {
    vec4 s = receiver(v_uv);
    float finish = length(s.xyz);
    if (s.w <= 0.0 || finish < 0.1) return vec3(0);
    vec3 n = s.xyz / finish;
    vec2 center = (u.cam.xy - u.rect.xy) / u.rect.zw;
    vec2 focal = u.cam.zw / u.rect.zw;
    vec3 eye = vec3((v_uv - center) / focal, 1.0);
    if (dot(n,eye) > 0.0) n = -n;
    // At grazing angles a pixel may span several floor panels. Fade
    // before contact taps become under-sampled.
    float range = s.w * length(eye) * u.enable.x;
    float nv = abs(dot(normalize(eye), n));
    float valid = (1.0 - smoothstep(1.15, 2.75, range)) * smoothstep(0.045, 0.19, nv);
    if (valid <= 0.0) return vec3(0);
    return contact(eye,n,s.w,focal) * valid;
}

// Compact cores drive a narrow horizontal diffraction streak. Remove
// broad areas such as the torch footprint or a uniformly white wall.
vec3 flare() {
    // The horizontal prefilter is wider than the spacing between taps.
    // Avoid dotted trails on subpixel lamps, even when panning slowly.
    vec4 energy = vec4(0.0);
    for (int i = -8; i <= 8; ++i) {
        float t = float(i) / 8.0;
        vec2 p = v_uv + vec2(t*0.089,0.0);
        float envelope = exp2(-6.0*t*t) * (1.0-smoothstep(.7,1.0,abs(t)));
        vec4 source = textureLod(streaks, p, 0.0);
        energy += source * (0.19 * envelope * edge(p));
    }
    // Lift small bright sources above the display quantisation floor
    // without letting a large bank of lights wash out the whole row.
    // A continuous knee lets subpixel lights enter and leave the
    // streak without switching an entire horizontal line on at once.
    float focus = energy.a / (energy.a + 0.012);
    // A coating changes the transmission of each channel. A lamp retains
    // its own colour, and black input never creates coloured light.
    return energy.rgb * vec3(.60,.79,1.) * (2.95 * focus / (1.0 + energy.a * 16.0));
}

#define SECTION_PATH
#define WAKE_LIST u.wake
#include "water.glsl"

// Carry the two water slopes in the unused FP16 lens channel. Integers
// up to 1024 are exact. Zero marks a dry pixel. The display pass gathers
// four codes before filtering, so no colour channel loses precision.
float water_slope() {
    vec4 r=receiver(v_uv);
    if (dot(r.xyz,r.xyz)<1.56 || r.w<=0.) return 0.;
    vec2 page=u.rect.xy+u.rect.zw*v_uv;
    vec4 p=vec4(vec3((page-u.cam.xy)/u.cam.zw,1.)*r.w,1.);
    vec2 xz=vec2(dot(u.world[0],p),dot(u.world[2],p));
    float farSheet=smoothstep(1.,28.,length(vec3(dot(u.world[0].xyz,p.xyz),
        dot(u.world[1].xyz,p.xyz),dot(u.world[2].xyz,p.xyz))));
    vec3 wave=interface_waves(xz,u.fluid.x);
    vec3 ripple=disturbance(vec3(xz.x,dot(u.world[1],p),xz.y),wave);
    vec2 slope=(wave.xy+ripple.xy)*farSheet;
    vec2 across=normalize(vec2(u.world[0].x,u.world[2].x)+vec2(.00001,0));
    vec2 offset=vec2(dot(across,slope),dot(vec2(-across.y,across.x),slope));
    vec2 code=round(clamp(offset*99.+15.,0.,30.));
    return 1.+dot(code,vec2(1.,32.));
}

// A bubble is a thin, curved interface. Its rim catches more light
// than the centre. The upper arc and the weaker return from the lower
// wall share the same projected radius and subpixel coverage.
float bubble(vec3 delta,vec3 dir,vec3 right,vec3 up,float radius,float limit,float farT) {
    float t=dot(delta,dir);
    if(t<5. || t>=min(limit,farT)) return 0.;
    vec2 p=vec2(dot(delta,right),dot(delta,up));
    p.y*=1.+.09*radius;
    // Fine entrained air, never lens-sized circles as the eye
    // crosses a pocket. Fade out above the resolved angular size.
    float angular=radius/t;
    if(angular>=.009) return 0.;
    float aa=max(.028,t*.00124);
    float outer=radius+aa;
    if(dot(p,p)>outer*outer) return 0.;
    float d=length(p);
    float rim=1.-smoothstep(.0,aa+.19*radius,abs(d-.81*radius));
    float top=1.-smoothstep(.0,aa+.42*radius,length(p-radius*vec2(-.24,.54)));
    float sub=1.-smoothstep(.0,aa+.38*radius,length(p-radius*vec2(.17,-.62)));
    float fade=smoothstep(11.,44.,t)*(1.-smoothstep(.60*farT,farT,t));
    fade*=(1.-smoothstep(.0045,.009,angular))*smoothstep(0.,radius*2.,limit-t)*min(1.,radius*radius/(aa*aa));
    return fade*(.37*rim+.94*top+.25*sub);
}

// Two rising currents with distinct drift and buoyancy. Each air pocket
// trails smaller beads. Reject the whole cluster before the expensive
// wobble and shading, and stop at the actual receiver, including water.
vec3 bubbles() {
    vec4 r=receiver(v_uv);
    if (r.w<=0.) return vec3(0);
    vec2 page=u.rect.xy+u.rect.zw*v_uv;
    vec3 view=vec3((page-u.cam.xy)/u.cam.zw,1)*r.w;
    mat3 basis=transpose(mat3(u.world[0].xyz,u.world[1].xyz,u.world[2].xyz));
    vec3 world=basis*view;
    vec3 eye=vec3(u.world[0].w,u.world[1].w,u.world[2].w);
    float limit=length(world);
    vec3 dir=world/max(.001,limit);
    // A receiver may be on the other side of the sheet, or its
    // near-clipped water quad may be absent. Never spawn air above it.
    if (dir.y>0.) limit=min(limit,u.fluid.y/dir.y);
    if (limit<=5.) return vec3(0.);
    vec3 right=normalize(vec3(dir.z,0,-dir.x)+vec3(.00001,0,0));
    vec3 up=cross(dir,right);
    vec3 inv=1./mix(dir,vec3(.00001),lessThan(abs(dir),vec3(.00001)));
    float total=0.;
    for(int k=0;k<2;k++) {
        float cell=k==0 ? 24. : 43.;
        float farT=cell*3.9;
        vec3 current=k==0 ? vec3(1.7,14.,-2.4) : vec3(3.2,26.,-.8);
        vec3 org=eye-current*u.fluid.x+float(k)*115.4;
        vec3 id=floor(org/cell);
        vec3 next=((id+step(vec3(0),dir))*cell-org)*inv;
        for(int j=0;j<8;j++) {
            vec3 h=fract(id*vec3(.1031,.1030,.0973));
            h+=dot(h,h.yxz+33.33);
            vec3 seed=fract((h.xxy+h.yxx)*h.zyx);
            vec3 delta=(id+.23+.54*seed)*cell-org;
            vec3 miss=delta-dot(delta,dir)*dir;
            if(dot(miss,miss)<.055*cell*cell) {
                vec2 drift=sin(seed.xy*32.+u.fluid.x*(vec2(1.45,1.1)+seed.zy*.92));
                delta.xz+=.046*cell*drift;
                delta.y+=.024*cell*drift.y;
                // Let rising pockets alternate with relatively quiet gaps.
                // Vary the number of beads without growing their angular cap.
                float plume=.5+.5*sin(.82*id.x+.59*id.z+.24*id.y);
                float radius=cell*mix(.0057,.014,seed.x*seed.x);
                total+=bubble(delta,dir,right,up,radius,limit,farT);
                if(seed.y>=.62-.52*plume) {
                    vec3 tail=vec3((seed.z-.5)*.16,-.08-.059*seed.x,(seed.y-.5)*.14);
                    tail.xz-=.032*drift;
                    total+=bubble(delta+cell*tail,dir,right,up,radius*.67,limit,farT);
                    if(seed.z>.62-.46*plume) {
                        tail.xz=-tail.zx;
                        tail.y*=.53+.14*drift.x;
                        total+=bubble(delta+cell*tail,dir,right,up,radius*.59,limit,farT);
                    }
                }
            }
            float stepT=min(next.x,min(next.y,next.z));
            if(stepT>min(limit,farT)) break;
            vec3 axis=step(next,vec3(stepT));
            id+=axis*sign(inv);
            next+=axis*abs(inv)*cell;
        }
    }
    float beam=1.-smoothstep(.03,.47,length((v_uv-.5)*vec2(1.6,1)));
    vec3 sky=textureLod(world_color,page/vec2(384,240),0).rgb;
    vec3 light=vec3(.125,.185,.20)+min(.43,.39*u.fluid.z)*beam*vec3(.81,.94,1.)
               +.31*min(sky,vec3(.71));
    return light*total/(1.+.29*total)*smoothstep(0.,6.,u.fluid.y);
}

void main() {
    vec3 bounce = u.enable.x > 0.0 ? indirect() : vec3(0);
    vec3 streak = u.enable.y > 0.0 ? flare() : vec3(0);
    if (u.fluid.y>0.) bounce+=bubbles();
    o_col = vec4(bounce + streak, u.fluid.w>0. ? water_slope() : 0.);
}
