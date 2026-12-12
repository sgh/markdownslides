// text-color: the content recoloured. Its shading stays (dim text stays dimmer, an image keeps its
// light and dark), only the hue and saturation become the colour's.
vec4 text_color_effect(vec4 c) {
    float lum = dot(c.rgb, vec3(0.3, 0.59, 0.11)) / max(c.a, 1e-3);
    vec3 colour = vec3(u_p[36], u_p[37], u_p[38]);
    c.rgb = mix(c.rgb, colour * c.a * lum, clamp(u_p[39] * u_fx_intensity, 0.0, 1.0));
    return c;
}
