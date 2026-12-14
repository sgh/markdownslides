// confetti: bright paper pieces tumbling down in front of the content. Properties: density
// (u_p[48], 1 = a lively shower), size (u_p[49]), speed (u_p[50], how fast they fall).
// Pieces live in a grid that falls with them, one piece at most per cell, so every pixel looks at
// one cell per layer. A piece that came in at the top while the clock was in the quiet stretch
// (u_p[42]..u_p[43], a pause; shared with fireworks) is left out: paused, the shower thins out
// as the pieces in the air fall away, and none follow.

vec3 confetti_colour(float h) {
    if (h < 0.17) return vec3(0.98, 0.26, 0.32);  // red
    if (h < 0.34) return vec3(1.00, 0.80, 0.16);  // yellow
    if (h < 0.50) return vec3(0.20, 0.78, 0.42);  // green
    if (h < 0.67) return vec3(0.22, 0.56, 1.00);  // blue
    if (h < 0.84) return vec3(0.82, 0.34, 0.95);  // violet
    return vec3(1.00, 0.55, 0.15);                // orange
}

vec3 confetti_effect(vec3 col, vec2 fc, float t) {
    vec2 p = (fc - 0.5 * u_size) / u_size.y;  // centred, 1 = the slide height, y up
    float px = 1.0 / u_size.y;
    float density = max(u_p[48], 0.0);
    float size = u_p[49];
    float speed = u_p[50];
    float quiet_from = u_p[42];
    float quiet_to = u_p[43];
    float I = clamp(u_fx_intensity, 0.0, 1.0);
    if (density <= 0.0 || I <= 0.0) {
        return col;
    }
    // Far layers first: smaller, slower, a little dimmer.
    for (int l = 2; l >= 0; --l) {
        float fl = float(l);
        float depth = 1.0 - 0.18 * fl;
        float cell = (0.085 + 0.02 * fl) / sqrt(density);
        float fall = 0.32 * speed * depth;  // slide heights per second
        vec2 q = vec2(p.x + fl * 0.37, p.y + t * fall);
        vec2 id = floor(q / cell);
        vec2 seed = id + fl * 19.0;
        float h = hash(seed);
        if (h > 0.62) {
            continue;  // an empty cell
        }
        vec2 centre = (id + 0.5 + (vec2(hash(seed + 3.1), hash(seed + 5.7)) - 0.5) * 0.36) * cell;
        // When it came in at the top (screen y = q.y - t * fall).
        if (fall > 0.0) {
            float enter = (centre.y - 0.5 - cell) / fall;
            if (enter >= quiet_from && enter < quiet_to) {
                continue;
            }
        }
        float ph = 6.2831853 * hash(seed + 7.3);
        centre.x += 0.12 * cell * sin(t * (1.4 + 1.6 * h) + ph);  // sways as it falls
        vec2 d = q - centre;
        float spin = (2.0 + 3.0 * hash(seed + 9.1)) * (hash(seed + 2.2) > 0.5 ? 1.0 : -1.0);
        float a = ph + t * spin;
        vec2 r = mat2(cos(a), sin(a), -sin(a), cos(a)) * d;
        // Tumbling: the piece turns edge-on and back, darker when it shows its other side.
        float flip = cos(t * (3.0 + 4.0 * hash(seed + 4.4)) + ph);
        vec2 half_size = vec2(0.011, 0.0055) * size * depth;
        half_size.x *= max(abs(flip), 0.08);
        half_size = min(half_size, vec2(0.22 * cell));
        vec2 e = abs(r) - half_size;
        float sd = length(max(e, 0.0)) + min(max(e.x, e.y), 0.0);
        float cover = clamp(0.5 - sd / px, 0.0, 1.0);
        if (cover <= 0.0) {
            continue;
        }
        vec3 c = confetti_colour(hash(seed + 11.0)) * (0.55 + 0.45 * abs(flip)) * (1.0 - 0.12 * fl);
        col = mix(col, c, cover * I);
    }
    return col;
}
