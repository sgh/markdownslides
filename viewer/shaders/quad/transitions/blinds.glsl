// transition: blinds (11): ten slats turn over.
vec4 transition_blinds(vec2 uv, vec4 a, vec4 c, float p, float aspect) {
    return mix(a, c, clamp((p - fract(uv.y * 10.0)) * 25.0 + 0.5, 0.0, 1.0));
}
