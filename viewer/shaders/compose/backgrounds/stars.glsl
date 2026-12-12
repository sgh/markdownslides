// background: stars - drifting in front of faint nebulae
// p: centred, 1 = the slide height; q: p times background.scale; t: the background clock.
vec3 background_stars(vec2 p, vec2 q, float t) {
    vec3 col = u_c0;
    float ct = u_cloud_t * 2.5;  // the nebulae drift at their own speed (stars.clouds)
    col += (u_c2 - u_c0) * 0.18 * smoothstep(0.3, 0.9, fbm(q * 1.5 + vec2(ct * 0.04, 0.0)));
    col += (u_c1 - u_c0) * 0.12 * smoothstep(0.4, 1.0, fbm(q * 2.3 - vec2(0.0, ct * 0.03) + 5.0));
    for (int l = 0; l < 3; ++l) {
        float fl = float(l);
        vec2 uv = q * (14.0 + fl * 10.0) + vec2(t * (0.15 + fl * 0.12), fl * 13.0);
        vec2 id = floor(uv);
        float h = hash(id + fl * 31.0);
        if (h > 1.0 - 0.18 * u_p[3]) {
            vec2 pos = vec2(hash(id + 1.3), hash(id + 7.1)) * 0.7 + 0.15;
            float d = length(fract(uv) - pos);
            float tw = 0.6 + 0.4 * sin(t * (1.5 + h * 3.0) + h * 40.0);
            float size = 0.04 + 0.06 * (1.0 - fl / 3.0);
            col += mix(vec3(1.0), u_c1, 0.3) * smoothstep(size, 0.0, d) * tw * (1.0 - fl * 0.25);
        }
    }
    return col;
}
