#version 450
layout(std140, binding = 0) uniform PictureBlock {
    vec4 u_fill;  // used when u_solid != 0
    int u_solid;
};
layout(binding = 2) uniform sampler2D u_tex;
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_color;
void main() {
    o_color = u_solid != 0 ? u_fill : texture(u_tex, v_uv);
}
