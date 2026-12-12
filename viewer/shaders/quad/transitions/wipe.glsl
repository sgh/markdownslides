// transition: wipe-left (1), wipe-right (2), wipe-up (3), wipe-down (4): a soft edge sweeps across.
vec4 transition_wipe(vec2 uv, vec4 a, vec4 c, float p, float aspect) {
    if (u_trans == 1) return mix(a, c, edge(uv.x - (1.0 - p)));
    if (u_trans == 2) return mix(a, c, edge(p - uv.x));
    if (u_trans == 3) return mix(a, c, edge(p - uv.y));
    return mix(a, c, edge(uv.y - (1.0 - p)));
}
