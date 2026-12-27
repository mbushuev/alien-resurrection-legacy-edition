// The depth and the subpixel correction must refer to exactly the
// same texel. At a 4:3 grid ratio every third tap lies on a texel edge.
// A nearest sampler can round up where fract() rounds down, shifting
// the reconstructed surface behind itself for an entire row.
vec4 receiver_tap(vec2 page, vec2 focal, out vec2 shift) {
    ivec2 size=textureSize(surface,0);
    vec2 scale=vec2(size)/vec2(384,240);
    vec2 coord=page*scale;
    ivec2 pixel=clamp(ivec2(floor(coord+0.0001)),ivec2(0),size-1);
    shift=(vec2(pixel)+0.5-coord)/(scale*focal);
    return texelFetch(surface,pixel,0);
}
