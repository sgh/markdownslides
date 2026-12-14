// The content over its background, with the slide's effects (effects/*.glsl) in their order.
void main() {
    vec2 fc = gl_FragCoord.xy * u_frag_scale;
    vec2 uv = fc / u_size;
    vec2 px = 1.0 / u_size;
    float t = u_fx_t;
    float aspect = u_size.x / u_size.y;
    if (u_glow_mode == 1) {
        float plane = 1.0;
        if (u_crawl_horizon >= 0.0) {
            plane = clamp(((1.0 - uv.y) - u_crawl_horizon) / (1.0 - u_crawl_horizon), 0.05, 2.0);
        }
        o_color = glow_light(uv, log2(plane));
        return;
    }

    // Distortions move where the content is sampled.
    vec2 cuv = uv;
    if (fx(3)) cuv += ripple_offset(uv, aspect);
    if (fx(5)) cuv.x += hologram_wobble(uv, t);
    vec4 c = fx(4) ? glitch_sample(uv, cuv) : content(cuv);
    if (fx(8)) c = text_color_effect(c);
    if (fx(5)) c = hologram_effect(c, fc, t);

    vec3 col = backdrop(fc);
    if (fx(9)) col = fireworks_effect(col, fc, u_fireworks_t);  // in the sky, behind the content
    // On a crawl's plane the text shrinks towards the horizon: its glow and shadow shrink with it
    // (the plane's scale at this height; 1 = as laid out flat, up to 2 near the bottom edge).
    float plane = 1.0;
    if (u_crawl_horizon >= 0.0) {
        plane = clamp(((1.0 - uv.y) - u_crawl_horizon) / (1.0 - u_crawl_horizon), 0.05, 2.0);
    }
    float plane_lod = log2(plane);
    if (fx(1)) col = shadow_effect(col, uv, aspect, plane, plane_lod);
    if (fx(0)) col = glow_effect(col, uv, t, plane_lod);
    if (fx(10)) col = flame_effect(col, uv, u_fire_t, aspect);  // behind the content, rising from it
    if (fx(6)) c = glass_effect(c, uv, fc, px);
    if (fx(7)) outline_effect(c, col, uv, px, t);
    col = c.rgb + col * (1.0 - c.a);
    if (fx(2)) col = shine_effect(col, uv, aspect, c);
    if (fx(11)) col = confetti_effect(col, fc, u_fireworks_t);  // in front of everything
    col += (hash(fc) - 0.5) / 255.0;  // dither against banding in gradients and glows
    o_color = vec4(clamp(col, 0.0, 1.0), 1.0);
}
