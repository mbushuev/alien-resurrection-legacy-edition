#version 450
layout(location=0) in vec2 uv;
layout(location=1) flat in uvec2 coverage;
void main() {
    ivec2 p=ivec2(clamp(floor(uv*8.0),0.0,7.0));
    int k=p.y*8+p.x;
    if (((coverage[k>>5]>>(k&31))&1u)==0u) discard;
}
