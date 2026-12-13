// flame: fire rising from the content, behind it. Properties: height (u_p[44], 1 = about twice
// the height of body text), flicker (u_p[45]: how much the tongues sway and break up), heat
// (u_p[46]: how bright they burn). In a ::: effect section only that section's content burns.
vec3 flame_colour(float h) {
    vec3 c = vec3(0.7, 0.06, 0.01) * smoothstep(0.0, 0.25, h);
    c = mix(c, vec3(1.0, 0.36, 0.03), smoothstep(0.2, 0.55, h));
    return mix(c, vec3(1.0, 0.7, 0.18), smoothstep(0.6, 1.0, h));
}

vec3 flame_effect(vec3 col, vec2 uv, float t, float aspect) {
    float height = 0.1 * u_p[44];
    float flicker = u_p[45];
    // Far from any content (one look at a level as coarse as the flames are tall): no fire.
    float lod_far = clamp(log2(height * u_size.y / u_res) + 1.0 + log2(u_res), 0.0, u_top_level);
    if (textureLod(u_content, uv - vec2(0.0, height * 0.5), lod_far).a < 0.002) {
        return col;
    }
    // Noise in units of the flames' height, scrolling upwards.
    vec2 p = vec2(uv.x * aspect, uv.y) / max(height, 0.01);
    float rise = t * 2.4;
    float sway = (fbm(p * vec2(0.9, 0.6) + vec2(5.2, -rise * 0.5)) - 0.5) * flicker;
    // Fuel: the content below this point, blurred (the flames follow the words, not each
    // stroke), nearer counting more; the sway bends the flames more the higher they are.
    float fuel = 0.0;
    float total = 0.0;
    const int kSteps = 12;
    for (int i = 0; i < kSteps; ++i) {
        float f = (float(i) + 0.5) / float(kSteps);
        vec2 at = uv + vec2(sway * f * height * 1.2 / aspect, -f * height);
        float w = (1.0 - f) * (1.0 - f);
        fuel += textureLod(u_content, at, clamp(3.5 + 1.5 * f + log2(u_res), 0.0, u_top_level)).a * w;
        total += w;
    }
    fuel = clamp(fuel / total * 3.0, 0.0, 1.0);
    if (fuel <= 0.004) {
        return col;
    }
    // Tongues of fire: narrow, tall noise rising through the fuel and eating into it.
    float tongues = fbm(vec2(p.x * 3.2 + sway * 2.0, p.y * 1.3 - rise));
    float fine = noise(vec2(p.x * 9.0, p.y * 4.0 - rise * 2.3));
    float k = min(flicker, 2.0);
    float heat = fuel * (1.0 - k * 0.5 + k * (tongues * 1.15 + fine * 0.25));
    float shape = smoothstep(0.18, 0.6, heat);
    float bright = u_p[46] * u_fx_intensity;
    vec3 fire = flame_colour(heat) * shape;
    return col * (1.0 - 0.5 * shape * min(bright, 1.0)) + fire * 0.95 * bright;
}
