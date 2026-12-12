// ripple: rings travelling out from the centre. How far it moves where the content is sampled.
vec2 ripple_offset(vec2 uv, float aspect) {
    float I = u_fx_intensity;
    vec2 d = (uv - 0.5) * vec2(aspect, 1.0);
    float r = length(d);
    return (d / max(r, 1e-4)) * sin(r * 38.0 / u_p[17] - u_ripple_t * 3.2) * 0.0035 * u_p[16] * I *
           smoothstep(u_p[19], 0.1 * u_p[19], r) / vec2(aspect, 1.0);
}
