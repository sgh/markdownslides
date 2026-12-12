// transition: zoom-in (16), zoom-out (17).
vec4 transition_zoom(vec2 uv, vec4 a, vec4 c, float p, float aspect) {
    // Zoom in (16): the old slide rushes towards the viewer, blurred along its motion,
    // and fades; the new one is there at full size behind it, its zoom blur settling.
    // Zoom out (17) is the same backwards: the new slide comes in from larger and settles,
    // the old one blurs and fades in place. Neither is ever smaller than the window, so
    // no stage shows around them.
    bool zin = u_trans == 16;
    float so = zin ? 1.0 + 1.6 * p : 1.0;
    float sn = zin ? 1.0 : 1.0 + 1.6 * (1.0 - p) * (1.0 - p);  // fastest at the start
    float bo = zin ? 0.10 * p : 0.06 * p;                  // how far each smears, at most
    float bn = zin ? 0.06 * (1.0 - p) : 0.10 * (1.0 - p);
    vec2 d = uv - 0.5;
    vec4 olds = vec4(0.0);
    vec4 news = vec4(0.0);
    for (int i = 0; i < 8; ++i) {
        float k = float(i) / 7.0;
        olds += texture(u_from, 0.5 + d / (so * (1.0 + bo * k)));
        news += texture(u_tex, 0.5 + d / (sn * (1.0 + bn * k)));
    }
    olds /= 8.0;
    news /= 8.0;
    // Zoom in moves at once (the old slide grows); zoom out's old slide stays put, so its
    // fade starts at once instead, quickest at first, or the transition seems to wait.
    float t = clamp(p / 0.65, 0.0, 1.0);
    float keep_old = zin ? 1.0 - smoothstep(0.15, 0.75, p) : 1.0 - t * (2.0 - t);
    c = mix(news, olds, keep_old);
    c.a = 1.0;
    return c;
}
