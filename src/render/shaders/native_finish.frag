#version 450
layout(location=0) in vec2 uv;
layout(location=0) out vec4 color;
layout(set=2,binding=0) uniform sampler2D graded;
layout(set=2,binding=1) uniform sampler2D plain;
layout(set=3,binding=0) uniform Split {vec4 cut;} u;
void main(){
    vec3 result=gl_FragCoord.x<u.cut.x?texture(plain,uv).rgb:texture(graded,uv).rgb;
    // Edge-directed subpixel smoothing only on the enhanced side. Keep the
    // planar reflection's small ripples and high frequency material signal.
    if(gl_FragCoord.x>=u.cut.x) {
        vec2 px=1./vec2(textureSize(graded,0));
        vec3 w=vec3(.299,.587,.114);
        float a=dot(texture(graded,uv+px*vec2(-1,-1)).rgb,w);
        float b=dot(texture(graded,uv+px*vec2(1,-1)).rgb,w);
        float c=dot(texture(graded,uv+px*vec2(-1,1)).rgb,w);
        float d=dot(texture(graded,uv+px).rgb,w);
        float hi=max(max(a,b),max(c,d)),lo=min(min(a,b),min(c,d));
        if(hi-lo>max(.07,.19*hi)){
            vec2 dir=vec2(c+d-a-b,a+c-b-d);
            dir=clamp(dir/(min(abs(dir.x),abs(dir.y))+.072),vec2(-5),vec2(5))*px;
            vec3 inner=.5*(texture(graded,uv-dir*.167).rgb+texture(graded,uv+dir*.167).rgb);
            vec3 outer=inner*.5+.25*(texture(graded,uv-dir*.5).rgb+texture(graded,uv+dir*.5).rgb);
            float l=dot(outer,w);
            result=mix(result,(l<lo||l>hi)?inner:outer,.73);
        }
    }
    if(u.cut.x>0. && abs(gl_FragCoord.x-u.cut.x)<1.)result=vec3(.91,.85,.63);
    color=vec4(result*u.cut.y,1);
}
