#version 450
// A layer on its quad: during a flat transition the previous slide's texture is blended in with
// one of transitions/*.glsl. CMake joins this file, transitions/*.glsl and main.glsl into one shader.
// The pass's parameters (gpu.hpp LayerQuadPass): the same block in quad.vert and quad/head.glsl.
layout(std140, binding = 0) uniform QuadBlock {
    mat4 u_mvp;
    vec2 u_px;  // layer size in pixels
    float u_opacity;
    int u_trans;
    float u_p;
    float u_seed;
};
layout(binding = 2) uniform sampler2D u_tex;
layout(binding = 3) uniform sampler2D u_from;
layout(binding = 4) uniform sampler2D u_chrome;  // footer and progress bar (premultiplied): on top, never blended
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_color;
float hash(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}
float edge(float v) { return clamp(v / 0.025 + 0.5, 0.0, 1.0); }
