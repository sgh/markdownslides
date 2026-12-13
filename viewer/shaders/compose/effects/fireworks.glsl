// fireworks: rockets rising and bursting into falling, crackling sparks, over any background and
// behind the content. Properties: density (u_p[40], 1 = five shells at a time), size (u_p[41]).

// Distance from p to the segment a-b.
float fireworks_segment(vec2 p, vec2 a, vec2 b) {
    vec2 ab = b - a;
    float k = clamp(dot(p - a, ab) / max(dot(ab, ab), 1e-8), 0.0, 1.0);
    return length(p - a - ab * k);
}

// A vivid colour of hue h (0..1).
vec3 fireworks_hue(float h) {
    return clamp(abs(fract(h + vec3(0.0, 2.0 / 3.0, 1.0 / 3.0)) * 6.0 - 3.0) - 1.0, 0.0, 1.0);
}

vec3 fireworks_effect(vec3 col, vec2 fc, float t) {
    const float kTau = 6.2831853;
    const float kSparks = 36.0;  // per shell, evenly round with a little jitter
    vec2 p = (fc - 0.5 * u_size) / u_size.y;  // centred, 1 = the slide height, y up
    float aspect = u_size.x / u_size.y;
    float size = u_p[41];  // fireworks.size
    float I = u_fx_intensity;
    // No rockets are launched in this stretch of the clock (a pause): those in the air finish.
    float quiet_from = u_p[42];
    float quiet_to = u_p[43];
    int shells = int(clamp(5.0 * u_p[40], 0.0, 12.0) + 0.5);  // fireworks.density
    vec3 light = vec3(0.0);
    for (int i = 0; i < 12; ++i) {
        if (i >= shells) {
            break;
        }
        // Each shell has its own rhythm: launch, burst, fade, then a new one somewhere else.
        float fi = float(i);
        float period = 2.8 + 1.6 * hash(vec2(fi, 3.1));
        float tt = t + period * hash(vec2(fi, 8.7));
        float k = floor(tt / period);
        float s = tt - k * period;
        float launched = t - s;  // when this shell's rocket went up, on the clock
        if (launched >= quiet_from && launched < quiet_to) {
            continue;
        }
        vec2 seed = vec2(fi * 17.0, k);
        float launch = 0.8 + 0.4 * hash(seed + 0.4);
        vec2 burst = vec2((hash(seed + 1.1) - 0.5) * aspect * 0.85, 0.02 + 0.36 * hash(seed + 2.3));
        float pick = hash(seed + 3.7);
        vec3 c = mix(fireworks_hue(pick), vec3(1.0), 0.15 + 0.2 * step(0.85, pick));

        if (s < launch) {
            // The rocket: a spark with a short trail, slowing as it climbs.
            float f = s / launch;
            float e = 1.0 - (1.0 - f) * (1.0 - f);
            vec2 start = vec2(burst.x + 0.08 * (hash(seed + 5.3) - 0.5), -0.6);
            vec2 head = mix(start, burst, e);
            vec2 tail = mix(start, burst, max(0.0, e - 0.1 * (1.0 - f)));
            float d = fireworks_segment(p, tail, head);
            vec3 warm = vec3(1.0, 0.8, 0.5);
            light += warm * smoothstep(0.004 * size, 0.0, d) * 0.5;
            light += warm * smoothstep(0.007 * size, 0.0, length(p - head));
            continue;
        }

        float a = s - launch;  // seconds since the burst
        float life = 1.5 + 0.7 * hash(seed + 6.1);
        if (a > life) {
            continue;
        }
        float fade = 1.0 - a / life;
        float radius = (0.15 + 0.12 * hash(seed + 7.7)) * size;
        vec2 centre = burst - vec2(0.0, 0.08 * a * a);  // the whole burst sinks
        vec2 d = p - centre;
        float r = length(d);
        // The flash lights the sky around the burst for a moment.
        light += c * 0.12 * exp(-a * 7.0) * smoothstep(radius * 2.5, 0.0, r);
        if (r > radius * 1.1 + 0.02) {
            continue;
        }
        // Sparks fly out fast and slow down (drag); each trails a streak back towards the centre.
        float reach = 1.0 - exp(-3.5 * a);
        float trail = 1.0 - exp(-3.5 * max(0.0, a - 0.25));
        float n0 = floor(atan(d.y, d.x) / kTau * kSparks + 0.5);
        // Two sparks per direction, an outer fast one and an inner slow one, fill the burst.
        for (int j = -1; j <= 1; ++j) {
            for (int m = 0; m < 2; ++m) {
                float n = n0 + float(j);
                vec2 ps = seed + vec2(mod(n, kSparks) * 0.37, 11.0 + float(m) * 5.0);
                float th = (n + (hash(ps) - 0.5) * 0.7) / kSparks * kTau;
                float v = radius * (m == 0 ? 0.8 + 0.2 * hash(ps + 2.0) : 0.35 + 0.35 * hash(ps + 2.0));
                vec2 dir = vec2(cos(th), sin(th));
                vec2 head = dir * v * reach;
                vec2 tail = dir * v * trail;
                // Late in its life a spark crackles: it flickers on and off.
                float crackle = a > life * 0.5 ? step(0.35, hash(ps + floor(t * 20.0))) : 1.0;
                float dh = length(d - head);
                float glow = smoothstep(0.0035 * size, 0.0, fireworks_segment(d, tail, head)) * 0.6 +
                             smoothstep(0.005 * size, 0.0, dh) + 0.25 * smoothstep(0.016 * size, 0.0, dh);
                light += mix(c, vec3(1.0), 0.35 * exp(-a * 3.0)) * glow * fade * fade * crackle;
            }
        }
    }
    return col + light * I;
}
