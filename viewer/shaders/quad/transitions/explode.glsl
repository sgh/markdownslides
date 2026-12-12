// The shard (Voronoi cell, about `size` across) at q: its id, and how far q is from its border.
vec2 shard(vec2 q, float size, out float border) {
    vec2 g = q / size;
    vec2 base = floor(g);
    float f1 = 1e9;
    float f2 = 1e9;
    vec2 best = base;
    for (int j = -1; j <= 1; ++j) {
        for (int i = -1; i <= 1; ++i) {
            vec2 cell = base + vec2(float(i), float(j));
            vec2 pt = cell + 0.15 + 0.7 * vec2(hash(cell + u_seed), hash(cell * 1.7 + 3.1 + u_seed));
            float d = length(g - pt);
            if (d < f1) {
                f2 = f1;
                f1 = d;
                best = cell;
            } else if (d < f2) {
                f2 = d;
            }
        }
    }
    border = (f2 - f1) * size;
    return best;
}

// transition: explode (14): the old slide is blown apart into shards.
vec4 transition_explode(vec2 uv, vec4 a, vec4 c, float p, float aspect) {
    // Explosion: the old slide cracks into shards that are blown out from a point near
    // the middle, growing (towards you), spinning and falling as they go, and fading.
    // Every shard belongs to one of six motion classes; a pixel undoes each class's
    // motion in turn and shows the shard found there if it is of that class.
    float t = clamp(u_p, 0.0, 1.0);
    // Blown apart at once, fast at first; the shards slow down but never stop (a pause
    // in the motion reads as a stall), and they keep falling.
    float e = 0.6 * (1.0 - pow(1.0 - t, 2.2)) + 0.4 * t;
    vec2 P = uv * vec2(aspect, 1.0);
    vec2 C = vec2(aspect * 0.5, 0.5) + (vec2(hash(vec2(u_seed, 1.0)), hash(vec2(u_seed, 2.0))) - 0.5) * 0.12;
    float size = 0.13;
    float fade = 1.0 - smoothstep(0.45, 0.95, t);
    vec4 hit = vec4(0.0);
    for (int i = 5; i >= 0 && hit.a == 0.0; --i) {
        float fi = float(i);
        float s = 1.0 + e * (0.25 + 0.35 * fi);
        float ang = (hash(vec2(fi, u_seed + 4.0)) - 0.5) * 1.4 * e;
        float dir = 6.2832 * (fi + hash(vec2(fi, u_seed))) / 6.0;
        vec2 T = vec2(cos(dir), sin(dir)) * e * (0.12 + 0.05 * fi) - vec2(0.0, 0.45 * t * t);
        vec2 Q = P - T - C;
        Q = mat2(cos(ang), sin(ang), -sin(ang), cos(ang)) * Q / s + C;
        if (Q.x < 0.0 || Q.y < 0.0 || Q.x > aspect || Q.y > 1.0) continue;
        float border;
        vec2 id = shard(Q, size, border);
        if (floor(hash(id * 2.3 + u_seed) * 6.0) != fi) continue;
        vec4 src = texture(u_from, Q / vec2(aspect, 1.0));
        // Unlit away from the blast, hot along the cracks at first.
        float heat = (1.0 - smoothstep(0.0, 0.006 + 0.01 * t, border)) * (1.0 - smoothstep(0.0, 0.35, t));
        vec3 rgb = src.rgb * (1.0 - 0.35 * e * hash(id + 9.0)) + vec3(1.0, 0.55, 0.15) * heat * src.a;
        // Premultiplied: colour and alpha fade together (a hairline gap opens between shards).
        float k = fade * smoothstep(0.0, 0.004, border + 0.004 * (1.0 - e));
        hit = vec4(rgb * k, src.a * k);
    }
    // The flash of the blast, from its centre.
    float r = length(P - C);
    vec3 flash = vec3(1.0, 0.8, 0.5) * exp(-t * 9.0) * exp(-r * r * 6.0) * 0.9;
    c = vec4(hit.rgb + c.rgb * (1.0 - hit.a) + flash * c.a, hit.a + c.a * (1.0 - hit.a));
    return c;
}
