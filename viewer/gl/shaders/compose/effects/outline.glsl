// outline: neon tubes along each glyph's outline, in its own colour (dims the glyph `c`, lights `col`).
void outline_effect(inout vec4 c, inout vec3 col, vec2 uv, vec2 px, float t) {
    float I = u_fx_intensity;
    // Grow the content by a fixed number of pixels (the strongest sample on a ring around
    // this pixel); the part outside the glyph is a crisp outline of even width, so even
    // small text keeps its counters open.
    float r = 1.3 * u_p[32] * u_res;
    vec4 m = vec4(0.0);
    for (int i = 0; i < 12; ++i) {
        float a = float(i) * 0.5235988;
        vec4 sm = content(uv + vec2(cos(a), sin(a)) * r * px);
        m = sm.a > m.a ? sm : m;
    }
    float ring = clamp(m.a - c.a, 0.0, 1.0);
    vec3 hue = m.a > 1e-3 ? m.rgb / m.a : vec3(0.0);
    vec3 tube = mix(hue, vec3(1.0), 0.3);  // a white-hot core
    float fl = 0.15 * u_p[35];
    float flicker = 1.0 - fl + fl * sin(t * 9.0 + sin(t * 23.0));
    float B = u_p[33] * I * flicker;
    vec4 halo = blurred(uv, 3.6 + log2(u_p[32]));
    if (B >= 0.0) col += tube * ring * 1.25 * B + halo.rgb * 0.3 * B;
    else col *= 1.0 - clamp(-B * (ring * 0.9 + halo.a * 0.15), 0.0, 0.95);  // brightness < 0: ink
    c *= 1.0 - (1.0 - u_p[34]) * clamp(I, 0.0, 1.0);  // the glyph itself: dimmed fill
}
