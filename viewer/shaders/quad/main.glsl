// A layer on its quad; during a flat transition (transitions/*.glsl) the previous slide is
// blended in. The footer and progress bar go on top, never blended.
void main() {
    vec2 uv = v_uv;
    vec4 c = texture(u_tex, uv);
    if (u_trans != 0) {
        float p = smoothstep(0.0, 1.0, clamp(u_p, 0.0, 1.0));
        vec4 a = texture(u_from, uv);
        float aspect = u_px.x / u_px.y;
        if (u_trans <= 4) c = transition_wipe(uv, a, c, p, aspect);
        else if (u_trans <= 8) c = transition_slide(uv, a, c, p, aspect);
        else if (u_trans == 9) c = transition_dissolve(uv, a, c, p, aspect);
        else if (u_trans == 10) c = transition_fade(uv, a, c, p, aspect);
        else if (u_trans == 11) c = transition_blinds(uv, a, c, p, aspect);
        else if (u_trans == 12) c = transition_iris(uv, a, c, p, aspect);
        else if (u_trans == 13) c = transition_matrix(uv, a, c, p, aspect);
        else if (u_trans == 14) c = transition_explode(uv, a, c, p, aspect);
        else if (u_trans == 15) c = transition_melt(uv, a, c, p, aspect);
        else if (u_trans == 16 || u_trans == 17) c = transition_zoom(uv, a, c, p, aspect);
    }
    vec4 k = texture(u_chrome, uv);
    c = vec4(k.rgb + c.rgb * (1.0 - k.a), k.a + c.a * (1.0 - k.a));
    o_color = vec4(c.rgb, c.a * u_opacity);
}
