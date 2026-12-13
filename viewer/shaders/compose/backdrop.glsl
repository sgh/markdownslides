// The slide's background (backgrounds/*.glsl), or the picture so far under an ::: effect section.
vec3 backdrop(vec2 fc) {
    if (u_under_mode == 1) {
        return texture(u_under, clamp(fc / u_size, vec2(0.0), vec2(1.0))).rgb;
    }
    if (u_effect == 0) {
        return u_clear;
    }
    vec2 p = (fc - 0.5 * u_size) / u_size.y;
    vec2 q = p * u_scale;
    float t = u_bg_t;
    vec3 col = u_c0;
    if (u_effect == 1) col = background_gradient(p, q, t);
    else if (u_effect == 2) col = background_aurora(p, q, t);
    else if (u_effect == 3) col = background_plasma(p, q, t);
    else if (u_effect == 4) col = background_waves(p, q, t);
    else if (u_effect == 5) col = background_stars(p, q, t);
    else if (u_effect == 6) col = background_bokeh(p, q, t);
    else if (u_effect == 7) col = background_grid(p, q, t);
    else if (u_effect == 8) col = background_clouds(p, q, t);
    else if (u_effect == 9) col = background_fireworks(p, q, t);
    return u_c0 + (col - u_c0) * u_intensity;
}
