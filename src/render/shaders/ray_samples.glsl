// Stratify both dimensions over a 4x4 neighbourhood. A different
// scramble per block breaks the long beats between the projection
// grid and the old single scalar screen hash (especially seed*13).
vec2 ray_samples(ivec2 pixel, float phase) {
    uvec2 p=uvec2(pixel);
    uint h=(p.x>>2)*0x9e3779b9u ^ (p.y>>2)*0x85ebca6bu;
    h=(h^(h>>16))*0x7feb352du;
    h^=h>>15;
    uint a=(p.x&1u)*8u+(p.y&1u)*4u+(p.x&2u)+(p.y>>1&1u);
    uint b=(a&1u)*8u+(a&2u)*2u+(a&4u)/2u+(a>>3);
    vec2 sample2=(vec2(a,b)+0.5)/16.0;
    vec2 shift=vec2(h&65535u,h>>16)/65536.0;
    return fract(sample2+shift+phase*vec2(0.75487766,0.56984029));
}
