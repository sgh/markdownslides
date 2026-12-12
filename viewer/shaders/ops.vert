#version 450
// Display lists: one quad per rectangle or glyph, in layer pixels (y down). Rectangles are rounded
// boxes evaluated as signed distance fields (fill and outline, anti-aliased); glyphs come from the
// text atlas. Output is premultiplied.
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec2 a_local;
layout(location = 2) in vec4 a_color;
layout(location = 3) in vec4 a_color2;
layout(location = 4) in vec4 a_rect;
layout(location = 5) in float a_kind;
layout(location = 6) in float a_w;  // depth: 1 for flat ops, > 1 for crawl glyphs further away
// The pass's parameters (gpu.hpp OpsPass): the same block in ops.vert and ops.frag.
layout(std140, binding = 0) uniform OpsBlock {
    vec2 u_layer;  // layer size in pixels
    float u_res;   // target pixels per layer pixel (below 1: the slide is drawn at a reduced scale)
};
layout(location = 0) out vec2 v_local;
layout(location = 1) out vec4 v_color;
layout(location = 2) out vec4 v_color2;
layout(location = 3) out vec4 v_rect;
layout(location = 4) flat out int v_kind;
void main() {
    v_local = a_local;
    v_color = a_color;
    v_color2 = a_color2;
    v_rect = a_rect;
    v_kind = int(a_kind + 0.5);
    // Multiplying by w makes the GPU interpolate the glyph perspective-correctly across a
    // trapezoid (crawl text on its tilted plane); the position on screen is unchanged.
    gl_Position = vec4(vec2(a_pos.x / u_layer.x * 2.0 - 1.0, 1.0 - a_pos.y / u_layer.y * 2.0) * a_w, 0.0, a_w);
}
