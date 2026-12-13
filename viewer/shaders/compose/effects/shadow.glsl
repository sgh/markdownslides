// shadow: soft, offset down and to the right. Darkens the background `col` under the content.
vec3 shadow_effect(vec3 col, vec2 uv, float aspect, float plane, float plane_lod) {
    float I = u_fx_intensity;
    float ang = radians(u_p[11]);  // direction the shadow falls, clockwise from +x on screen
    float dist = 0.0134 * u_p[10] * plane;
    vec2 off = vec2(-cos(ang) * dist / aspect, sin(ang) * dist);
    // A fine blur level: a soft edge close to the strokes, not a smudge around the words.
    float sa = blurred(uv + off, 3.0 + log2(u_p[9]) + plane_lod + size_lod()).a;
    float sk = 0.38 * u_p[8] * clamp(sa * 1.4, 0.0, 1.0) * min(I, 1.5);
    if (sk >= 0.0) col *= 1.0 - clamp(sk, 0.0, 1.0);
    else col += (vec3(1.0) - col) * clamp(-sk, 0.0, 1.0) * 0.7;  // strength < 0: cast light
    return col;
}
