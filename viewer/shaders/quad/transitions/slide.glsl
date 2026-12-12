// transition: slide-left (5), slide-right (6), slide-up (7), slide-down (8): the new slide pushes the old one out.
vec4 transition_slide(vec2 uv, vec4 a, vec4 c, float p, float aspect) {
    if (u_trans == 5) return uv.x < 1.0 - p ? texture(u_from, uv + vec2(p, 0.0)) : texture(u_tex, uv - vec2(1.0 - p, 0.0));
    if (u_trans == 6) return uv.x > p ? texture(u_from, uv - vec2(p, 0.0)) : texture(u_tex, uv + vec2(1.0 - p, 0.0));
    if (u_trans == 7) return uv.y > p ? texture(u_from, uv - vec2(0.0, p)) : texture(u_tex, uv + vec2(0.0, 1.0 - p));
    return uv.y < 1.0 - p ? texture(u_from, uv + vec2(0.0, p)) : texture(u_tex, uv - vec2(0.0, 1.0 - p));
}
