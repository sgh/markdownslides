// The slide's content and blurred copies of it, for the effects.
bool fx(int bit) { return (u_fx & (1 << bit)) != 0; }
vec4 content(vec2 uv) { return texture(u_content, uv); }
// One mip level with cubic B-spline filtering (four bilinear taps): plain linear filtering of a
// coarse level shows its texels as soft squares, which a strong glow makes plain to see.
vec4 bspline_level(vec2 uv, float level) {
    vec2 size = vec2(textureSize(u_content, int(level)));
    vec2 st = uv * size - 0.5;
    vec2 i = floor(st);
    vec2 f = st - i;
    vec2 f2 = f * f;
    vec2 f3 = f2 * f;
    vec2 w0 = (1.0 - 3.0 * f + 3.0 * f2 - f3) / 6.0;
    vec2 w1 = (4.0 - 6.0 * f2 + 3.0 * f3) / 6.0;
    vec2 w2 = (1.0 + 3.0 * f + 3.0 * f2 - 3.0 * f3) / 6.0;
    vec2 w3 = f3 / 6.0;
    vec2 g0 = w0 + w1;
    vec2 g1 = w2 + w3;
    vec2 h0 = (i - 0.5 + w1 / g0) / size;
    vec2 h1 = (i + 1.5 + w3 / g1) / size;
    return g0.y * (g0.x * textureLod(u_content, vec2(h0.x, h0.y), level) +
                   g1.x * textureLod(u_content, vec2(h1.x, h0.y), level)) +
           g1.y * (g0.x * textureLod(u_content, vec2(h0.x, h1.y), level) +
                   g1.x * textureLod(u_content, vec2(h1.x, h1.y), level));
}
// Blur levels that look the same at any window size: add this to a level chosen for a slide
// 1200 pixels high (text scales with the window, so a blur of fixed pixels would not).
float size_lod() {
    return log2(max(u_size.y / u_res, 1.0) / 1200.0);
}
// The content blurred: mip level `lod` (fractional: between two levels), smoothly filtered.
vec4 blurred(vec2 uv, float lod) {
    float top = u_top_level;
    lod = clamp(lod + log2(u_res), 0.0, top);  // levels are counted at full scale
    float l0 = floor(lod);
    float l1 = min(l0 + 1.0, top);
    return mix(bspline_level(uv, l0), bspline_level(uv, l1), lod - l0);
}

// The content blurred like blurred(uv, lod), but steady when the content moves: one coarse mip
// level sampled at a point shifts its weight from texel to texel as text slides across the
// texel grid, which makes a glow on moving text (a crawl, a marquee) pulse. Here seven samples of
// a level finer (texels half the size), the centre and a ring, cover the same width. Each is
// B-spline filtered (bspline_level): bilinear samples of the box-filtered levels show their texel
// edges as faint seams and squares around text, which a strong glow makes plain to see.
vec4 steady_blurred(vec2 uv, float lod) {
    float top = u_top_level;
    float l = clamp(lod + log2(u_res), 0.0, top);
    float fine = floor(max(l - 1.0, 0.0));
    // Radius of the ring in texture coordinates: about the blur width of level l.
    vec2 r = 0.6 * exp2(l) / vec2(textureSize(u_content, 0));
    vec4 sum = bspline_level(uv, fine);
    for (int i = 0; i < 6; ++i) {
        float a = float(i) * 1.047198;
        sum += bspline_level(uv + vec2(cos(a), sin(a)) * r, fine);
    }
    return sum / 7.0;
}
