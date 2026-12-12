#version 450
layout(std140, binding = 0) uniform BlitBlock {
    ivec2 u_origin;
};
layout(binding = 2) uniform sampler2D u_tex;
layout(location = 0) out vec4 o_color;
void main() {
    o_color = texelFetch(u_tex, ivec2(gl_FragCoord.xy) - u_origin, 0);
}
