// background: plasma
// p: centred, 1 = the slide height; q: p times background.scale; t: the background clock.
vec3 background_plasma(vec2 p, vec2 q, float t) {
    vec3 col = u_c0;
    vec2 r = q * 3.0 * u_p[3];
    float v = sin(r.x + t) + sin(r.y * 1.3 - t * 0.8) + sin((r.x + r.y) * 0.7 + t * 0.6) +
              sin(length(r - vec2(2.0 * sin(t * 0.3), 2.0 * cos(t * 0.4))) * 1.5);
    col = mix(u_c0, mix(u_c1, u_c2, 0.5 + 0.5 * sin(v * 1.1)), 0.35 + 0.15 * sin(v));
    return col;
}
