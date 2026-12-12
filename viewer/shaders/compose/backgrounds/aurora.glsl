// background: aurora - curtains of light
// p: centred, 1 = the slide height; q: p times background.scale; t: the background clock.
vec3 background_aurora(vec2 p, vec2 q, float t) {
    vec3 col = u_c0;
    for (int i = 0; i < 3; ++i) {
        float fi = float(i);
        float x = q.x * 1.2 + fi * 1.7;
        float centre = 0.12 + u_p[3] - fi * 0.09 + 0.10 * sin(x * 1.3 + t * 0.25 + fi) +
                       0.08 * (fbm(vec2(x * 0.8 + t * 0.05, fi * 3.1)) - 0.5);
        float d = q.y - centre;
        float band = d > 0.0 ? exp(-d * 7.0) : exp(d * 40.0);
        float rays = 0.55 + 0.45 * noise(vec2(q.x * 28.0 + fi * 5.0, t * 0.35));
        col += mix(u_c1, u_c2, clamp(fi * 0.5 + 0.25 * sin(t * 0.2 + x), 0.0, 1.0)) * band * rays * 0.5;
    }
    return col;
}
