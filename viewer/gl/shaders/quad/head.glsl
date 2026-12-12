#version 330 core
uniform sampler2D u_tex;
uniform sampler2D u_from;
uniform float u_opacity;
uniform int u_trans;
uniform float u_p;
uniform float u_seed;
uniform vec2 u_px;  // layer size in pixels
uniform sampler2D u_chrome;  // footer and progress bar (premultiplied): on top, never blended
in vec2 v_uv;
out vec4 o_color;
float hash(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}
float edge(float v) { return clamp(v / 0.025 + 0.5, 0.0, 1.0); }
