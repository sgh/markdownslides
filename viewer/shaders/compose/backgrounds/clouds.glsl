// background: clouds - drifting, folded noise
// p: centred, 1 = the slide height; q: p times background.scale; t: the background clock.
vec3 background_clouds(vec2 p, vec2 q, float t) {
    vec3 col = u_c0;
    float ct = t * 2.5;
    vec2 w = q * 2.2 * u_p[3] + vec2(ct * 0.04, ct * 0.015);
    float f = fbm(w + fbm(w * 0.7 + ct * 0.02) * 1.5);
    col = mix(u_c0, u_c1, smoothstep(0.35, 0.95, f) * 0.45);
    col = mix(col, u_c2, smoothstep(0.6, 1.0, f) * 0.35);
    return col;
}
