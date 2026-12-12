// transition: matrix (13): digital rain.
vec4 transition_matrix(vec2 uv, vec4 a, vec4 c, float p, float aspect) {
    // Digital rain: columns of flickering glyphs fall at their own pace. Behind each
    // column's white-hot head the new slide appears, under a green trail that fades.
    float chh = u_px.y / 44.0;                    // glyph cell, in pixels
    vec2 cell = vec2(chh * 0.66, chh);
    vec2 q = vec2(uv.x * u_px.x, (1.0 - uv.y) * u_px.y) / cell;  // cells, from the top
    vec2 id = floor(q);
    float h = hash(vec2(id.x, u_seed));
    float rows = u_px.y / chh;
    float head = floor((u_p * (1.5 + h) - h * 0.5) * rows);  // the head's row
    float d = head - id.y;                        // rows behind the head (< 0: not yet)
    float shown = step(0.0, d);
    float fade = 1.0 - smoothstep(0.75, 1.0, u_p);
    float trail = shown * exp(-d / 3.5) * fade;
    // A glyph: a 5x7 dot pattern, mirrored half the time, changing now and then.
    vec2 f = (fract(q) - vec2(0.12, 0.1)) / vec2(0.76, 0.8);
    vec2 sub = floor(f * vec2(5.0, 7.0));
    float inside = step(0.0, f.x) * step(f.x, 0.999) * step(0.0, f.y) * step(f.y, 0.999);
    float tick = floor(u_p * 18.0 + hash(id + u_seed) * 7.0);
    if (hash(id + tick + 1.7) > 0.5) sub.x = min(sub.x, 4.0 - sub.x);
    float on = step(0.55, hash(sub * 1.31 + id * vec2(5.3, 7.7) + tick * 2.9 + u_seed)) * inside;
    on *= step(0.22, hash(id * 1.7 + tick));      // some cells stay empty
    vec2 pix = abs(fract(f * vec2(5.0, 7.0)) - 0.5);
    on *= 1.0 - smoothstep(0.38, 0.5, max(pix.x, pix.y));
    vec3 green = mix(vec3(0.1, 0.85, 0.35), vec3(0.85, 1.0, 0.9), step(d, 0.5));
    vec4 base = mix(a, c, shown);
    base.rgb *= 1.0 - 0.55 * trail;               // darken under the trail so glyphs read
    float hglow = exp(-abs(d) * 1.2) * fade * 0.25 * step(-1.0, d);
    c = vec4(base.rgb + green * (on * trail * 1.1 + hglow * 0.4), max(base.a, on * trail));
    return c;
}
