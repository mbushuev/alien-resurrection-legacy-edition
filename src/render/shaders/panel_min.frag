#version 450
layout(location=0) out float lower;
layout(set=2,binding=0) uniform sampler2D shadowmap;
void main() {
    // Each 8x8 block needs four guard texels on every side. Crossing
    // a tile boundary can only make this reverse-Z minimum smaller.
    vec2 base=floor(gl_FragCoord.xy)*8.;
    vec2 stepUV=1./vec2(textureSize(shadowmap,0));
    vec4 z=vec4(1);
    for (int y=-3;y<12;y+=2)
        for(int x=-3;x<12;x+=2)
            z=min(z,textureGather(shadowmap,(base+vec2(x,y))*stepUV));
    lower=min(min(z.x,z.y),min(z.z,z.w));
}
