#version 330 core
uniform vec2 u_size;
uniform int u_effect;
uniform vec3 u_clear;
uniform vec3 u_c0;
uniform vec3 u_c1;
uniform vec3 u_c2;
// Animation phases, accumulated frame by frame (time x speed), so that changing a speed changes
// how fast things move from now on instead of jumping to another point of the animation.
uniform float u_bg_t;      // background
uniform float u_cloud_t;   // background: its nebulae (stars)
uniform float u_fx_t;      // content effects
uniform float u_ripple_t;  // ripple (its own speed)
uniform float u_shine_t;   // shine (its own interval)
uniform float u_glitch_t;  // glitch (its own rate)
uniform float u_scale;
uniform float u_intensity;
uniform sampler2D u_content;
uniform int u_fx;
uniform float u_fx_intensity;
// Effect properties (layout: common/effect_slots.hpp): 0..3 the background's (speed, scale,
// intensity, its own), then four per content effect: glow 4, shadow 8, shine 12, ripple 16,
// glitch 20, hologram 24, glass 28, outline 32.
uniform float u_p[38];
// A ::: effect section's pass: the background is the slide's picture so far, not its backdrop.
uniform int u_under_mode;
uniform float u_top_level;  // the content texture's smallest mip level
uniform float u_res;        // target pixels per layer pixel (below 1: drawn at a reduced scale)
// A crawl on the slide: where its plane's horizon is (fraction of the height from the top), so
// glows and shadows shrink into the distance with its text; below 0: no crawl.
uniform float u_crawl_horizon;
uniform sampler2D u_under;
out vec4 o_color;

float hash(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}
float noise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(i), hash(i + vec2(1, 0)), u.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), u.x), u.y);
}
float fbm(vec2 p) {
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 5; ++i) {
        v += a * noise(p);
        p = p * 2.03 + vec2(1.7, 9.2);
        a *= 0.5;
    }
    return v;
}
