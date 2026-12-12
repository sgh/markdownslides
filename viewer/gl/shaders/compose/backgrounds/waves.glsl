// background: waves - rolling along the bottom
// p: centred, 1 = the slide height; q: p times background.scale; t: the background clock.
vec3 background_waves(vec2 p, vec2 q, float t) {
    vec3 col = u_c0;
    for (int i = 0; i < 5; ++i) {
        float fi = float(i);
        float y = -0.05 - fi * 0.075 + 0.04 * u_p[3] * sin(q.x * (2.2 + fi * 0.7) + t * (0.5 + fi * 0.15) + fi * 1.3) +
                  0.02 * u_p[3] * sin(q.x * 5.1 - t * 0.9 + fi);
        vec3 wc = mix(u_c1, u_c2, fi / 4.0);
        col = mix(col, mix(u_c0, wc, 0.22 + fi * 0.06), smoothstep(0.004, -0.004, q.y - y));
        col += wc * 0.25 * exp(-abs(q.y - y) * 180.0);
    }
    return col;
}
