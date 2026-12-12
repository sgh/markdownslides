#version 450
layout(location = 0) in vec2 a_pos;
// The pass's parameters (gpu.hpp LayerQuadPass): the same block in quad.vert and quad/head.glsl.
layout(std140, binding = 0) uniform QuadBlock {
    mat4 u_mvp;
    vec2 u_px;  // layer size in pixels
    float u_opacity;
    int u_trans;
    float u_p;
    float u_seed;
};
layout(location = 0) out vec2 v_uv;
void main() {
    v_uv = a_pos + 0.5;
    gl_Position = u_mvp * vec4(a_pos, 0.0, 1.0);
}
