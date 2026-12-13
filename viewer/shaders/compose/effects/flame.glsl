// flame: fire rising from the content, behind it. Properties: height (u_p[44], 1 = about twice
// the height of body text), flicker (u_p[45]: how much the tongues sway and break up), heat
// (u_p[46]: how bright they burn). In a ::: effect section only that section's content burns.
//
// Each point finds how far above the content it is (searching downwards, interpolated between
// samples, so there are no bands), and burns by that height: yellow at the base, orange, red at
// the tips. Rising noise sets how high each tongue reaches, so the fire breaks into flames.
vec3 flame_colour(float k) {
    vec3 c = mix(vec3(0.45, 0.02, 0.0), vec3(0.95, 0.18, 0.02), smoothstep(0.0, 0.35, k));
    c = mix(c, vec3(1.0, 0.5, 0.05), smoothstep(0.3, 0.65, k));
    return mix(c, vec3(1.0, 0.85, 0.35), smoothstep(0.65, 1.0, k));
}

vec3 flame_effect(vec3 col, vec2 uv, float t, float aspect) {
    float height = 0.075 * u_p[44];
    float flicker = u_p[45];
    float reach_max = height * 1.5;
    if (u_p[46] * u_fx_intensity * u_pause_fade <= 0.0) {
        return col;  // burnt out (paused)
    }
    // Far from any content (one look at a level about as coarse as the flames are tall): no fire.
    float lod_far = clamp(log2(height * u_size.y) + 1.0, 0.0, u_top_level);
    if (textureLod(u_content, uv - vec2(0.0, height * 0.6), lod_far).a < 0.002) {
        return col;
    }
    // Noise in units of the flames' height, scrolling upwards.
    vec2 p = vec2(uv.x * aspect, uv.y) / max(height, 0.01);
    float rise = t * 2.2;
    // Fire that has left moving content (a marquee) rises where it is, in still air (the noise
    // does not move with the content): it left the content `age` ago, and the content has moved
    // on since, so the flames trail behind it. Widths per unit of height risen.
    float drift = u_flame_drift / (6.0 * max(height, 0.01));  // (the flames rise faster than the noise scrolls)
    float k = min(flicker, 3.0);
    // The flames lean and sway: the higher, the more.
    float sway = (fbm(p * vec2(0.8, 0.5) + vec2(5.2, -rise * 0.45)) - 0.5) * k * 0.9;
    // Distance down to the content (the first point where its softened alpha passes a threshold).
    const float kThreshold = 0.12;
    const int kSteps = 12;
    float above = -1.0;
    float prev_a = 0.0;
    float prev_d = 0.0;
    // The steps start at a random offset per pixel: what is left of their banding becomes grain.
    float jitter = hash(gl_FragCoord.xy);
    for (int i = 0; i <= kSteps; ++i) {
        float d = reach_max * max(float(i) - jitter, 0.0) / float(kSteps);
        float a = blurred(uv + vec2(sway * d / aspect, -d), 3.6).a;
        if (a >= kThreshold) {
            above = i == 0 ? 0.0 : mix(prev_d, d, (kThreshold - prev_a) / max(a - prev_a, 1e-4));
            break;
        }
        prev_a = a;
        prev_d = d;
    }
    if (above < 0.0) {
        return col;
    }
    // How much content is down there, widely blurred: little at the ends of a line and in the
    // gaps between words, where the fire thins out.
    float most = blurred(uv - vec2(0.0, above + height * 0.2), 4.5).a;
    // ... and how solid it is just below where the search met it: at the ends of a line the
    // search only grazes it, and the flame fades there instead of stopping at an edge.
    float solid = blurred(uv + vec2(sway * above / aspect, -above - height * 0.15), 3.6).a;
    // How high this tongue reaches here: tall, narrow noise rising through the fire.
    // Over moving content the tongues lean back: what is higher left it earlier, further along.
    float px = p.x - drift * above * aspect / max(height, 0.01);
    float tongues = fbm(vec2(px * 3.4 + sway, p.y * 0.9 - rise));
    float fine = noise(vec2(px * 8.0, p.y * 2.5 - rise * 2.0));
    float shape = smoothstep(0.3, 0.75, tongues);  // separate tongues, not a flat-topped wall
    float reach = height * mix(0.8, 0.15 + 1.35 * shape + 0.3 * fine, min(k, 1.0));
    float h = above / max(reach, 1e-4);  // 0 at the content, 1 at the tip of the flame
    float burn = 1.0 - h;
    if (burn <= 0.0) {
        return col;
    }
    // Soft tips and sides; the fire starts just above the content, which stays readable on the
    // dark just around it.
    float alpha = smoothstep(0.0, 0.35, burn) * smoothstep(0.08, 0.3, most) * smoothstep(kThreshold, kThreshold + 0.25, solid) *
                  smoothstep(0.02 * height, 0.22 * height, above);
    // Flames are translucent: dense at the core, thin wisps elsewhere, the slide showing through.
    float density = fbm(vec2(px * 1.8 - sway * 0.5, p.y * 1.4 - rise * 1.3) + vec2(11.0, 3.0));
    alpha *= mix(0.45, 1.0, smoothstep(0.25, 0.65, density) * (0.6 + 0.4 * burn));
    float bright = u_p[46] * u_fx_intensity * u_pause_fade;
    // Fire is light: mostly added to what is behind it, which it hides only a little.
    vec3 fire = flame_colour(burn) * alpha * 1.6;
    return col * (1.0 - 0.3 * alpha * min(bright, 1.0)) + fire * bright;
}
