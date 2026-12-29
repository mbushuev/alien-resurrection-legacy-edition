// Working primaries are Rec.709 / D65. The game artwork is display-referred.
// Scene-linear radiance uses paper white = 1, final linear display RGB uses cd/m².
float max3(vec3 c) { return max(c.r,max(c.g,c.b)); }
vec3 sane(vec3 c) {
    // NaN fails the ordered comparison. Never pass invalid values to pow.
    return mix(vec3(0),min(c,vec3(65504.0)),greaterThanEqual(c,vec3(0)));
}
vec3 linear_srgb(vec3 x) {
    x=sane(x);
    return mix(x/12.92,pow((x+0.055)/1.055,vec3(2.4)),greaterThan(x,vec3(0.04045)));
}
vec3 encode_srgb(vec3 x) {
    return mix(12.92*x,1.055*pow(max(x,vec3(0)),vec3(1.0/2.4))-0.055,greaterThan(x,vec3(0.0031308)));
}
// Compress just the top of the native page for transport. The page shares
// its format with uploaded PSX textures, CLUTs and movies. Preserve low
// codes, anchor the peak and keep a common scale for saturated fixtures.
vec3 pack_light(vec3 c) {
    float p=max3(c), d=max(0.0,p-0.6);
    return c*((min(p,0.6)+0.4*d/(0.4+d))/max(p,1e-7));
}
vec3 unpack_light(vec3 c) {
    float p=max3(c), d=clamp(p-0.6,0.0,0.36);
    return c*((min(p,0.6)+0.4*d/(0.4-d))/max(p,1e-7));
}
vec3 roll_peak(vec3 c,float peak,float start) {
    float p=max3(c), over=max(0.0,p-start);
    float q=min(p,start)+(peak-start)*over/(peak-start+over);
    return c*(q/max(p,1e-8));
}
// SMPTE ST 2084 absolute transfer, normalized to 10000 nits.
vec3 pq2020(vec3 nits) {
    const mat3 to2020=mat3(0.627404,0.069097,0.016391,
                           0.329283,0.919540,0.088013,
                           0.043313,0.011363,0.895596);
    vec3 y=pow(clamp((to2020*nits)/10000.0,0.0,1.0),vec3(2610.0/16384.0));
    return pow((3424.0/4096.0+(2413.0/128.0)*y)/(1.0+(2392.0/128.0)*y),vec3(2523.0/32.0));
}
