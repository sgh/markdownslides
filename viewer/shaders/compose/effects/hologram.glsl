// hologram: a slow horizontal wobble (moves where the content is sampled).
float hologram_wobble(vec2 uv, float t) {
    float I = u_fx_intensity;
    return sin(uv.y * 24.0 + t * 2.3) * 0.0015 * u_p[27] * I;
}

// hologram: cyan tint, scanlines, flicker.
vec4 hologram_effect(vec4 c, vec2 fc, float t) {
    float I = u_fx_intensity;
    float lum = dot(c.rgb, vec3(0.3, 0.59, 0.11)) / max(c.a, 1e-3);
    c.rgb = mix(c.rgb, vec3(0.35, 0.9, 1.0) * c.a * (0.55 + 0.6 * lum), clamp(0.75 * u_p[24] * I, 0.0, 1.0));
    float sd = clamp(0.28 * u_p[25], 0.0, 1.0);
    float scan = 1.0 - sd + sd * sin(fc.y / u_res * 1.7 - t * 7.0);
    float flicker = 1.0 - 0.07 * u_p[26] + 0.07 * u_p[26] * sin(t * 37.0) * sin(t * 13.0);
    c *= scan * flicker;
    return c;
}
