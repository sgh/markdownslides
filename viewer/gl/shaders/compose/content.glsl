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
// texel grid, which makes a glow on moving text (a crawl, a marquee) pulse. Here nine samples of
// a level 1.5 finer (texels about a third the size), the centre and a ring, cover the same width.
vec4 steady_blurred(vec2 uv, float lod) {
    float top = u_top_level;
    float l = clamp(lod + log2(u_res), 0.0, top);
    float fine = max(l - 2.0, 0.0);
    // Radius of the outer ring in texture coordinates: about the blur width of level l.
    vec2 r = 0.9 * exp2(l) / vec2(textureSize(u_content, 0));
    // The centre, 6 samples at half the radius and 10 on the rim, weighted like a Gaussian.
    vec4 sum = textureLod(u_content, uv, fine);
    float total = 1.0;
    for (int i = 0; i < 6; ++i) {
        float a = float(i) * 1.047198;
        sum += textureLod(u_content, uv + vec2(cos(a), sin(a)) * r * 0.5, fine) * 0.72;
    }
    total += 6.0 * 0.72;
    for (int i = 0; i < 10; ++i) {
        float a = float(i) * 0.628319 + 0.314159;
        sum += textureLod(u_content, uv + vec2(cos(a), sin(a)) * r, fine) * 0.28;
    }
    total += 10.0 * 0.28;
    return sum / total;
}
