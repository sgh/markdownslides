#version 450
// Native graphics are drawn over a layer in layer pixels (y down from the top edge).
layout(location = 0) in vec2 a_pos;
// Where the rectangle goes: the same block in rect.vert and the shaders drawn with it.
layout(std140, binding = 1) uniform RectBlock {
    vec4 u_rect;   // x, y (from the top), width, height in layer pixels
    vec2 u_layer;  // layer size in pixels
};
layout(location = 0) out vec2 v_uv;
void main() {
    v_uv = a_pos + 0.5;
    vec2 p = u_rect.xy + v_uv * u_rect.zw;
    gl_Position = vec4(p.x / u_layer.x * 2.0 - 1.0, 1.0 - p.y / u_layer.y * 2.0, 0.0, 1.0);
}
