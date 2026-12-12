#version 450
// One triangle covering the target; v_ndc is the position in normalised device coordinates.
#ifdef VULKAN
#define VERTEX_ID gl_VertexIndex  // the same here: no base vertex
#else
#define VERTEX_ID gl_VertexID
#endif
layout(location = 0) out vec2 v_ndc;
void main() {
    vec2 p = vec2(float((VERTEX_ID << 1) & 2), float(VERTEX_ID & 2));
    v_ndc = p * 2.0 - 1.0;
    gl_Position = vec4(v_ndc, 0.0, 1.0);
}
