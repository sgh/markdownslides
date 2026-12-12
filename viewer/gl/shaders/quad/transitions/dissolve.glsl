// transition: dissolve (9): blocks of pixels switch over at random.
vec4 transition_dissolve(vec2 uv, vec4 a, vec4 c, float p, float aspect) {
    float n = hash(floor(uv * u_px / 5.0) + u_seed);
    c = mix(a, c, smoothstep(n - 0.04, n + 0.04, p * 1.08 - 0.04));
    return c;
}
