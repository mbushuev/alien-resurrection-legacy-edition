#version 450
layout(set=2,binding=0) uniform sampler2DMS colour;
layout(location=0) out vec4 resolved;

void main() {
    ivec2 p=ivec2(gl_FragCoord.xy);
    vec4 a=texelFetch(colour,p,0)+texelFetch(colour,p,1);
    // One cached pipeline serves both sample counts after live switches.
    if (textureSamples(colour) == 2) {
        resolved = 0.5 * a;
        return;
    }
    vec4 b=texelFetch(colour,p,2)+texelFetch(colour,p,3);
    resolved=0.25*(a+b);
}
