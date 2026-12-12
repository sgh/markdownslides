// transition: melt (15): the old slide runs down in columns.
vec4 transition_melt(vec2 uv, vec4 a, vec4 c, float p, float aspect) {
    // Melt: the old slide slides down in thin columns, each starting a little after its
    // neighbours (a smooth wander plus a little jitter), so its edge ripples like paint
    // running down. Every column is off the bottom by the end.
    float cols = max(80.0, floor(u_px.x / 4.0));
    float col = floor(uv.x * cols);
    float g = col / 14.0;
    float wander = mix(hash(vec2(floor(g), u_seed)), hash(vec2(floor(g) + 1.0, u_seed)), smoothstep(0.0, 1.0, fract(g)));
    float g2 = col / 55.0;
    float wide = mix(hash(vec2(floor(g2), u_seed + 5.0)), hash(vec2(floor(g2) + 1.0, u_seed + 5.0)), smoothstep(0.0, 1.0, fract(g2)));
    float delay = 0.3 * (0.4 * wander + 0.55 * wide + 0.05 * hash(vec2(col, u_seed + 9.0)));
    float local = clamp((clamp(u_p, 0.0, 1.0) - delay) / 0.7, 0.0, 1.0);
    float drop = pow(local, 1.6);                 // speeds up as it goes, like it gets heavier
    vec2 src = vec2(uv.x, uv.y + drop);           // uv.y is up: the old slide moved down
    if (src.y <= 1.0) {
        c = texture(u_from, src);
    } else {
        // A soft shadow on the new slide just above the running edge.
        float gap = (src.y - 1.0) * u_px.y;
        c.rgb *= 1.0 - 0.45 * exp(-gap / 6.0) * step(0.001, drop);
    }
    return c;
}
