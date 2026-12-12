// background: bokeh - soft discs floating upwards
// p: centred, 1 = the slide height; q: p times background.scale; t: the background clock.
vec3 background_bokeh(vec2 p, vec2 q, float t) {
    vec3 col = u_c0;
    float aspect = u_size.x / u_size.y;
    col += (u_c1 - u_c0) * 0.08 * (0.5 + p.y);
    for (int i = 0; i < 28; ++i) {
        float fi = float(i);
        float h1 = hash(vec2(fi, 1.7));
        float h2 = hash(vec2(fi, 5.3));
        float h3 = hash(vec2(fi, 9.1));
        float r = (0.03 + 0.09 * h3) * u_p[3] / u_scale;
        float y = fract(h2 + t * (0.015 + 0.03 * h1)) * (1.0 + 4.0 * r) - 0.5 - 2.0 * r;
        float x = (h1 - 0.5) * aspect + 0.05 * sin(t * 0.3 + fi);
        float d = length(p - vec2(x, y));
        float a = smoothstep(r, r * 0.8, d) * (0.10 + 0.08 * h2) + smoothstep(r, r * 0.93, d) * smoothstep(r * 0.85, r * 0.95, d) * 0.05;
        col = mix(col, mix(u_c1, u_c2, h3), a);
    }
    return col;
}
