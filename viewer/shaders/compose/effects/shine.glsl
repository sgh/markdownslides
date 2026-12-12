// shine: a highlight sweeping across the content every few seconds.
vec3 shine_effect(vec3 col, vec2 uv, float aspect, vec4 c) {
    float I = u_fx_intensity;
    float x = uv.x * aspect + uv.y * u_p[15];
    float span = aspect + 2.0 * abs(u_p[15]) + 0.4;
    float pos = fract(u_shine_t * 0.22) * span - 0.5 - max(0.0, -u_p[15]);
    float band = exp(-pow((x - pos) / (0.07 * u_p[13]), 2.0));
    col += vec3(1.0) * band * 0.6 * u_p[12] * I * c.a;
    return col;
}
