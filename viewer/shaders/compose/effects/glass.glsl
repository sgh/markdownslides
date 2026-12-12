// glass: the content becomes clear glass that refracts the background.
vec4 glass_effect(vec4 c, vec2 uv, vec2 fc, vec2 px) {
    float I = u_fx_intensity;
    // A smooth height field (blurred coverage) makes every stroke a rounded lens: its slope
    // bends the background seen through it, and catches the light near the edges.
    float l = 2.5;
    float h = blurred(uv, l).a;
    vec2 d = px * 3.0;
    vec2 n = vec2(blurred(uv + vec2(d.x, 0.0), l).a - blurred(uv - vec2(d.x, 0.0), l).a,
                  blurred(uv + vec2(0.0, d.y), l).a - blurred(uv - vec2(0.0, d.y), l).a);
    vec3 refr = backdrop(fc - n * u_size.y * 0.03 * u_p[28] * I);
    vec3 nn = normalize(vec3(-n * 4.0, 1.0));
    float L = u_p[29];
    float spec = pow(max(dot(nn, normalize(vec3(-0.45, 0.55, 1.0))), 0.0), 40.0);
    float fresnel = pow(1.0 - nn.z, 2.0);
    // Body: the background seen through the glass, a little brighter, darker towards the
    // thin edge where the glass is shallow.
    vec3 body = refr * (1.08 + 0.12 * L) + vec3(0.05) * L;
    body *= mix(0.78, 1.0, smoothstep(0.15, 0.75, h));
    // A faint tint of the content's own colour, so differently coloured text stays apart.
    vec3 own = c.a > 1e-3 ? c.rgb / c.a : vec3(1.0);
    body = mix(body, body * (0.6 + 0.8 * own), u_p[31]);
    // A thin lit rim just inside the outline keeps small glass text legible.
    float rim = clamp((c.a - blurred(uv, 1.0).a) * 3.0, 0.0, 1.0);
    body += vec3(1.0) * (spec * 0.9 + fresnel * 0.35 + rim * 0.3) * L;
    c.rgb = mix(c.rgb, body * c.a, clamp(u_p[30] * I, 0.0, 1.0));
    return c;
}
