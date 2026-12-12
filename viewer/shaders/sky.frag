#version 450
// Space behind the slides: a soft gradient and stars fixed to directions, so they drift past as
// the camera turns and travels.
layout(std140, binding = 0) uniform SkyBlock {
    vec3 u_right;
    vec3 u_up;
    vec3 u_forward;
    vec2 u_tan;
};
layout(location = 0) in vec2 v_ndc;
layout(location = 0) out vec4 o_color;
float hash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
void main() {
    vec3 d = normalize(u_forward + v_ndc.x * u_tan.x * u_right + v_ndc.y * u_tan.y * u_up);
    vec3 col = mix(vec3(0.010, 0.012, 0.020), vec3(0.030, 0.040, 0.075), d.y * 0.5 + 0.5);
    vec2 sph = vec2(atan(d.z, d.x), asin(clamp(d.y, -1.0, 1.0))) * 90.0;
    vec2 cell = floor(sph);
    vec2 f = fract(sph);
    float h = hash(cell);
    if (h > 0.965) {
        vec2 centre = vec2(hash(cell + 1.3), hash(cell + 7.1)) * 0.6 + 0.2;
        float glow = smoothstep(0.16, 0.0, length(f - centre));
        col += vec3(0.75, 0.80, 1.0) * glow * (h - 0.965) / 0.035;
    }
    o_color = vec4(col, 1.0);
}
