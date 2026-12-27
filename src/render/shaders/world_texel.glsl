// Shared native PS1 lookup for colour and shadow passes. Texture windows,
// paletted cutouts and the STP bit must agree on both sides of a grate.
uint world_texel(sampler2D vram, vec2 v_uv, uvec4 v_info, float scale) {
    uint tpage = v_info.x & 0x1FFu;
    uvec2 uv = uvec2(ivec2(floor(v_uv))) & 0xFFu;
    uint tw = v_info.z;
    uint mx = tw & 31u, my = (tw >> 5) & 31u, ox = (tw >> 10) & 31u, oy = (tw >> 15) & 31u;
    uv.x = (uv.x & ~(mx * 8u)) | ((ox & mx) * 8u);
    uv.y = (uv.y & ~(my * 8u)) | ((oy & my) * 8u);
    uint tx = (tpage & 15u) * 64u, ty = ((tpage >> 4) & 1u) * 256u;
    uint depth = (tpage >> 7) & 3u;
    uint clut = v_info.y;
    uint cx = (clut & 63u) * 16u, cy = (clut >> 6) & 511u;
    uint texel;
    if (depth == 0u) {
        uint w = vram16(vram, uvec2(tx + uv.x / 4u, ty + uv.y), scale);
        texel = vram16(vram, uvec2(cx + ((w >> ((uv.x & 3u) * 4u)) & 15u), cy), scale);
    } else if (depth == 1u) {
        uint w = vram16(vram, uvec2(tx + uv.x / 2u, ty + uv.y), scale);
        texel = vram16(vram, uvec2(cx + ((w >> ((uv.x & 1u) * 8u)) & 255u), cy), scale);
    } else {
        texel = vram16(vram, uvec2(tx + uv.x, ty + uv.y), scale);
    }
    return texel;
}
