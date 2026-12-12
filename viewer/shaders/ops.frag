#version 450
// The pass's parameters (gpu.hpp OpsPass): the same block in ops.vert and ops.frag.
layout(std140, binding = 0) uniform OpsBlock {
    vec2 u_layer;  // layer size in pixels
    float u_res;   // target pixels per layer pixel (below 1: the slide is drawn at a reduced scale)
};
layout(binding = 2) uniform sampler2D u_atlas;
layout(location = 0) in vec2 v_local;
layout(location = 1) in vec4 v_color;
layout(location = 2) in vec4 v_color2;
layout(location = 3) in vec4 v_rect;
layout(location = 4) flat in int v_kind;
layout(location = 0) out vec4 o_color;
void main() {
    if (v_kind == 0) {
        vec2 q = abs(v_local) - v_rect.xy + v_rect.z;
        float d = (length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - v_rect.z) * u_res;  // in target pixels
        vec4 col = vec4(v_color.rgb * v_color.a, v_color.a) * clamp(0.5 - d, 0.0, 1.0);
        if (v_rect.w > 0.0) {
            float sd = abs(d + v_rect.w * 0.5 * u_res) - v_rect.w * 0.5 * u_res;
            vec4 s = vec4(v_color2.rgb * v_color2.a, v_color2.a) * clamp(0.5 - sd, 0.0, 1.0);
            col = s + col * (1.0 - s.a);
        }
        o_color = col;
    } else if (v_kind == 1) {
        float a = texture(u_atlas, v_local).a;
        a = pow(a, 0.85);  // a touch heavier: linear blending makes light-on-dark text look thin
        o_color = vec4(v_color.rgb * v_color.a, v_color.a) * a;
    } else {
        o_color = texture(u_atlas, v_local) * v_color.a;
    }
}
