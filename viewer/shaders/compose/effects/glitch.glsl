// glitch: shifted slices and a colour split. The content as the glitch samples it.
vec4 glitch_sample(vec2 uv, vec2 cuv) {
    float I = u_fx_intensity;
    float band = floor(uv.y * u_p[23]);
    float tick = floor(u_glitch_t * 7.0);
    float g = step(0.9, hash(vec2(band, tick)));
    float off = (hash(vec2(band, tick + 3.0)) - 0.5) * 0.07 * u_p[20] * g * I;
    // amount scales the whole glitch (0 = none); split is the colour fringe's share of it
    float ca = (0.0015 + 0.005 * g) * u_p[22] * u_p[20] * I;
    vec4 r = content(cuv + vec2(off + ca, 0.0));
    vec4 gg = content(cuv + vec2(off, 0.0));
    vec4 b = content(cuv + vec2(off - ca, 0.0));
    return vec4(r.r, gg.g, b.b, max(max(r.a, gg.a), b.a));
}
