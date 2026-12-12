// background: gradient - two tints drifting round the slide
// p: centred, 1 = the slide height; q: p times background.scale; t: the background clock.
vec3 background_gradient(vec2 p, vec2 q, float t) {
    vec3 col = u_c0;
    float a = t * 0.15;
    float k = dot(q, vec2(cos(a), sin(a))) + 0.5 + 0.12 * u_p[3] * sin(t * 0.4 + q.y * 2.0);
    col = mix(mix(u_c0, u_c1, 0.45), mix(u_c0, u_c2, 0.45), smoothstep(0.0, 1.0, k));
    return col;
}
