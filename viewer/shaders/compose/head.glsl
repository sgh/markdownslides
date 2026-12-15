#version 450
// The slide's final image: background (theme colour or animated backdrop), then its content with
// shader effects. The content texture is premultiplied and mipmapped; coarse mip levels serve as
// blurred copies for glows, shadows and the glass effect's surface normals. CMake joins this file,
// backgrounds/*.glsl, backdrop.glsl, content.glsl, effects/*.glsl and main.glsl into one shader.
// The pass's parameters (gpu.hpp ComposePass).
layout(std140, binding = 0) uniform ComposeBlock {
    vec3 u_clear;
    int u_effect;
    vec3 u_c0;
    // Animation phases, accumulated frame by frame (time x speed), so that changing a speed
    // changes how fast things move from now on instead of jumping to another point of it.
    float u_bg_t;      // background
    vec3 u_c1;
    float u_cloud_t;   // background: its nebulae (stars)
    vec3 u_c2;
    float u_fx_t;      // content effects
    vec2 u_size;
    float u_ripple_t;  // ripple (its own speed)
    float u_shine_t;   // shine (its own interval)
    float u_glitch_t;  // glitch (its own rate)
    float u_scale;
    float u_intensity;
    int u_fx;
    float u_fx_intensity;
    // A ::: effect section's pass: the background is the slide's picture so far, not its backdrop.
    int u_under_mode;
    float u_top_level;  // the content texture's smallest mip level
    float u_res;        // target pixels per layer pixel (below 1: drawn at a reduced scale)
    // A crawl on the slide: where its plane's horizon is (fraction of the height from the top),
    // so glows and shadows shrink into the distance with its text; below 0: no crawl.
    float u_crawl_horizon;
    float u_fire_t;  // flame and fireworks (paused, it slows to a stop as they die out)
    float u_flame_drift;  // how fast the burning content scrolls left (a marquee), widths per second
    float u_pause_fade;   // 1, easing to 0 when paused: flames die out
    float u_fireworks_t;  // fireworks and confetti (paused, it runs on a while, launching nothing new)
    // The glow: 0 worked out here; 1 this pass only works it out (into a smaller target, whose
    // pixels are u_frag_scale of the content's); 2 read from u_glow.
    int u_glow_mode;
    float u_frag_scale;
    // Effect properties (layout: common/effect_slots.hpp): 0..3 the background's (speed, scale,
    // intensity, its own), then four per content effect: glow 4, shadow 8, shine 12, ripple 16,
    // glitch 20, hologram 24, glass 28, outline 32, text-color 36, fireworks 40, flame 44,
    // confetti 48, snow 52 (drawn by the viewer, not here); the background's second own 56,
    // crawl.speed 57.
    float u_p[58];
};
layout(binding = 2) uniform sampler2D u_content;
layout(binding = 3) uniform sampler2D u_under;
layout(binding = 4) uniform sampler2D u_glow;
layout(location = 0) out vec4 o_color;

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
