// The glow's light at uv, before its strength and breathing: it only changes with the content (and
// glow.radius), so it is worked out once into a texture of its own while the content stands still
// (u_glow_mode 1) and read from there (2).
vec4 glow_light(vec2 uv, float plane_lod) {
    float lr = log2(u_p[5]) + plane_lod + size_lod();
    // Mostly the wide levels: a halo around text, not a fog in the gaps between letters.
    vec4 near = steady_blurred(uv, 2.5 + lr);
    vec4 wide = steady_blurred(uv, 5.5 + lr);
    vec4 g = near * 0.18 + steady_blurred(uv, 4.0 + lr) * 0.45 + wide * 0.55;
    // Where text is dense the glow adds up: damp it there, so each glyph stays separate (a
    // line's letters close together: the near level) and a block of lines gets a halo at its
    // edges instead of a fog over it (many lines close together: the wide level).
    g /= 1.0 + 2.0 * near.a + 3.0 * wide.a;
    return g;
}

// glow: blurred content added as light, gently breathing. Lights the background `col`.
vec3 glow_effect(vec3 col, vec2 uv, float t, float plane_lod) {
    float I = u_fx_intensity;
    vec4 g = u_glow_mode == 2 ? texture(u_glow, uv) : glow_light(uv, plane_lod);
    // Gently breathing, except on a crawl: its text is moving already, and a glow that swells
    // on top of that looks like flicker.
    float pulse = u_crawl_horizon >= 0.0 ? 0.0 : 0.15 * u_p[6];
    float gk = 0.9 * u_p[4] * I * (1.0 - pulse + pulse * sin(t * 2.0));
    if (gk >= 0.0) col += g.rgb * gk;
    else col *= 1.0 - clamp(-gk * g.a * 0.6, 0.0, 0.95);  // strength < 0: a dark halo
    return col;
}
