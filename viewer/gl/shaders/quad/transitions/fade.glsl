// transition: fade (10): a crossfade.
vec4 transition_fade(vec2 uv, vec4 a, vec4 c, float p, float aspect) {
    return mix(a, c, p);
}
