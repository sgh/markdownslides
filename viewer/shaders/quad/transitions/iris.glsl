// transition: iris (12): a circle opens from the middle.
vec4 transition_iris(vec2 uv, vec4 a, vec4 c, float p, float aspect) {
    float r = length((uv - 0.5) * vec2(aspect, 1.0));
    float R = p * length(vec2(aspect, 1.0) * 0.5) * 1.04;
    c = mix(a, c, clamp((R - r) * 120.0 + 0.5, 0.0, 1.0));
    return c;
}
