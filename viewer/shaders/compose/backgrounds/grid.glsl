// background: grid - a retro horizon
// p: centred, 1 = the slide height; q: p times background.scale; t: the background clock.
vec3 background_grid(vec2 p, vec2 q, float t) {
    vec3 col = u_c0;
    float horizon = -0.02 + u_p[3];
    float hy = p.y - horizon;
    if (hy < 0.0) {
        float depth = 0.25 / -hy;
        vec2 g = vec2(p.x * depth, depth + t * 0.6) * 2.0 * u_scale;
        vec2 gl = abs(fract(g - 0.5) - 0.5) / fwidth(g);
        float line = 1.0 - min(min(gl.x, gl.y), 1.0);
        col = mix(u_c0 * 0.8, u_c2, 0.08) + u_c1 * line * exp(-depth * 0.12) * 0.8;
    } else {
        col = mix(u_c0, mix(u_c0, u_c2, 0.35), smoothstep(0.5, 0.0, hy));
        vec2 sun = p - vec2(0.0, horizon + 0.17);
        float sd = length(sun);
        float cut = fract(hy * 28.0 - t * 0.4) > mix(0.0, 0.7, smoothstep(0.17, 0.0, hy)) ? 1.0 : 0.0;
        float sm = smoothstep(0.17, 0.168, sd) * cut;
        col = mix(col, mix(u_c2, u_c1, clamp(hy / 0.34, 0.0, 1.0)), sm * 0.85);
    }
    col += u_c2 * 0.3 * exp(-abs(hy) * 60.0);
    return col;
}
