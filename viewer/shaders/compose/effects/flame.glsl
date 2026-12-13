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
    float reach_max = height * 1.9;  // the tallest tongue (see reach) reaches 1.8 heights
    if (u_p[46] * u_fx_intensity * u_pause_fade <= 0.0) {
        return col;  // burnt out (paused)
    }
    // Far from any content (one smooth look at a level about as coarse as the flames are tall):
    // no fire. B-spline filtered, it takes in the neighbouring texels: a plain look at one coarse
    // texel can miss a short word just across a texel's edge, depending on the window's size.
    float lod_far = log2(height * u_size.y / u_res) + 0.5;
    if (blurred(uv - vec2(0.0, height * 0.6), lod_far).a < 0.0005) {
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
    const float kThreshold = 0.06;
    const int kSteps = 14;
    // Blur widths as a part of the slide's height, so the flames look the same at any window
    // size (blurred() takes levels at the layer's full scale): about 1 % and 1.9 %.
    float layer_h = u_size.y / u_res;
    float lod_fuel = log2(layer_h * 0.0101);
    float lod_wide = log2(layer_h * 0.0189);
    float above = -1.0;
    float a0 = 0.0;  // the softened content right here (inside its halo: how near the strokes)
    float prev_a = 0.0;
    float prev_d = 0.0;
    // The path down: sideways with the sway, and over moving content back to where the content
    // was when the fire left it.
    vec2 down = vec2(sway / aspect - drift, -1.0);
    for (int i = 0; i <= kSteps; ++i) {
        float d = reach_max * float(i) / float(kSteps);
        float a = blurred(uv + down * d, lod_fuel).a;
        if (a >= kThreshold) {
            if (i == 0) {
                above = 0.0;
                a0 = a;
                break;
            }
            // Two halvings between the last miss and the hit, then interpolate: the edge exactly,
            // so there are no bands from the steps.
            float lo = prev_d;
            float hi = d;
            float a_lo = prev_a;
            float a_hi = a;
            for (int j = 0; j < 2; ++j) {
                float mid = 0.5 * (lo + hi);
                float am = blurred(uv + down * mid, lod_fuel).a;
                if (am >= kThreshold) {
                    hi = mid;
                    a_hi = am;
                } else {
                    lo = mid;
                    a_lo = am;
                }
            }
            above = mix(lo, hi, (kThreshold - a_lo) / max(a_hi - a_lo, 1e-4));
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
    float most = blurred(uv - vec2(drift * above, above + height * 0.2), lod_wide).a;
    // ... and how solid it is just below where the search met it: at the ends of a line the
    // search only grazes it, and the flame fades there instead of stopping at an edge.
    float solid = blurred(uv + down * above - vec2(0.0, height * 0.25), lod_fuel).a;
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
    // Where the search for the content nearly ran out: fade, rather than stopping at its end.
    float search_end = 1.0 - smoothstep(0.75, 0.93, above / reach_max);
    // How far above the strokes themselves: the search stops at the edge of their softened halo
    // (about the blur width, 1 % of the height, above them); inside it, by how strong it is.
    const float kHalo = 0.0101;
    float from_text = above > 0.0 ? kHalo + above : kHalo * (1.0 - smoothstep(kThreshold, 0.55, a0));
    // Soft tips and sides; from the text the fire blends in evenly over half the flames' height.
    float base = clamp(from_text / (0.5 * height), 0.0, 1.0);
    float alpha = smoothstep(0.0, 0.35, burn) * smoothstep(0.03, 0.14, most) *
                  smoothstep(kThreshold + 0.02, kThreshold + 0.18, solid) * search_end * base;
    // Flames are translucent: dense at the core, thin wisps elsewhere, the slide showing through.
    float density = fbm(vec2(px * 1.8 - sway * 0.5, p.y * 1.4 - rise * 1.3) + vec2(11.0, 3.0));
    alpha *= mix(0.45, 1.0, smoothstep(0.25, 0.65, density) * (0.6 + 0.4 * burn));
    float bright = u_p[46] * u_fx_intensity * u_pause_fade;
    // Fire is light: mostly added to what is behind it, which it hides only a little.
    // Where it blends in, the fire is a deep orange: its pale yellow, faint, would be a grey veil.
    vec3 fire = flame_colour(burn * mix(0.35, 1.0, base)) * alpha * 1.6;
    return col * (1.0 - 0.3 * alpha * min(bright, 1.0)) + fire * bright;
}
