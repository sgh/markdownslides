#include "renderer.hpp"

#define GL_GLEXT_PROTOTYPES 1
#include <GL/glcorearb.h>

#include <algorithm>
#include <chrono>
#include <format>
#include <cmath>
#include <cstring>

namespace tsv {

namespace {

constexpr GLenum kMaxAnisotropy = 0x84FE;     // GL_TEXTURE_MAX_ANISOTROPY(_EXT)
constexpr GLenum kMaxMaxAnisotropy = 0x84FF;  // GL_MAX_TEXTURE_MAX_ANISOTROPY(_EXT)
constexpr std::size_t kOpsFloats = 18;        // floats per display-list vertex

constexpr const char* kFullscreenVs = R"(#version 330 core
out vec2 v_ndc;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    v_ndc = p * 2.0 - 1.0;
    gl_Position = vec4(v_ndc, 0.0, 1.0);
}
)";

// Display lists: one quad per rectangle or glyph, in layer pixels (y down). Rectangles are rounded
// boxes evaluated as signed distance fields (fill and outline, anti-aliased); glyphs come from the
// text atlas. Output is premultiplied.
constexpr const char* kOpsVs = R"(#version 330 core
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec2 a_local;
layout(location = 2) in vec4 a_color;
layout(location = 3) in vec4 a_color2;
layout(location = 4) in vec4 a_rect;
layout(location = 5) in float a_kind;
layout(location = 6) in float a_w;  // depth: 1 for flat ops, > 1 for crawl glyphs further away
uniform vec2 u_layer;
out vec2 v_local;
out vec4 v_color;
out vec4 v_color2;
out vec4 v_rect;
flat out int v_kind;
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
)";

constexpr const char* kOpsFs = R"(#version 330 core
uniform sampler2D u_atlas;
uniform float u_res;  // target pixels per layer pixel (below 1: the slide is drawn at a reduced scale)
in vec2 v_local;
in vec4 v_color;
in vec4 v_color2;
in vec4 v_rect;
flat in int v_kind;
out vec4 o_color;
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
)";

// The slide's final image: background (theme colour or animated backdrop), then its content with
// shader effects. The content texture is premultiplied and mipmapped; coarse mip levels serve as
// blurred copies for glows, shadows and the glass effect's surface normals.
constexpr const char* kComposeFs = R"(#version 330 core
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
// Effect properties (layout: src/effect_params.hpp): 0..3 the background's (speed, scale,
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

vec3 backdrop(vec2 fc) {
    if (u_under_mode == 1) {
        return texture(u_under, clamp(fc / u_size, vec2(0.0), vec2(1.0))).rgb;
    }
    if (u_effect == 0) {
        return u_clear;
    }
    vec2 p = (fc - 0.5 * u_size) / u_size.y;
    vec2 q = p * u_scale;
    float t = u_bg_t;
    vec3 col = u_c0;
    if (u_effect == 1) {  // gradient: two tints drifting round the slide
        float a = t * 0.15;
        float k = dot(q, vec2(cos(a), sin(a))) + 0.5 + 0.12 * u_p[3] * sin(t * 0.4 + q.y * 2.0);
        col = mix(mix(u_c0, u_c1, 0.45), mix(u_c0, u_c2, 0.45), smoothstep(0.0, 1.0, k));
    } else if (u_effect == 2) {  // aurora: curtains of light
        for (int i = 0; i < 3; ++i) {
            float fi = float(i);
            float x = q.x * 1.2 + fi * 1.7;
            float centre = 0.12 + u_p[3] - fi * 0.09 + 0.10 * sin(x * 1.3 + t * 0.25 + fi) +
                           0.08 * (fbm(vec2(x * 0.8 + t * 0.05, fi * 3.1)) - 0.5);
            float d = q.y - centre;
            float band = d > 0.0 ? exp(-d * 7.0) : exp(d * 40.0);
            float rays = 0.55 + 0.45 * noise(vec2(q.x * 28.0 + fi * 5.0, t * 0.35));
            col += mix(u_c1, u_c2, clamp(fi * 0.5 + 0.25 * sin(t * 0.2 + x), 0.0, 1.0)) * band * rays * 0.5;
        }
    } else if (u_effect == 3) {  // plasma
        vec2 r = q * 3.0 * u_p[3];
        float v = sin(r.x + t) + sin(r.y * 1.3 - t * 0.8) + sin((r.x + r.y) * 0.7 + t * 0.6) +
                  sin(length(r - vec2(2.0 * sin(t * 0.3), 2.0 * cos(t * 0.4))) * 1.5);
        col = mix(u_c0, mix(u_c1, u_c2, 0.5 + 0.5 * sin(v * 1.1)), 0.35 + 0.15 * sin(v));
    } else if (u_effect == 4) {  // waves rolling along the bottom
        for (int i = 0; i < 5; ++i) {
            float fi = float(i);
            float y = -0.05 - fi * 0.075 + 0.04 * u_p[3] * sin(q.x * (2.2 + fi * 0.7) + t * (0.5 + fi * 0.15) + fi * 1.3) +
                      0.02 * u_p[3] * sin(q.x * 5.1 - t * 0.9 + fi);
            vec3 wc = mix(u_c1, u_c2, fi / 4.0);
            col = mix(col, mix(u_c0, wc, 0.22 + fi * 0.06), smoothstep(0.004, -0.004, q.y - y));
            col += wc * 0.25 * exp(-abs(q.y - y) * 180.0);
        }
    } else if (u_effect == 5) {  // stars drifting in front of faint nebulae
        float ct = u_cloud_t * 2.5;  // the nebulae drift at their own speed (stars.clouds)
        col += (u_c2 - u_c0) * 0.18 * smoothstep(0.3, 0.9, fbm(q * 1.5 + vec2(ct * 0.04, 0.0)));
        col += (u_c1 - u_c0) * 0.12 * smoothstep(0.4, 1.0, fbm(q * 2.3 - vec2(0.0, ct * 0.03) + 5.0));
        for (int l = 0; l < 3; ++l) {
            float fl = float(l);
            vec2 uv = q * (14.0 + fl * 10.0) + vec2(t * (0.15 + fl * 0.12), fl * 13.0);
            vec2 id = floor(uv);
            float h = hash(id + fl * 31.0);
            if (h > 1.0 - 0.18 * u_p[3]) {
                vec2 pos = vec2(hash(id + 1.3), hash(id + 7.1)) * 0.7 + 0.15;
                float d = length(fract(uv) - pos);
                float tw = 0.6 + 0.4 * sin(t * (1.5 + h * 3.0) + h * 40.0);
                float size = 0.04 + 0.06 * (1.0 - fl / 3.0);
                col += mix(vec3(1.0), u_c1, 0.3) * smoothstep(size, 0.0, d) * tw * (1.0 - fl * 0.25);
            }
        }
    } else if (u_effect == 6) {  // bokeh: soft discs floating upwards
        float aspect = u_size.x / u_size.y;
        col += (u_c1 - u_c0) * 0.08 * (0.5 + p.y);
        for (int i = 0; i < 28; ++i) {
            float fi = float(i);
            float h1 = hash(vec2(fi, 1.7));
            float h2 = hash(vec2(fi, 5.3));
            float h3 = hash(vec2(fi, 9.1));
            float r = (0.03 + 0.09 * h3) * u_p[3] / u_scale;
            float y = fract(h2 + t * (0.015 + 0.03 * h1)) * (1.0 + 4.0 * r) - 0.5 - 2.0 * r;
            float x = (h1 - 0.5) * aspect + 0.05 * sin(t * 0.3 + fi);
            float d = length(p - vec2(x, y));
            float a = smoothstep(r, r * 0.8, d) * (0.10 + 0.08 * h2) + smoothstep(r, r * 0.93, d) * smoothstep(r * 0.85, r * 0.95, d) * 0.05;
            col = mix(col, mix(u_c1, u_c2, h3), a);
        }
    } else if (u_effect == 7) {  // grid: a retro horizon
        float horizon = -0.02 + u_p[3];
        float hy = p.y - horizon;
        if (hy < 0.0) {
            float depth = 0.25 / -hy;
            vec2 g = vec2(p.x * depth, depth + t * 0.6) * 2.0 * u_scale;
            vec2 gl = abs(fract(g - 0.5) - 0.5) / fwidth(g);
            float line = 1.0 - min(min(gl.x, gl.y), 1.0);
            col = mix(u_c0 * 0.8, u_c2, 0.08) + u_c1 * line * exp(-depth * 0.12) * 0.8;
        } else {
            col = mix(u_c0, mix(u_c0, u_c2, 0.35), smoothstep(0.5, 0.0, hy));
            vec2 sun = p - vec2(0.0, horizon + 0.17);
            float sd = length(sun);
            float cut = fract(hy * 28.0 - t * 0.4) > mix(0.0, 0.7, smoothstep(0.17, 0.0, hy)) ? 1.0 : 0.0;
            float sm = smoothstep(0.17, 0.168, sd) * cut;
            col = mix(col, mix(u_c2, u_c1, clamp(hy / 0.34, 0.0, 1.0)), sm * 0.85);
        }
        col += u_c2 * 0.3 * exp(-abs(hy) * 60.0);
    } else if (u_effect == 8) {  // clouds: drifting, folded noise
        float ct = t * 2.5;
        vec2 w = q * 2.2 * u_p[3] + vec2(ct * 0.04, ct * 0.015);
        float f = fbm(w + fbm(w * 0.7 + ct * 0.02) * 1.5);
        col = mix(u_c0, u_c1, smoothstep(0.35, 0.95, f) * 0.45);
        col = mix(col, u_c2, smoothstep(0.6, 1.0, f) * 0.35);
    }
    return u_c0 + (col - u_c0) * u_intensity;
}

bool fx(int bit) { return (u_fx & (1 << bit)) != 0; }
vec4 content(vec2 uv) { return texture(u_content, uv); }
// One mip level with cubic B-spline filtering (four bilinear taps): plain linear filtering of a
// coarse level shows its texels as soft squares, which a strong glow makes plain to see.
vec4 bspline_level(vec2 uv, float level) {
    vec2 size = vec2(textureSize(u_content, int(level)));
    vec2 st = uv * size - 0.5;
    vec2 i = floor(st);
    vec2 f = st - i;
    vec2 f2 = f * f;
    vec2 f3 = f2 * f;
    vec2 w0 = (1.0 - 3.0 * f + 3.0 * f2 - f3) / 6.0;
    vec2 w1 = (4.0 - 6.0 * f2 + 3.0 * f3) / 6.0;
    vec2 w2 = (1.0 + 3.0 * f + 3.0 * f2 - 3.0 * f3) / 6.0;
    vec2 w3 = f3 / 6.0;
    vec2 g0 = w0 + w1;
    vec2 g1 = w2 + w3;
    vec2 h0 = (i - 0.5 + w1 / g0) / size;
    vec2 h1 = (i + 1.5 + w3 / g1) / size;
    return g0.y * (g0.x * textureLod(u_content, vec2(h0.x, h0.y), level) +
                   g1.x * textureLod(u_content, vec2(h1.x, h0.y), level)) +
           g1.y * (g0.x * textureLod(u_content, vec2(h0.x, h1.y), level) +
                   g1.x * textureLod(u_content, vec2(h1.x, h1.y), level));
}
// The content blurred: mip level `lod` (fractional: between two levels), smoothly filtered.
vec4 blurred(vec2 uv, float lod) {
    float top = u_top_level;
    lod = clamp(lod + log2(u_res), 0.0, top);  // levels are counted at full scale
    float l0 = floor(lod);
    float l1 = min(l0 + 1.0, top);
    return mix(bspline_level(uv, l0), bspline_level(uv, l1), lod - l0);
}

// The content blurred like blurred(uv, lod), but steady when the content moves: one coarse mip
// level sampled at a point shifts its weight from texel to texel as text slides across the
// texel grid, which makes a glow on moving text (a crawl, a marquee) pulse. Here nine samples of
// a level 1.5 finer (texels about a third the size), the centre and a ring, cover the same width.
vec4 steady_blurred(vec2 uv, float lod) {
    float top = u_top_level;
    float l = clamp(lod + log2(u_res), 0.0, top);
    float fine = max(l - 2.0, 0.0);
    // Radius of the outer ring in texture coordinates: about the blur width of level l.
    vec2 r = 0.9 * exp2(l) / vec2(textureSize(u_content, 0));
    // The centre, 6 samples at half the radius and 10 on the rim, weighted like a Gaussian.
    vec4 sum = textureLod(u_content, uv, fine);
    float total = 1.0;
    for (int i = 0; i < 6; ++i) {
        float a = float(i) * 1.047198;
        sum += textureLod(u_content, uv + vec2(cos(a), sin(a)) * r * 0.5, fine) * 0.72;
    }
    total += 6.0 * 0.72;
    for (int i = 0; i < 10; ++i) {
        float a = float(i) * 0.628319 + 0.314159;
        sum += textureLod(u_content, uv + vec2(cos(a), sin(a)) * r, fine) * 0.28;
    }
    total += 10.0 * 0.28;
    return sum / total;
}

void main() {
    vec2 fc = gl_FragCoord.xy;
    vec2 uv = fc / u_size;
    vec2 px = 1.0 / u_size;
    float t = u_fx_t;
    float I = u_fx_intensity;
    float aspect = u_size.x / u_size.y;

    // Distortions move where the content is sampled.
    vec2 cuv = uv;
    if (fx(3)) {  // ripple: rings travelling out from the centre
        vec2 d = (uv - 0.5) * vec2(aspect, 1.0);
        float r = length(d);
        cuv += (d / max(r, 1e-4)) * sin(r * 38.0 / u_p[17] - u_ripple_t * 3.2) * 0.0035 * u_p[16] * I *
               smoothstep(u_p[19], 0.1 * u_p[19], r) / vec2(aspect, 1.0);
    }
    if (fx(5)) {  // hologram: a slow horizontal wobble
        cuv.x += sin(uv.y * 24.0 + t * 2.3) * 0.0015 * u_p[27] * I;
    }
    vec4 c;
    if (fx(4)) {  // glitch: shifted slices and a colour split
        float band = floor(uv.y * u_p[23]);
        float tick = floor(u_glitch_t * 7.0);
        float g = step(0.9, hash(vec2(band, tick)));
        float off = (hash(vec2(band, tick + 3.0)) - 0.5) * 0.07 * u_p[20] * g * I;
        // amount scales the whole glitch (0 = none); split is the colour fringe's share of it
        float ca = (0.0015 + 0.005 * g) * u_p[22] * u_p[20] * I;
        vec4 r = content(cuv + vec2(off + ca, 0.0));
        vec4 gg = content(cuv + vec2(off, 0.0));
        vec4 b = content(cuv + vec2(off - ca, 0.0));
        c = vec4(r.r, gg.g, b.b, max(max(r.a, gg.a), b.a));
    } else {
        c = content(cuv);
    }
    if (fx(5)) {  // hologram: cyan tint, scanlines, flicker
        float lum = dot(c.rgb, vec3(0.3, 0.59, 0.11)) / max(c.a, 1e-3);
        c.rgb = mix(c.rgb, vec3(0.35, 0.9, 1.0) * c.a * (0.55 + 0.6 * lum), clamp(0.75 * u_p[24] * I, 0.0, 1.0));
        float sd = clamp(0.28 * u_p[25], 0.0, 1.0);
        float scan = 1.0 - sd + sd * sin(fc.y / u_res * 1.7 - t * 7.0);
        float flicker = 1.0 - 0.07 * u_p[26] + 0.07 * u_p[26] * sin(t * 37.0) * sin(t * 13.0);
        c *= scan * flicker;
    }

    vec3 col = backdrop(fc);
    // On a crawl's plane the text shrinks towards the horizon: its glow and shadow shrink with it
    // (the plane's scale at this height; 1 = as laid out flat, up to 2 near the bottom edge).
    float plane = 1.0;
    if (u_crawl_horizon >= 0.0) {
        plane = clamp(((1.0 - uv.y) - u_crawl_horizon) / (1.0 - u_crawl_horizon), 0.05, 2.0);
    }
    float plane_lod = log2(plane);
    if (fx(1)) {  // shadow: soft, offset down and to the right
        float ang = radians(u_p[11]);  // direction the shadow falls, clockwise from +x on screen
        float dist = 0.0134 * u_p[10] * plane;
        vec2 off = vec2(-cos(ang) * dist / aspect, sin(ang) * dist);
        // A fine blur level: a soft edge close to the strokes, not a smudge around the words.
        float sa = blurred(uv + off, 3.0 + log2(u_p[9]) + plane_lod).a;
        float sk = 0.38 * u_p[8] * clamp(sa * 1.4, 0.0, 1.0) * min(I, 1.5);
        if (sk >= 0.0) col *= 1.0 - clamp(sk, 0.0, 1.0);
        else col += (vec3(1.0) - col) * clamp(-sk, 0.0, 1.0) * 0.7;  // strength < 0: cast light
    }
    if (fx(0)) {  // glow: blurred content added as light, gently breathing
        float lr = log2(u_p[5]) + plane_lod;
        // Mostly the wide levels: a halo around text, not a fog in the gaps between letters.
        vec4 near = steady_blurred(uv, 2.5 + lr);
        vec4 wide = steady_blurred(uv, 5.5 + lr);
        vec4 g = near * 0.18 + steady_blurred(uv, 4.0 + lr) * 0.45 + wide * 0.55;
        // Where text is dense the glow adds up: damp it there, so each glyph stays separate (a
        // line's letters close together: the near level) and a block of lines gets a halo at its
        // edges instead of a fog over it (many lines close together: the wide level).
        g /= 1.0 + 2.0 * near.a + 3.0 * wide.a;
        // Gently breathing, except on a crawl: its text is moving already, and a glow that swells
        // on top of that looks like flicker.
        float pulse = u_crawl_horizon >= 0.0 ? 0.0 : 0.15 * u_p[6];
        float gk = 0.9 * u_p[4] * I * (1.0 - pulse + pulse * sin(t * 2.0));
        if (gk >= 0.0) col += g.rgb * gk;
        else col *= 1.0 - clamp(-gk * g.a * 0.6, 0.0, 0.95);  // strength < 0: a dark halo
    }
    if (fx(6)) {  // glass: the content becomes clear glass that refracts the background
        // A smooth height field (blurred coverage) makes every stroke a rounded lens: its slope
        // bends the background seen through it, and catches the light near the edges.
        float l = 2.5;
        float h = blurred(uv, l).a;
        vec2 d = px * 3.0;
        vec2 n = vec2(blurred(uv + vec2(d.x, 0.0), l).a - blurred(uv - vec2(d.x, 0.0), l).a,
                      blurred(uv + vec2(0.0, d.y), l).a - blurred(uv - vec2(0.0, d.y), l).a);
        vec3 refr = backdrop(fc - n * u_size.y * 0.03 * u_p[28] * I);
        vec3 nn = normalize(vec3(-n * 4.0, 1.0));
        float L = u_p[29];
        float spec = pow(max(dot(nn, normalize(vec3(-0.45, 0.55, 1.0))), 0.0), 40.0);
        float fresnel = pow(1.0 - nn.z, 2.0);
        // Body: the background seen through the glass, a little brighter, darker towards the
        // thin edge where the glass is shallow.
        vec3 body = refr * (1.08 + 0.12 * L) + vec3(0.05) * L;
        body *= mix(0.78, 1.0, smoothstep(0.15, 0.75, h));
        // A faint tint of the content's own colour, so differently coloured text stays apart.
        vec3 own = c.a > 1e-3 ? c.rgb / c.a : vec3(1.0);
        body = mix(body, body * (0.6 + 0.8 * own), u_p[31]);
        // A thin lit rim just inside the outline keeps small glass text legible.
        float rim = clamp((c.a - blurred(uv, 1.0).a) * 3.0, 0.0, 1.0);
        body += vec3(1.0) * (spec * 0.9 + fresnel * 0.35 + rim * 0.3) * L;
        c.rgb = mix(c.rgb, body * c.a, clamp(u_p[30] * I, 0.0, 1.0));
    }
    if (fx(7)) {  // outline: neon tubes along each glyph's outline, in its own colour
        // Grow the content by a fixed number of pixels (the strongest sample on a ring around
        // this pixel); the part outside the glyph is a crisp outline of even width, so even
        // small text keeps its counters open.
        float r = 1.3 * u_p[32] * u_res;
        vec4 m = vec4(0.0);
        for (int i = 0; i < 12; ++i) {
            float a = float(i) * 0.5235988;
            vec4 sm = content(uv + vec2(cos(a), sin(a)) * r * px);
            m = sm.a > m.a ? sm : m;
        }
        float ring = clamp(m.a - c.a, 0.0, 1.0);
        vec3 hue = m.a > 1e-3 ? m.rgb / m.a : vec3(0.0);
        vec3 tube = mix(hue, vec3(1.0), 0.3);  // a white-hot core
        float fl = 0.15 * u_p[35];
        float flicker = 1.0 - fl + fl * sin(t * 9.0 + sin(t * 23.0));
        float B = u_p[33] * I * flicker;
        vec4 halo = blurred(uv, 3.6 + log2(u_p[32]));
        if (B >= 0.0) col += tube * ring * 1.25 * B + halo.rgb * 0.3 * B;
        else col *= 1.0 - clamp(-B * (ring * 0.9 + halo.a * 0.15), 0.0, 0.95);  // brightness < 0: ink
        c *= 1.0 - (1.0 - u_p[34]) * clamp(I, 0.0, 1.0);  // the glyph itself: dimmed fill
    }
    col = c.rgb + col * (1.0 - c.a);
    if (fx(2)) {  // shine: a highlight sweeping across the content every few seconds
        float x = uv.x * aspect + uv.y * u_p[15];
        float span = aspect + 2.0 * abs(u_p[15]) + 0.4;
        float pos = fract(u_shine_t * 0.22) * span - 0.5 - max(0.0, -u_p[15]);
        float band = exp(-pow((x - pos) / (0.07 * u_p[13]), 2.0));
        col += vec3(1.0) * band * 0.6 * u_p[12] * I * c.a;
    }
    col += (hash(fc) - 0.5) / 255.0;  // dither against banding in gradients and glows
    o_color = vec4(clamp(col, 0.0, 1.0), 1.0);
}
)";


constexpr const char* kQuadVs = R"(#version 330 core
layout(location = 0) in vec2 a_pos;
uniform mat4 u_mvp;
out vec2 v_uv;
void main() {
    v_uv = a_pos + 0.5;
    gl_Position = u_mvp * vec4(a_pos, 0.0, 1.0);
}
)";

// A layer on its quad. During a flat transition the previous slide's texture is blended in with
// one of the masks below.
constexpr const char* kQuadFs = R"(#version 330 core
uniform sampler2D u_tex;
uniform sampler2D u_from;
uniform float u_opacity;
uniform int u_trans;
uniform float u_p;
uniform float u_seed;
uniform vec2 u_px;  // layer size in pixels
uniform sampler2D u_chrome;  // footer and progress bar (premultiplied): on top, never blended
in vec2 v_uv;
out vec4 o_color;
float hash(vec2 p) {
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}
float edge(float v) { return clamp(v / 0.025 + 0.5, 0.0, 1.0); }
// The shard (Voronoi cell, about `size` across) at q: its id, and how far q is from its border.
vec2 shard(vec2 q, float size, out float border) {
    vec2 g = q / size;
    vec2 base = floor(g);
    float f1 = 1e9;
    float f2 = 1e9;
    vec2 best = base;
    for (int j = -1; j <= 1; ++j) {
        for (int i = -1; i <= 1; ++i) {
            vec2 cell = base + vec2(float(i), float(j));
            vec2 pt = cell + 0.15 + 0.7 * vec2(hash(cell + u_seed), hash(cell * 1.7 + 3.1 + u_seed));
            float d = length(g - pt);
            if (d < f1) {
                f2 = f1;
                f1 = d;
                best = cell;
            } else if (d < f2) {
                f2 = d;
            }
        }
    }
    border = (f2 - f1) * size;
    return best;
}
void main() {
    vec2 uv = v_uv;
    vec4 c = texture(u_tex, uv);
    if (u_trans != 0) {
        float p = smoothstep(0.0, 1.0, clamp(u_p, 0.0, 1.0));
        vec4 a = texture(u_from, uv);
        float aspect = u_px.x / u_px.y;
        if (u_trans == 1) c = mix(a, c, edge(uv.x - (1.0 - p)));
        else if (u_trans == 2) c = mix(a, c, edge(p - uv.x));
        else if (u_trans == 3) c = mix(a, c, edge(p - uv.y));
        else if (u_trans == 4) c = mix(a, c, edge(uv.y - (1.0 - p)));
        else if (u_trans == 5) c = uv.x < 1.0 - p ? texture(u_from, uv + vec2(p, 0.0)) : texture(u_tex, uv - vec2(1.0 - p, 0.0));
        else if (u_trans == 6) c = uv.x > p ? texture(u_from, uv - vec2(p, 0.0)) : texture(u_tex, uv + vec2(1.0 - p, 0.0));
        else if (u_trans == 7) c = uv.y > p ? texture(u_from, uv - vec2(0.0, p)) : texture(u_tex, uv + vec2(0.0, 1.0 - p));
        else if (u_trans == 8) c = uv.y < 1.0 - p ? texture(u_from, uv + vec2(0.0, p)) : texture(u_tex, uv - vec2(0.0, 1.0 - p));
        else if (u_trans == 9) {
            float n = hash(floor(uv * u_px / 5.0) + u_seed);
            c = mix(a, c, smoothstep(n - 0.04, n + 0.04, p * 1.08 - 0.04));
        } else if (u_trans == 10) c = mix(a, c, p);
        else if (u_trans == 11) c = mix(a, c, clamp((p - fract(uv.y * 10.0)) * 25.0 + 0.5, 0.0, 1.0));
        else if (u_trans == 12) {
            float r = length((uv - 0.5) * vec2(aspect, 1.0));
            float R = p * length(vec2(aspect, 1.0) * 0.5) * 1.04;
            c = mix(a, c, clamp((R - r) * 120.0 + 0.5, 0.0, 1.0));
        } else if (u_trans == 13) {
            // Digital rain: columns of flickering glyphs fall at their own pace. Behind each
            // column's white-hot head the new slide appears, under a green trail that fades.
            float chh = u_px.y / 44.0;                    // glyph cell, in pixels
            vec2 cell = vec2(chh * 0.66, chh);
            vec2 q = vec2(uv.x * u_px.x, (1.0 - uv.y) * u_px.y) / cell;  // cells, from the top
            vec2 id = floor(q);
            float h = hash(vec2(id.x, u_seed));
            float rows = u_px.y / chh;
            float head = floor((u_p * (1.5 + h) - h * 0.5) * rows);  // the head's row
            float d = head - id.y;                        // rows behind the head (< 0: not yet)
            float shown = step(0.0, d);
            float fade = 1.0 - smoothstep(0.75, 1.0, u_p);
            float trail = shown * exp(-d / 3.5) * fade;
            // A glyph: a 5x7 dot pattern, mirrored half the time, changing now and then.
            vec2 f = (fract(q) - vec2(0.12, 0.1)) / vec2(0.76, 0.8);
            vec2 sub = floor(f * vec2(5.0, 7.0));
            float inside = step(0.0, f.x) * step(f.x, 0.999) * step(0.0, f.y) * step(f.y, 0.999);
            float tick = floor(u_p * 18.0 + hash(id + u_seed) * 7.0);
            if (hash(id + tick + 1.7) > 0.5) sub.x = min(sub.x, 4.0 - sub.x);
            float on = step(0.55, hash(sub * 1.31 + id * vec2(5.3, 7.7) + tick * 2.9 + u_seed)) * inside;
            on *= step(0.22, hash(id * 1.7 + tick));      // some cells stay empty
            vec2 pix = abs(fract(f * vec2(5.0, 7.0)) - 0.5);
            on *= 1.0 - smoothstep(0.38, 0.5, max(pix.x, pix.y));
            vec3 green = mix(vec3(0.1, 0.85, 0.35), vec3(0.85, 1.0, 0.9), step(d, 0.5));
            vec4 base = mix(a, c, shown);
            base.rgb *= 1.0 - 0.55 * trail;               // darken under the trail so glyphs read
            float hglow = exp(-abs(d) * 1.2) * fade * 0.25 * step(-1.0, d);
            c = vec4(base.rgb + green * (on * trail * 1.1 + hglow * 0.4), max(base.a, on * trail));
        } else if (u_trans == 14) {
            // Explosion: the old slide cracks into shards that are blown out from a point near
            // the middle, growing (towards you), spinning and falling as they go, and fading.
            // Every shard belongs to one of six motion classes; a pixel undoes each class's
            // motion in turn and shows the shard found there if it is of that class.
            float t = clamp(u_p, 0.0, 1.0);
            // Blown apart at once, fast at first; the shards slow down but never stop (a pause
            // in the motion reads as a stall), and they keep falling.
            float e = 0.6 * (1.0 - pow(1.0 - t, 2.2)) + 0.4 * t;
            vec2 P = uv * vec2(aspect, 1.0);
            vec2 C = vec2(aspect * 0.5, 0.5) + (vec2(hash(vec2(u_seed, 1.0)), hash(vec2(u_seed, 2.0))) - 0.5) * 0.12;
            float size = 0.13;
            float fade = 1.0 - smoothstep(0.45, 0.95, t);
            vec4 hit = vec4(0.0);
            for (int i = 5; i >= 0 && hit.a == 0.0; --i) {
                float fi = float(i);
                float s = 1.0 + e * (0.25 + 0.35 * fi);
                float ang = (hash(vec2(fi, u_seed + 4.0)) - 0.5) * 1.4 * e;
                float dir = 6.2832 * (fi + hash(vec2(fi, u_seed))) / 6.0;
                vec2 T = vec2(cos(dir), sin(dir)) * e * (0.12 + 0.05 * fi) - vec2(0.0, 0.45 * t * t);
                vec2 Q = P - T - C;
                Q = mat2(cos(ang), sin(ang), -sin(ang), cos(ang)) * Q / s + C;
                if (Q.x < 0.0 || Q.y < 0.0 || Q.x > aspect || Q.y > 1.0) continue;
                float border;
                vec2 id = shard(Q, size, border);
                if (floor(hash(id * 2.3 + u_seed) * 6.0) != fi) continue;
                vec4 src = texture(u_from, Q / vec2(aspect, 1.0));
                // Unlit away from the blast, hot along the cracks at first.
                float heat = (1.0 - smoothstep(0.0, 0.006 + 0.01 * t, border)) * (1.0 - smoothstep(0.0, 0.35, t));
                vec3 rgb = src.rgb * (1.0 - 0.35 * e * hash(id + 9.0)) + vec3(1.0, 0.55, 0.15) * heat * src.a;
                // Premultiplied: colour and alpha fade together (a hairline gap opens between shards).
                float k = fade * smoothstep(0.0, 0.004, border + 0.004 * (1.0 - e));
                hit = vec4(rgb * k, src.a * k);
            }
            // The flash of the blast, from its centre.
            float r = length(P - C);
            vec3 flash = vec3(1.0, 0.8, 0.5) * exp(-t * 9.0) * exp(-r * r * 6.0) * 0.9;
            c = vec4(hit.rgb + c.rgb * (1.0 - hit.a) + flash * c.a, hit.a + c.a * (1.0 - hit.a));
        } else if (u_trans == 16 || u_trans == 17) {
            // Zoom in (16): the old slide rushes towards the viewer, blurred along its motion,
            // and fades; the new one is there at full size behind it, its zoom blur settling.
            // Zoom out (17) is the same backwards: the new slide comes in from larger and settles,
            // the old one blurs and fades in place. Neither is ever smaller than the window, so
            // no stage shows around them.
            bool zin = u_trans == 16;
            float so = zin ? 1.0 + 1.6 * p : 1.0;
            float sn = zin ? 1.0 : 1.0 + 1.6 * (1.0 - p) * (1.0 - p);  // fastest at the start
            float bo = zin ? 0.10 * p : 0.06 * p;                  // how far each smears, at most
            float bn = zin ? 0.06 * (1.0 - p) : 0.10 * (1.0 - p);
            vec2 d = uv - 0.5;
            vec4 olds = vec4(0.0);
            vec4 news = vec4(0.0);
            for (int i = 0; i < 8; ++i) {
                float k = float(i) / 7.0;
                olds += texture(u_from, 0.5 + d / (so * (1.0 + bo * k)));
                news += texture(u_tex, 0.5 + d / (sn * (1.0 + bn * k)));
            }
            olds /= 8.0;
            news /= 8.0;
            // Zoom in moves at once (the old slide grows); zoom out's old slide stays put, so its
            // fade starts at once instead, quickest at first, or the transition seems to wait.
            float t = clamp(p / 0.65, 0.0, 1.0);
            float keep_old = zin ? 1.0 - smoothstep(0.15, 0.75, p) : 1.0 - t * (2.0 - t);
            c = mix(news, olds, keep_old);
            c.a = 1.0;
        } else if (u_trans == 15) {
            // Melt: the old slide slides down in thin columns, each starting a little after its
            // neighbours (a smooth wander plus a little jitter), so its edge ripples like paint
            // running down. Every column is off the bottom by the end.
            float cols = max(80.0, floor(u_px.x / 4.0));
            float col = floor(uv.x * cols);
            float g = col / 14.0;
            float wander = mix(hash(vec2(floor(g), u_seed)), hash(vec2(floor(g) + 1.0, u_seed)), smoothstep(0.0, 1.0, fract(g)));
            float g2 = col / 55.0;
            float wide = mix(hash(vec2(floor(g2), u_seed + 5.0)), hash(vec2(floor(g2) + 1.0, u_seed + 5.0)), smoothstep(0.0, 1.0, fract(g2)));
            float delay = 0.3 * (0.4 * wander + 0.55 * wide + 0.05 * hash(vec2(col, u_seed + 9.0)));
            float local = clamp((clamp(u_p, 0.0, 1.0) - delay) / 0.7, 0.0, 1.0);
            float drop = pow(local, 1.6);                 // speeds up as it goes, like it gets heavier
            vec2 src = vec2(uv.x, uv.y + drop);           // uv.y is up: the old slide moved down
            if (src.y <= 1.0) {
                c = texture(u_from, src);
            } else {
                // A soft shadow on the new slide just above the running edge.
                float gap = (src.y - 1.0) * u_px.y;
                c.rgb *= 1.0 - 0.45 * exp(-gap / 6.0) * step(0.001, drop);
            }
        }
    }
    vec4 k = texture(u_chrome, uv);
    c = vec4(k.rgb + c.rgb * (1.0 - k.a), k.a + c.a * (1.0 - k.a));
    o_color = vec4(c.rgb, c.a * u_opacity);
}
)";

// Space behind the slides: a soft gradient and stars fixed to directions, so they drift past as
// the camera turns and travels.
constexpr const char* kSkyFs = R"(#version 330 core
in vec2 v_ndc;
uniform vec3 u_right;
uniform vec3 u_up;
uniform vec3 u_forward;
uniform vec2 u_tan;
out vec4 o_color;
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
)";

constexpr const char* kBlitFs = R"(#version 330 core
uniform sampler2D u_tex;
uniform ivec2 u_origin;
out vec4 o_color;
void main() {
    o_color = texelFetch(u_tex, ivec2(gl_FragCoord.xy) - u_origin, 0);
}
)";

// Native graphics are drawn over a layer's cells in layer pixels (y down from the top edge).
constexpr const char* kRectVs = R"(#version 330 core
layout(location = 0) in vec2 a_pos;
uniform vec4 u_rect;   // x, y (from the top), width, height in layer pixels
uniform vec2 u_layer;  // layer size in pixels
out vec2 v_uv;
void main() {
    v_uv = a_pos + 0.5;
    vec2 p = u_rect.xy + v_uv * u_rect.zw;
    gl_Position = vec4(p.x / u_layer.x * 2.0 - 1.0, 1.0 - p.y / u_layer.y * 2.0, 0.0, 1.0);
}
)";

constexpr const char* kPictureFs = R"(#version 330 core
uniform sampler2D u_tex;
uniform vec4 u_fill;    // used when u_solid != 0
uniform int u_solid;
in vec2 v_uv;
out vec4 o_color;
void main() {
    o_color = u_solid != 0 ? u_fill : texture(u_tex, v_uv);
}
)";

// GPU port of scene.cpp's shade(): each fragment takes 4x4 samples, maps them from scene space
// back into the shape's rest space with the pose the server computed, and tests the shape.
constexpr const char* kShapeFs = R"(#version 330 core
uniform vec2 u_layer;     // layer size in pixels
uniform vec3 u_map;       // scene -> layer pixels: origin x, origin y (from top), pixels per unit
uniform int u_kind;
uniform vec4 u_color;
uniform vec4 u_color2;
uniform vec4 u_geo0;      // x y x2 y2
uniform vec4 u_geo1;      // w h r thickness
uniform vec4 u_geo2;      // count spacing mark belt_offset
uniform float u_scale;
uniform vec4 u_pose0;     // dx dy cos sin
uniform vec4 u_pose1;     // pivot.xy sx sy
uniform vec4 u_pose2;     // anchor.xy alpha hue
uniform vec4 u_clip;
uniform int u_npts;
uniform vec2 u_pts[64];
uniform sampler2D u_bitmap;
out vec4 o_color;

const float PI = 3.14159265358979;

float pmod(float a, float m) { return a - m * floor(a / m); }

float seg_dist(vec2 p, vec2 a, vec2 b) {
    vec2 v = b - a;
    float l2 = dot(v, v);
    float k = l2 > 0.0 ? clamp(dot(p - a, v) / l2, 0.0, 1.0) : 0.0;
    return length(p - (a + k * v));
}

vec3 shift_hue(vec3 c, float deg) {
    float mx = max(c.r, max(c.g, c.b));
    float mn = min(c.r, min(c.g, c.b));
    float d = mx - mn;
    if (d <= 0.0) return c;
    float h;
    if (mx == c.r) h = 60.0 * pmod((c.g - c.b) / d, 6.0);
    else if (mx == c.g) h = 60.0 * ((c.b - c.r) / d + 2.0);
    else h = 60.0 * ((c.r - c.g) / d + 4.0);
    h = pmod(h + deg, 360.0);
    float x = d * (1.0 - abs(pmod(h / 60.0, 2.0) - 1.0));
    int s = int(h / 60.0);
    vec3 o = s == 0 ? vec3(d, x, 0) : s == 1 ? vec3(x, d, 0) : s == 2 ? vec3(0, d, x)
           : s == 3 ? vec3(0, x, d) : s == 4 ? vec3(x, 0, d) : vec3(d, 0, x);
    return o + mn;
}

vec4 shade(vec2 q) {
    float ex = u_geo0.x, ey = u_geo0.y, r = u_geo1.z, th = u_geo1.w;
    vec4 col = u_color;
    vec4 none = vec4(0.0);
    if (u_kind == 0) {  // rect
        if (q.x < ex || q.y < ey || q.x >= ex + u_geo1.x || q.y >= ey + u_geo1.y) return none;
        if (th > 0.0 && q.x >= ex + th && q.y >= ey + th && q.x < ex + u_geo1.x - th && q.y < ey + u_geo1.y - th) return none;
        return col;
    }
    if (u_kind == 1) {  // circle
        float d = length(q - u_geo0.xy);
        if (d > r || (th > 0.0 && d < r - th)) return none;
        return col;
    }
    if (u_kind == 2) {  // wheel
        float d = length(q - u_geo0.xy);
        if (d > r) return none;
        float rim = th > 0.0 ? th : max(1.0, r * 0.18);
        if (d >= r - rim) return col;
        if (d <= max(1.0, r * 0.22)) return u_color2;
        float spokes = u_geo2.x > 0.0 ? u_geo2.x : 5.0;
        float a = atan(q.y - ey, q.x - ex);
        float st = 2.0 * PI / spokes;
        float rel = pmod(a + st / 2.0, st) - st / 2.0;
        float hw = max(0.6, r * 0.07);
        return (abs(d * sin(rel)) <= hw && cos(rel) > 0.0) ? col : none;
    }
    if (u_kind == 3) {  // gear
        float d = length(q - u_geo0.xy);
        float depth = max(1.5, r * 0.2);
        if (d > r) return none;
        if (d <= max(1.0, r * 0.25)) return u_color2;
        if (d <= r - depth) return col;
        float teeth = u_geo2.x > 0.0 ? u_geo2.x : 12.0;
        float f = pmod(atan(q.y - ey, q.x - ex) / (2.0 * PI) * teeth, 1.0);
        float k = (d - (r - depth)) / depth;
        return abs(f - 0.5) <= 0.30 - 0.10 * k ? col : none;
    }
    if (u_kind == 4) {  // belt
        vec2 l = u_geo0.zw - u_geo0.xy;
        float len = length(l);
        vec2 u = len > 0.0 ? l / len : vec2(1.0, 0.0);
        vec2 p = q - u_geo0.xy;
        float along = dot(p, u);
        float across = -p.x * u.y + p.y * u.x;
        float dist;
        float s;
        if (along < 0.0) {
            dist = length(vec2(along, across));
            float psi = atan(across, along);
            if (psi < 0.0) psi += 2.0 * PI;
            s = 2.0 * len + PI * r + (psi - PI / 2.0) * r;
        } else if (along > len) {
            dist = length(vec2(along - len, across));
            s = len + (atan(across, along - len) + PI / 2.0) * r;
        } else {
            dist = abs(across);
            s = across < 0.0 ? along : len + PI * r + (len - along);
        }
        float bt = th > 0.0 ? th : 2.0;
        if (abs(dist - r) > bt / 2.0) return none;
        if (u_geo2.z > 0.0 && pmod(s - u_geo2.w, u_geo2.y) < u_geo2.z) return u_color2;
        return col;
    }
    if (u_kind == 5) {  // line
        float half_w = (th > 0.0 ? th : 1.0) / 2.0;
        return seg_dist(q, u_geo0.xy, u_geo0.zw) <= half_w ? col : none;
    }
    if (u_kind == 6) {  // poly
        bool inside = false;
        for (int i = 0, j = u_npts - 1; i < u_npts; j = i++) {
            vec2 a = u_pts[i];
            vec2 b = u_pts[j];
            if ((a.y > q.y) != (b.y > q.y) && q.x < (b.x - a.x) * (q.y - a.y) / (b.y - a.y) + a.x) inside = !inside;
        }
        return inside ? col : none;
    }
    if (u_kind == 7) {  // text (block-font mask, one texel per font pixel)
        if (q.x < ex || q.y < ey) return none;
        ivec2 t = ivec2(floor((q - u_geo0.xy) / u_scale));
        ivec2 size = textureSize(u_bitmap, 0);
        if (t.x >= size.x || t.y >= size.y) return none;
        return texelFetch(u_bitmap, t, 0).a > 0.5 ? col : none;
    }
    if (u_kind == 8) {  // image
        if (q.x < ex || q.y < ey || q.x >= ex + u_geo1.x || q.y >= ey + u_geo1.y) return none;
        return texture(u_bitmap, (q - u_geo0.xy) / u_geo1.xy);
    }
    return none;
}

void main() {
    // Pixel position from the top-left of the layer, then into scene units.
    vec2 pix = vec2(gl_FragCoord.x, u_layer.y - gl_FragCoord.y) - vec2(0.5);
    vec4 acc = vec4(0.0);  // premultiplied
    for (int j = 0; j < 4; ++j) {
        for (int i = 0; i < 4; ++i) {
            vec2 w = (pix + (vec2(i, j) + 0.5) / 4.0 - u_map.xy) / u_map.z;
            if (w.x < u_clip.x || w.x >= u_clip.z || w.y < u_clip.y || w.y >= u_clip.w) continue;
            // Undo the translation, the rotation about the pivot, then the scaling about the anchor.
            vec2 q0 = w - u_pose0.xy - u_pose1.xy;
            vec2 ur = vec2(u_pose0.z * q0.x + u_pose0.w * q0.y, -u_pose0.w * q0.x + u_pose0.z * q0.y) + u_pose1.xy;
            vec2 q = (ur - u_pose2.xy) / u_pose1.zw + u_pose2.xy;
            vec4 c = shade(q);
            if (c.a <= 0.0) continue;
            if (u_pose2.w != 0.0) c.rgb = shift_hue(c.rgb, u_pose2.w);
            float a = c.a * u_pose2.z;
            acc += vec4(c.rgb * a, a);
        }
    }
    o_color = acc / 16.0;
}
)";

// Column-major 4x4 matrix.
struct Mat4 {
    float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
};

Mat4 mul(const Mat4& a, const Mat4& b) {
    Mat4 r;
    for (int c = 0; c < 4; ++c) {
        for (int row = 0; row < 4; ++row) {
            float s = 0.0f;
            for (int k = 0; k < 4; ++k) {
                s += a.m[k * 4 + row] * b.m[c * 4 + k];
            }
            r.m[c * 4 + row] = s;
        }
    }
    return r;
}

Mat4 rotation_matrix(const ts::Quat& q) {
    const ts::Vec3 x = ts::rotate(q, {1, 0, 0});
    const ts::Vec3 y = ts::rotate(q, {0, 1, 0});
    const ts::Vec3 z = ts::rotate(q, {0, 0, 1});
    Mat4 r;
    r.m[0] = static_cast<float>(x.x);
    r.m[1] = static_cast<float>(x.y);
    r.m[2] = static_cast<float>(x.z);
    r.m[4] = static_cast<float>(y.x);
    r.m[5] = static_cast<float>(y.y);
    r.m[6] = static_cast<float>(y.z);
    r.m[8] = static_cast<float>(z.x);
    r.m[9] = static_cast<float>(z.y);
    r.m[10] = static_cast<float>(z.z);
    return r;
}

Mat4 model_matrix(const ts::Pose& p) {
    Mat4 r = rotation_matrix(p.rotation);
    for (int i = 0; i < 3; ++i) {
        r.m[i] *= static_cast<float>(p.width);
        r.m[4 + i] *= static_cast<float>(p.height);
    }
    r.m[12] = static_cast<float>(p.position.x);
    r.m[13] = static_cast<float>(p.position.y);
    r.m[14] = static_cast<float>(p.position.z);
    return r;
}

// True if any part of the unit quad transformed by `mvp` can be inside the view frustum.
// How far a quad's centre is from the middle of the view, in clip space (large if behind).
float distance_from_centre(const Mat4& mvp) {
    const float* m = mvp.m;
    const float w = m[15];
    if (w <= 0.0f) {
        return 1e30f;
    }
    return std::hypot(m[12] / w, m[13] / w);
}

// The colour a slide's background reads as: its backdrop's base colour, or its clear colour.
void background_colour(const ts::proto::BackdropSpec& backdrop, std::uint32_t clear, float out[3]) {
    if (backdrop.effect != 0) {
        for (int i = 0; i < 3; ++i) {
            out[i] = static_cast<float>(backdrop.rgb[0][i]) / 255.0f;
        }
        return;
    }
    for (int i = 0; i < 3; ++i) {
        out[i] = static_cast<float>((clear >> (8 * i)) & 0xFFu) / 255.0f;
    }
}

// How large a layer's quad looks on screen, relative to the layer's own size (1: a layer pixel per
// screen pixel; larger when it is enlarged). 1 if part of it is behind the camera.
float screen_scale(const Mat4& mvp, int fb_w, int fb_h, float layer_w, float layer_h) {
    const float corners[4][2] = {{-0.5f, -0.5f}, {0.5f, -0.5f}, {-0.5f, 0.5f}, {0.5f, 0.5f}};
    float sx[4];
    float sy[4];
    for (int i = 0; i < 4; ++i) {
        const float* m = mvp.m;
        const float x = m[0] * corners[i][0] + m[4] * corners[i][1] + m[12];
        const float y = m[1] * corners[i][0] + m[5] * corners[i][1] + m[13];
        const float w = m[3] * corners[i][0] + m[7] * corners[i][1] + m[15];
        if (w <= 1e-4f) {
            return 1.0f;
        }
        sx[i] = (x / w) * 0.5f * static_cast<float>(fb_w);
        sy[i] = (y / w) * 0.5f * static_cast<float>(fb_h);
    }
    const float top = std::hypot(sx[1] - sx[0], sy[1] - sy[0]);
    const float bottom = std::hypot(sx[3] - sx[2], sy[3] - sy[2]);
    const float left = std::hypot(sx[2] - sx[0], sy[2] - sy[0]);
    const float right = std::hypot(sx[3] - sx[1], sy[3] - sy[1]);
    return std::max(std::max(top, bottom) / std::max(1.0f, layer_w), std::max(left, right) / std::max(1.0f, layer_h));
}

// The scale to draw a layer at, for one that looks `needed` times its size: 1, 1/2, 1/4 or 1/8,
// the smallest that still has a pixel for every screen pixel (with some room).
float render_scale_for(float needed) {
    float s = 1.0f;
    while (s > 0.125f && needed * 1.15f <= s * 0.5f) {
        s *= 0.5f;
    }
    return s;
}

// The quad's corners in normalised device coordinates and their depths (clip w), in the order
// (-,-), (+,-), (+,+), (-,+). False if a corner is behind the camera.
bool quad_corners(const Mat4& mvp, float nx[4], float ny[4], float depth[4]) {
    const float corners[4][2] = {{-0.5f, -0.5f}, {0.5f, -0.5f}, {0.5f, 0.5f}, {-0.5f, 0.5f}};
    for (int i = 0; i < 4; ++i) {
        const float* m = mvp.m;
        const float x = m[0] * corners[i][0] + m[4] * corners[i][1] + m[12];
        const float y = m[1] * corners[i][0] + m[5] * corners[i][1] + m[13];
        const float w = m[3] * corners[i][0] + m[7] * corners[i][1] + m[15];
        if (w <= 1e-4f) {
            return false;
        }
        nx[i] = x / w;
        ny[i] = y / w;
        depth[i] = w;
    }
    return true;
}

// True if the (convex) quad covers the whole window.
bool covers_window(const float nx[4], const float ny[4]) {
    const float wx[4] = {-1.0f, 1.0f, 1.0f, -1.0f};
    const float wy[4] = {-1.0f, -1.0f, 1.0f, 1.0f};
    for (int c = 0; c < 4; ++c) {
        int pos = 0;
        int neg = 0;
        for (int i = 0; i < 4; ++i) {
            const int j = (i + 1) % 4;
            const float cross = (nx[j] - nx[i]) * (wy[c] - ny[i]) - (ny[j] - ny[i]) * (wx[c] - nx[i]);
            // A window corner on the quad's edge (a slide that fills the window exactly) counts as
            // inside: the tolerance absorbs rounding.
            pos += cross > 1e-4f ? 1 : 0;
            neg += cross < -1e-4f ? 1 : 0;
        }
        if (pos != 0 && neg != 0) {
            return false;  // this window corner is outside the quad
        }
    }
    return true;
}

bool quad_on_screen(const Mat4& mvp) {
    const float corners[4][2] = {{-0.5f, -0.5f}, {0.5f, -0.5f}, {-0.5f, 0.5f}, {0.5f, 0.5f}};
    int out[6] = {0, 0, 0, 0, 0, 0};  // corners beyond each clip plane
    for (const auto& c : corners) {
        const float* m = mvp.m;
        const float x = m[0] * c[0] + m[4] * c[1] + m[12];
        const float y = m[1] * c[0] + m[5] * c[1] + m[13];
        const float z = m[2] * c[0] + m[6] * c[1] + m[14];
        const float w = m[3] * c[0] + m[7] * c[1] + m[15];
        out[0] += x < -w ? 1 : 0;
        out[1] += x > w ? 1 : 0;
        out[2] += y < -w ? 1 : 0;
        out[3] += y > w ? 1 : 0;
        out[4] += z < -w ? 1 : 0;
        out[5] += z > w ? 1 : 0;
    }
    for (int n : out) {
        if (n == 4) {
            return false;
        }
    }
    return true;
}

// Inverse of the camera's rigid transform. Computed in double precision relative to the camera, so
// large world coordinates do not cost precision near the slide being viewed.
Mat4 view_matrix(const ts::Pose& cam) {
    const ts::Quat inv = ts::conjugate(cam.rotation);
    Mat4 r = rotation_matrix(inv);
    const ts::Vec3 t = ts::rotate(inv, cam.position * -1.0);
    r.m[12] = static_cast<float>(t.x);
    r.m[13] = static_cast<float>(t.y);
    r.m[14] = static_cast<float>(t.z);
    return r;
}

Mat4 perspective(double fovy, double aspect, double znear, double zfar, double shift_x, double shift_y) {
    const double f = 1.0 / std::tan(fovy * 0.5);
    Mat4 r;
    r.m[0] = static_cast<float>(f / aspect);
    r.m[5] = static_cast<float>(f);
    r.m[10] = static_cast<float>((zfar + znear) / (znear - zfar));
    r.m[11] = -1.0f;
    r.m[14] = static_cast<float>(2.0 * zfar * znear / (znear - zfar));
    r.m[15] = 0.0f;
    // Sub-pixel shift in NDC (applied after the projection, scaled by w).
    r.m[8] = static_cast<float>(-shift_x);
    r.m[9] = static_cast<float>(-shift_y);
    return r;
}

unsigned compile(GLenum type, const char* src, std::string& error) {
    const GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (ok == 0) {
        char log[4096];
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        error = std::string("shader compile error: ") + log;
        glDeleteShader(s);
        return 0;
    }
    return s;
}

unsigned link(const char* vs, const char* fs, std::string& error) {
    const GLuint v = compile(GL_VERTEX_SHADER, vs, error);
    const GLuint f = v != 0 ? compile(GL_FRAGMENT_SHADER, fs, error) : 0;
    if (f == 0) {
        if (v != 0) {
            glDeleteShader(v);
        }
        return 0;
    }
    const GLuint p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (ok == 0) {
        char log[4096];
        glGetProgramInfoLog(p, sizeof log, nullptr, log);
        error = std::string("shader link error: ") + log;
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

GLint loc(unsigned program, const char* name) {
    return glGetUniformLocation(program, name);
}

}  // namespace

Renderer::~Renderer() {
    release();
}

void Renderer::finish() {
    glFinish();
}

void Renderer::release() {
    if (ops_program_ == 0) {
        return;  // never initialised, or already released
    }
    clear_layers();
    atlas_.release();
    GLuint* programs[] = {&ops_program_, &compose_program_, &quad_program_, &sky_program_,
                          &blit_program_, &picture_program_, &shape_program_};
    for (GLuint* p : programs) {
        if (*p != 0) {
            glDeleteProgram(*p);
            *p = 0;
        }
    }
    const GLuint buffers[] = {quad_vbo_, ops_vbo_};
    glDeleteBuffers(2, buffers);
    const GLuint vaos[] = {empty_vao_, quad_vao_, ops_vao_};
    glDeleteVertexArrays(3, vaos);
    quad_vbo_ = ops_vbo_ = 0;
    empty_vao_ = quad_vao_ = ops_vao_ = 0;
    const GLuint fbos[] = {target_fbo_, resolve_fbo_};
    glDeleteFramebuffers(2, fbos);
    const GLuint rbs[] = {target_color_, target_depth_, resolve_color_};
    glDeleteRenderbuffers(3, rbs);
    target_fbo_ = resolve_fbo_ = target_color_ = target_depth_ = resolve_color_ = 0;
}

bool Renderer::set_offscreen(int w, int h, int samples, std::string& error) {
    GLint max_samples = 0;
    glGetIntegerv(GL_MAX_SAMPLES, &max_samples);
    samples = std::clamp(samples, 0, std::max(0, static_cast<int>(max_samples)));
    glGenFramebuffers(1, &target_fbo_);
    glGenRenderbuffers(1, &target_color_);
    glGenRenderbuffers(1, &target_depth_);
    glBindRenderbuffer(GL_RENDERBUFFER, target_color_);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, w, h);
    glBindRenderbuffer(GL_RENDERBUFFER, target_depth_);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH24_STENCIL8, w, h);
    glBindFramebuffer(GL_FRAMEBUFFER, target_fbo_);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, target_color_);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, target_depth_);
    const bool target_ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glGenFramebuffers(1, &resolve_fbo_);
    glGenRenderbuffers(1, &resolve_color_);
    glBindRenderbuffer(GL_RENDERBUFFER, resolve_color_);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, w, h);
    glBindFramebuffer(GL_FRAMEBUFFER, resolve_fbo_);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, resolve_color_);
    const bool resolve_ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, target_fbo_);
    if (!target_ok || !resolve_ok) {
        error = "cannot make an off-screen framebuffer";
        return false;
    }
    target_w_ = w;
    target_h_ = h;
    return true;
}

bool Renderer::init(std::string& error) {
    ops_program_ = link(kOpsVs, kOpsFs, error);
    compose_program_ = ops_program_ != 0 ? link(kFullscreenVs, kComposeFs, error) : 0;
    quad_program_ = compose_program_ != 0 ? link(kQuadVs, kQuadFs, error) : 0;
    sky_program_ = quad_program_ != 0 ? link(kFullscreenVs, kSkyFs, error) : 0;
    blit_program_ = sky_program_ != 0 ? link(kFullscreenVs, kBlitFs, error) : 0;
    picture_program_ = blit_program_ != 0 ? link(kRectVs, kPictureFs, error) : 0;
    shape_program_ = picture_program_ != 0 ? link(kRectVs, kShapeFs, error) : 0;
    if (shape_program_ == 0) {
        return false;
    }

    glGenVertexArrays(1, &empty_vao_);
    glGenVertexArrays(1, &quad_vao_);
    glGenBuffers(1, &quad_vbo_);
    glBindVertexArray(quad_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, quad_vbo_);
    const float quad[] = {-0.5f, -0.5f, 0.5f, -0.5f, -0.5f, 0.5f, 0.5f, 0.5f};
    glBufferData(GL_ARRAY_BUFFER, sizeof quad, quad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);

    // Display-list vertices: pos(2) local(2) color(4) color2(4) rect(4) kind(1) w(1).
    glGenVertexArrays(1, &ops_vao_);
    glGenBuffers(1, &ops_vbo_);
    glBindVertexArray(ops_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, ops_vbo_);
    const GLsizei stride = static_cast<GLsizei>(sizeof(float) * kOpsFloats);
    const int sizes[] = {2, 2, 4, 4, 4, 1, 1};
    std::size_t offset = 0;
    for (GLuint i = 0; i < 7; ++i) {
        glEnableVertexAttribArray(i);
        glVertexAttribPointer(i, sizes[i], GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offset * sizeof(float)));
        offset += static_cast<std::size_t>(sizes[i]);
    }
    glBindVertexArray(0);

    glGetFloatv(kMaxMaxAnisotropy, &max_aniso_);
    if (glGetError() != GL_NO_ERROR || max_aniso_ < 1.0f) {
        max_aniso_ = 1.0f;
    }
    return true;
}

void Renderer::destroy_layer(Layer& layer) {
    const GLuint fbos[] = {layer.fbo, layer.content_fbo};
    glDeleteFramebuffers(2, fbos);
    const GLuint textures[] = {layer.color_tex, layer.content_tex};
    glDeleteTextures(2, textures);
    if (layer.snap_fbo != 0) {
        glDeleteFramebuffers(1, &layer.snap_fbo);
        glDeleteTextures(1, &layer.snap_tex);
    }
    if (layer.spare_fbo != 0) {
        glDeleteFramebuffers(1, &layer.spare_fbo);
        glDeleteTextures(1, &layer.spare_tex);
    }
    layer.spare_fbo = 0;
    layer.spare_tex = 0;
    layer.snap_fbo = 0;
    layer.snap_tex = 0;
    layer.snap_w = 0;
    layer.snap_h = 0;
    layer.fade_start = -1.0;
    layer.fbo = 0;
    layer.content_fbo = 0;
    layer.color_tex = 0;
    layer.content_tex = 0;
    layer.tex_w = 0;
    layer.tex_h = 0;
}

void Renderer::clear_layers() {
    for (auto& entry : layers_) {
        destroy_layer(entry.second);
    }
    layers_.clear();
    transitions_.clear();
    for (const auto& entry : bitmaps_) {
        glDeleteTextures(1, &entry.second.tex);
    }
    bitmaps_.clear();
}

void Renderer::begin_reload(const ts::proto::ReloadSpec& spec, double now) {
    for (auto it = layers_.begin(); it != layers_.end();) {
        if (it->first != ts::proto::kHudLayer && it->first >= spec.slides) {
            destroy_layer(it->second);
            transitions_.erase(it->first);
            it = layers_.erase(it);
            continue;
        }
        Layer& l = it->second;
        l.fade_pending = it->first != ts::proto::kHudLayer && l.color_tex != 0 && spec.fade > 0.0f;
        l.fade_ready = false;
        ++it;
    }
    for (auto it = transitions_.begin(); it != transitions_.end();) {
        it = it->second.spec.from >= spec.slides ? transitions_.erase(it) : std::next(it);
    }
    reload_fade_ = spec.fade;
    reload_until_ = now + 3.0;  // content that takes longer than this just appears
}

void Renderer::reset_glyphs() {
    atlas_.reset();
    invalidate_layers();
}

void Renderer::forget_bitmaps(const std::vector<std::uint32_t>& ids) {
    for (std::uint32_t id : ids) {
        const auto it = bitmaps_.find(id);
        if (it != bitmaps_.end()) {
            glDeleteTextures(1, &it->second.tex);
            bitmaps_.erase(it);
        }
    }
}

void Renderer::snapshot(Layer& layer) {
    const int w = layer.tex_w;
    const int h = layer.tex_h;
    if (layer.snap_tex == 0 || layer.snap_w != w || layer.snap_h != h) {
        if (layer.snap_fbo != 0) {
            glDeleteFramebuffers(1, &layer.snap_fbo);
            glDeleteTextures(1, &layer.snap_tex);
        }
        glGenTextures(1, &layer.snap_tex);
        glBindTexture(GL_TEXTURE_2D, layer.snap_tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glGenFramebuffers(1, &layer.snap_fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, layer.snap_fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, layer.snap_tex, 0);
        layer.snap_w = w;
        layer.snap_h = h;
    }
    // The old picture: the slide image with its footer on top, as the quad shader shows it.
    glBindFramebuffer(GL_READ_FRAMEBUFFER, layer.fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, layer.snap_fbo);
    glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, layer.snap_fbo);
    glViewport(0, 0, w, h);
    glUseProgram(blit_program_);
    glUniform1i(loc(blit_program_, "u_tex"), 0);
    glUniform2i(loc(blit_program_, "u_origin"), 0, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, layer.content_tex);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glBindVertexArray(empty_vao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glDisable(GL_BLEND);
    glBindFramebuffer(GL_FRAMEBUFFER, target_fbo_);
}

// Content effects whose look changes over time (glass and shadow only follow the background).
constexpr std::uint16_t kMovingEffects = (1u << 0) | (1u << 2) | (1u << 3) | (1u << 4) | (1u << 5) | (1u << 7);

void Renderer::set_draw(std::uint16_t id, ts::proto::DrawList list, double now) {
    Layer& layer = layers_[id];
    if (layer.fade_pending) {
        layer.fade_pending = false;
        layer.fade_ready = true;
    }
    layer.list = std::move(list);
    layer.has_list = true;
    layer.dirty = true;
    layer.anim_origin = now - static_cast<double>(layer.list.anim_time);
    layer.anim_end = 0.0;
    layer.anim_running = false;
    layer.pulsing = false;
    const bool had_crawl = layer.crawling;
    layer.crawling = false;
    layer.scrolling = false;
    layer.fx_moving = false;
    layer.fx_clocks.resize(layer.list.fx_groups.size());
    for (const ts::proto::DrawOp& op : layer.list.ops) {
        layer.crawling = layer.crawling || (op.crawl && layer.list.crawl_speed > 0.0f);
        layer.scrolling = layer.scrolling || op.marquee != 0;
        if (op.fx_group != 0 && op.fx_group <= layer.list.fx_groups.size()) {
            const ts::proto::FxGroup& g = layer.list.fx_groups[op.fx_group - 1u];
            layer.fx_moving = layer.fx_moving || ((g.effects & kMovingEffects) != 0 && g.speed != 0.0f);
        }
        layer.pulsing = layer.pulsing || (op.pulse != 0 && layer.list.pulse_amount > 0.0f);
        if (op.animated) {
            const ts::proto::OpAnim& a = op.anim;
            layer.anim_running = true;
            layer.anim_end = std::max({layer.anim_end, static_cast<double>(a.delay + a.duration),
                                       static_cast<double>(a.noise_until),
                                       a.flash_w > 0.0f ? static_cast<double>(a.flash_at + 2.5f * a.flash_w) : 0.0});
        }
    }
    if (!layer.crawling || !had_crawl) {
        layer.crawl_origin = -1.0;  // a new crawl starts when the slide comes into view
    }
}

void Renderer::invalidate_layers() {
    for (auto& entry : layers_) {
        entry.second.dirty = true;
    }
}

void Renderer::start_transition(const ts::proto::TransitionSpec& spec, double now) {
    transitions_[spec.to] = Transition{spec, now};
}

void Renderer::ensure_spare(Layer& layer) {
    if (layer.spare_fbo != 0) {
        return;
    }
    glGenTextures(1, &layer.spare_tex);
    glBindTexture(GL_TEXTURE_2D, layer.spare_tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, layer.tex_w, layer.tex_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (max_aniso_ > 1.0f) {
        glTexParameterf(GL_TEXTURE_2D, kMaxAnisotropy, std::min(max_aniso_, 16.0f));
    }
    glGenerateMipmap(GL_TEXTURE_2D);
    glGenFramebuffers(1, &layer.spare_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, layer.spare_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, layer.spare_tex, 0);
}

bool Renderer::animated(const Layer& layer) {
    constexpr std::uint16_t kMoving = kMovingEffects;
    // Speeds below zero run backwards: only 0 stands still.
    const bool backdrop = layer.backdrop.effect != 0 &&
                          (layer.backdrop.speed != 0.0f || layer.backdrop.params[ts::backdrop_slot(4)] != 0.0f);
    const bool fx = (layer.backdrop.effects & kMoving) != 0 && layer.backdrop.fx_speed != 0.0f;
    return backdrop || fx || layer.pulsing || layer.crawling || layer.scrolling || layer.fx_moving;
}

void Renderer::advance_effects(Layer& layer, double dt) {
    // The crawl's clock runs at crawl.speed, which glides to a new value like the others.
    const float crawl_goal = layer.backdrop_set ? layer.backdrop.params[ts::kCrawlSlot] : 1.0f;
    layer.crawl_rate += (crawl_goal - layer.crawl_rate) * static_cast<float>(1.0 - std::exp(-dt / 0.08));
    if (std::abs(crawl_goal - layer.crawl_rate) <= 1e-4f) {
        layer.crawl_rate = crawl_goal;
    }
    if (layer.crawl_origin >= 0.0) {
        layer.crawl_t += dt * layer.crawl_rate;
    }
    // ::: effect sections: their own clocks, at their own speeds and properties.
    for (std::size_t i = 0; i < layer.fx_clocks.size() && i < layer.list.fx_groups.size(); ++i) {
        const ts::proto::FxGroup& g = layer.list.fx_groups[i];
        Layer::FxClock& c = layer.fx_clocks[i];
        const double fx = dt * g.speed;
        c.fx_t += fx;
        c.ripple_t += fx * g.params[ts::content_effect_slot(4, 2)];
        c.shine_t += fx / std::max(0.01f, g.params[ts::content_effect_slot(3, 2)]);
        c.glitch_t += fx * g.params[ts::content_effect_slot(5, 1)];
    }
    const ts::proto::BackdropSpec& target = layer.backdrop;
    ts::proto::BackdropSpec& s = layer.shown;
    if (target.effect == 0 && target.effects == 0) {
        layer.shown_valid = false;
        layer.easing = false;
        return;
    }
    // A different background or set of effects (a new slide, a reloaded deck) starts from its
    // own values; only property changes glide.
    if (!layer.shown_valid || s.effect != target.effect || s.effects != target.effects) {
        s = target;
        layer.shown_valid = true;
        layer.easing = false;
    } else {
        const ts::EffectParams goal = target.params;
        const float goal_intensity = target.fx_intensity;
        const float goal_speed = target.fx_speed;
        const ts::EffectParams from = s.params;
        const float from_intensity = s.fx_intensity;
        const float from_speed = s.fx_speed;
        s = target;  // colours and flags are taken as they are
        s.params = from;
        s.fx_intensity = from_intensity;
        s.fx_speed = from_speed;
        // About 95 % of the way in a quarter of a second, whatever the frame rate.
        const float k = static_cast<float>(1.0 - std::exp(-dt / 0.08));
        bool moving = false;
        for (std::size_t i = 0; i < s.params.size(); ++i) {
            float& v = s.params[i];
            v += (goal[i] - v) * k;
            if (std::abs(goal[i] - v) <= 1e-4f * (1.0f + std::abs(goal[i]))) {
                v = goal[i];
            } else {
                moving = true;
            }
        }
        float* scalars[2] = {&s.fx_intensity, &s.fx_speed};
        const float goals[2] = {goal_intensity, goal_speed};
        for (int i = 0; i < 2; ++i) {
            *scalars[i] += (goals[i] - *scalars[i]) * k;
            if (std::abs(goals[i] - *scalars[i]) <= 1e-4f * (1.0f + std::abs(goals[i]))) {
                *scalars[i] = goals[i];
            } else {
                moving = true;
            }
        }
        layer.easing = moving;
    }
    if (layer.easing) {
        layer.dirty = true;
    }
    const ts::EffectParams& p = s.params;
    const double fx = dt * s.fx_speed;
    layer.bg_t += dt * p[ts::backdrop_slot(0)];
    layer.cloud_t += dt * p[ts::backdrop_slot(4)];
    layer.fx_t += fx;
    layer.ripple_t += fx * p[ts::content_effect_slot(4, 2)];
    layer.shine_t += fx / std::max(0.01f, p[ts::content_effect_slot(3, 2)]);
    layer.glitch_t += fx * p[ts::content_effect_slot(5, 1)];
}

bool Renderer::needs_animation(double time) const {
    for (const auto& entry : layers_) {
        // Pending images of off-screen slides are rendered one per frame: keep frames coming.
        if (animated(entry.second) || entry.second.anim_running || entry.second.easing ||
            (entry.second.dirty && entry.second.has_list) ||
            (entry.second.fade_start >= 0.0 && time < entry.second.fade_start + reload_fade_ + 0.05)) {
            return true;
        }
    }
    for (const auto& entry : transitions_) {
        if (time < entry.second.start + entry.second.spec.duration) {
            return true;
        }
    }
    return false;
}

void Renderer::ensure_targets(Layer& layer, int w, int h, bool mipmaps) {
    if (layer.color_tex != 0 && layer.tex_w == w && layer.tex_h == h) {
        return;
    }
    destroy_layer(layer);
    unsigned* texs[2] = {&layer.content_tex, &layer.color_tex};
    unsigned* fbos[2] = {&layer.content_fbo, &layer.fbo};
    for (int i = 0; i < 2; ++i) {
        glGenTextures(1, texs[i]);
        glBindTexture(GL_TEXTURE_2D, *texs[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mipmaps ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        if (i == 1 && mipmaps && max_aniso_ > 1.0f) {
            glTexParameterf(GL_TEXTURE_2D, kMaxAnisotropy, std::min(max_aniso_, 16.0f));
        }
        if (mipmaps) {
            glGenerateMipmap(GL_TEXTURE_2D);
        }
        glGenFramebuffers(1, fbos[i]);
        glBindFramebuffer(GL_FRAMEBUFFER, *fbos[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, *texs[i], 0);
    }
    layer.tex_w = w;
    layer.tex_h = h;
}

namespace {

void push_vertex(std::vector<float>& v, float x, float y, float lx, float ly, const float color[4], const float color2[4],
                 const float rect[4], float kind, float w = 1.0f) {
    const float head[4] = {x, y, lx, ly};
    v.insert(v.end(), head, head + 4);
    v.insert(v.end(), color, color + 4);
    v.insert(v.end(), color2, color2 + 4);
    v.insert(v.end(), rect, rect + 4);
    v.push_back(kind);
    v.push_back(w);
}

// A quad on the crawl plane: corners p (screen x, y) with depths w, in the order top-left,
// top-right, bottom-left, bottom-right; local coordinates (lx0, ly0) - (lx1, ly1); colours for its
// top edge (ct, ct2) and its bottom edge (cb, cb2), so it can fade along its length.
void push_trapezoid(std::vector<float>& v, const float p[8], const float w[4], float lx0, float ly0, float lx1,
                    float ly1, const float ct[4], const float ct2[4], const float cb[4], const float cb2[4],
                    const float rect[4], float kind) {
    push_vertex(v, p[0], p[1], lx0, ly0, ct, ct2, rect, kind, w[0]);
    push_vertex(v, p[2], p[3], lx1, ly0, ct, ct2, rect, kind, w[1]);
    push_vertex(v, p[4], p[5], lx0, ly1, cb, cb2, rect, kind, w[2]);
    push_vertex(v, p[2], p[3], lx1, ly0, ct, ct2, rect, kind, w[1]);
    push_vertex(v, p[6], p[7], lx1, ly1, cb, cb2, rect, kind, w[3]);
    push_vertex(v, p[4], p[5], lx0, ly1, cb, cb2, rect, kind, w[2]);
}

// Two triangles covering x0..x1, y0..y1; `l*` are the matching local coordinates.
void push_quad(std::vector<float>& v, float x0, float y0, float x1, float y1, float lx0, float ly0, float lx1, float ly1,
               const float color[4], const float color2[4], const float rect[4], float kind) {
    push_vertex(v, x0, y0, lx0, ly0, color, color2, rect, kind);
    push_vertex(v, x1, y0, lx1, ly0, color, color2, rect, kind);
    push_vertex(v, x0, y1, lx0, ly1, color, color2, rect, kind);
    push_vertex(v, x1, y0, lx1, ly0, color, color2, rect, kind);
    push_vertex(v, x1, y1, lx1, ly1, color, color2, rect, kind);
    push_vertex(v, x0, y1, lx0, ly1, color, color2, rect, kind);
}

void unpack(std::uint32_t c, float out[4]) {
    out[0] = static_cast<float>(c & 0xFFu) / 255.0f;
    out[1] = static_cast<float>((c >> 8) & 0xFFu) / 255.0f;
    out[2] = static_cast<float>((c >> 16) & 0xFFu) / 255.0f;
    out[3] = static_cast<float>(c >> 24) / 255.0f;
}

// One op's content animation at a moment of its timeline (see ts::proto::OpAnim).
struct OpState {
    float dx = 0.0f;
    float dy = 0.0f;
    float alpha = 1.0f;
    float flash = 0.0f;  // whitening, 0..1
    bool noise = false;  // show a random glyph instead
    float grow = 1.0f;   // eased progress, for rects that grow (OpAnim::w_from)
    float scale = 1.0f;  // pulse: scale around (cx, cy)
    float cx = 0.0f;
    float cy = 0.0f;
};

// A point of an op, after its pulse scaling.
float pulse_x(const OpState& st, float x) {
    return st.cx + (x - st.cx) * st.scale;
}

float pulse_y(const OpState& st, float y) {
    return st.cy + (y - st.cy) * st.scale;
}

float ease_value(ts::proto::Ease ease, float e) {
    if (ease == ts::proto::Ease::Out) {
        const float k = 1.0f - e;
        return 1.0f - k * k * k;
    }
    if (ease == ts::proto::Ease::Bounce) {
        if (e < 1.0f / 2.75f) {
            return 7.5625f * e * e;
        }
        if (e < 2.0f / 2.75f) {
            e -= 1.5f / 2.75f;
            return 7.5625f * e * e + 0.75f;
        }
        if (e < 2.5f / 2.75f) {
            e -= 2.25f / 2.75f;
            return 7.5625f * e * e + 0.9375f;
        }
        e -= 2.625f / 2.75f;
        return 7.5625f * e * e + 0.984375f;
    }
    return e;
}

void op_state(const ts::proto::OpAnim& a, double t, OpState& st) {
    const float tf = static_cast<float>(t);
    float e = 0.0f;
    if (a.duration > 0.0f) {
        e = std::clamp((tf - a.delay) / a.duration, 0.0f, 1.0f);
    } else {
        e = tf >= a.delay ? 1.0f : 0.0f;
    }
    const float move = 1.0f - ease_value(a.ease, e);
    st.grow = ease_value(a.ease, e);
    st.dx = move * a.dx;
    st.dy = move * a.dy;
    st.alpha = a.alpha_from + (1.0f - a.alpha_from) * std::clamp(e * a.alpha_rate, 0.0f, 1.0f);
    if (a.flash_w > 0.0f) {
        const float z = (tf - a.flash_at) / a.flash_w;
        st.flash = 0.85f * std::exp(-z * z);
    }
    // Only scramble has noise (noise_until > 0). The clock is negative while a transition still
    // runs, so without that check every animated slide would show noise during its transition.
    st.noise = a.noise_until > 0.0f && tf < a.noise_until;
}

std::uint32_t scale_alpha(std::uint32_t rgba, float k) {
    const float a = static_cast<float>(rgba >> 24) * std::clamp(k, 0.0f, 1.0f);
    return (rgba & 0x00FFFFFFu) | (static_cast<std::uint32_t>(std::lround(a)) << 24);
}

std::uint32_t whiten(std::uint32_t rgba, float k) {
    std::uint32_t out = rgba & 0xFF000000u;
    for (int s = 0; s < 24; s += 8) {
        const float v = static_cast<float>((rgba >> s) & 0xFFu);
        out |= static_cast<std::uint32_t>(std::lround(v + (255.0f - v) * std::clamp(k, 0.0f, 1.0f))) << s;
    }
    return out;
}

std::uint32_t noise_hash(std::uint32_t a, std::uint32_t b) {
    std::uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    return h;
}

// `margin`: room for anti-aliasing around it, in layer pixels (a pixel and a half of the target).
void push_rect(std::vector<float>& v, float x, float y, float w, float h, float radius, std::uint32_t fill,
               std::uint32_t stroke, float stroke_w, float margin) {
    if (w <= 0.0f || h <= 0.0f) {
        return;
    }
    float c1[4];
    float c2[4];
    unpack(fill, c1);
    unpack(stroke, c2);
    const float hw = w * 0.5f;
    const float hh = h * 0.5f;
    const float rect[4] = {hw, hh, std::min(radius, std::min(hw, hh)), (stroke >> 24) != 0 ? stroke_w : 0.0f};
    const float m = margin;
    push_quad(v, x - m, y - m, x + w + m, y + h + m, -hw - m, -hh - m, hw + m, hh + m, c1, c2, rect, 0.0f);
}

}  // namespace

namespace {

// The crawl's plane. The slide lays the crawl out flat, like any other content, in a column whose
// top is at `top`; the column rises along a plane that leans back from the bottom edge of the
// slide. A point of the column at layer height y has risen d = risen - (y - top) past the bottom
// edge; there its depth is z = 1 + k d (z < 1: still below the edge), and it shows at
// x' = cx + (x - cx) / z, y' = horizon + (height - horizon) / z.
}  // namespace
// Where the crawl's plane meets the horizon: a fraction of the slide's height from the top.
constexpr float kCrawlHorizon = 0.08f;
namespace {

struct CrawlPlane {
    float cx = 0.0f;
    float height = 0.0f;
    float top = 0.0f;
    float risen = 0.0f;
    float k = 0.0f;
    float far = 0.12f;  // scale (1 / z) at which it has faded out
    float horizon = 0.0f;
    float alpha = 1.0f;
    float res = 1.0f;  // target pixels per layer pixel
};

constexpr float kCrawlNear = 0.5f;  // shapes reaching further below the edge are cut off here

float plane_z(const CrawlPlane& c, float y) {
    return 1.0f + c.k * (c.risen - (y - c.top));
}

float plane_fade(const CrawlPlane& c, float z) {
    return std::clamp((1.0f / z - c.far) / (2.0f * c.far), 0.0f, 1.0f);
}

// Pushes the flat column's box x0..x1, y0..y1 (local coordinates lx0..lx1, ly0..ly1) onto the
// plane: a trapezoid, cut off below the edge and faded with distance corner by corner.
void push_on_plane(std::vector<float>& v, const CrawlPlane& c, float x0, float y0, float x1, float y1, float lx0,
                   float ly0, float lx1, float ly1, std::uint32_t c1, std::uint32_t c2, const float rect[4],
                   float kind) {
    float zt = plane_z(c, y0);
    float zb = plane_z(c, y1);
    if (zt < 1.0f || zb * c.far > 1.0f || y1 <= y0) {
        return;  // all of it still below the edge, or gone into the distance
    }
    if (zb < kCrawlNear) {
        // The part below the near cut: off screen anyway, and past z = 0 it would fold over.
        const float y_cut = c.top + c.risen - (kCrawlNear - 1.0f) / c.k;
        ly1 = ly0 + (ly1 - ly0) * (y_cut - y0) / (y1 - y0);
        zb = kCrawlNear;
    }
    zt = std::max(zt, kCrawlNear);
    const float span = c.height - c.horizon;
    const float p[8] = {c.cx + (x0 - c.cx) / zt, c.horizon + span / zt, c.cx + (x1 - c.cx) / zt, c.horizon + span / zt,
                        c.cx + (x0 - c.cx) / zb, c.horizon + span / zb, c.cx + (x1 - c.cx) / zb, c.horizon + span / zb};
    const float w[4] = {zt, zt, zb, zb};
    float ct[4];
    float ct2[4];
    float cb[4];
    float cb2[4];
    unpack(scale_alpha(c1, c.alpha * plane_fade(c, zt)), ct);
    unpack(scale_alpha(c2, c.alpha * plane_fade(c, zt)), ct2);
    unpack(scale_alpha(c1, c.alpha * plane_fade(c, zb)), cb);
    unpack(scale_alpha(c2, c.alpha * plane_fade(c, zb)), cb2);
    if (ct[3] <= 0.0f && cb[3] <= 0.0f && ct2[3] <= 0.0f && cb2[3] <= 0.0f) {
        return;
    }
    push_trapezoid(v, p, w, lx0, ly0, lx1, ly1, ct, ct2, cb, cb2, rect, kind);
}

// A rounded rect on the plane (see push_rect).
void push_rect_on_plane(std::vector<float>& v, const CrawlPlane& c, float x, float y, float w, float h, float radius,
                        std::uint32_t fill, std::uint32_t stroke, float stroke_w) {
    if (w <= 0.0f || h <= 0.0f) {
        return;
    }
    const float hw = w * 0.5f;
    const float hh = h * 0.5f;
    const float rect[4] = {hw, hh, std::min(radius, std::min(hw, hh)), (stroke >> 24) != 0 ? stroke_w : 0.0f};
    // Room for anti-aliasing: a screen pixel or so, which far away is several layer pixels.
    const float m = 1.5f / c.res * std::clamp(plane_z(c, y), 1.0f, 1.0f / c.far);
    push_on_plane(v, c, x - m, y - m, x + w + m, y + h + m, -hw - m, -hh - m, hw + m, hh + m, fill, stroke, rect, 0.0f);
}

}  // namespace

bool Renderer::draw_crawl_op(std::vector<float>& v, const ts::proto::DrawOp& op, float alpha, float width,
                             float height, float top, float risen, float k, float far, float horizon) {
    // Every op of the crawl, laid out flat by the slide's layout like any other content, is
    // carried onto the plane corner by corner: text, its decorations, panels, pills, table rules.
    CrawlPlane c;
    c.cx = width * 0.5f;
    c.height = height;
    c.top = top;
    c.risen = risen;
    c.k = k;
    c.far = far;
    c.horizon = horizon;
    c.alpha = alpha;
    c.res = render_scale_;
    if (op.kind == ts::proto::OpKind::Rect) {
        push_rect_on_plane(v, c, op.x, op.y, op.w, op.h, op.radius, op.fill, op.stroke, op.stroke_w);
        return true;
    }
    const float z = plane_z(c, op.y);
    if (z < 1.0f - k * 2.0f * op.size || z * far > 1.0f) {
        return true;  // still below the bottom edge, or gone into the distance
    }
    const float inv = 1.0f / static_cast<float>(TextAtlas::kSize);
    const float rect[4] = {0, 0, 0, 0};
    // Glyphs come from the atlas at one of a few fixed sizes, each about 1.41 times the next: the
    // smallest one at least as large as the glyph on screen. A glyph keeps its image while it
    // shrinks through a step (only its corners move), so it does not wobble from frame to frame
    // the way re-rasterising at every pixel size made it.
    const float scale = 1.0f / std::max(z, kCrawlNear);
    const int level = scale >= 1.0f ? 0 : static_cast<int>(std::floor(-2.0f * std::log2(scale)));
    const int px = std::max(
        4, static_cast<int>(std::lround(op.size * render_scale_ * std::exp2(-0.5f * static_cast<float>(level)))));
    const float plane = op.size / static_cast<float>(px);  // layer pixels per atlas pixel
    for (std::size_t i = 0; i < op.text.size(); ++i) {
        TextAtlas::Glyph g;
        if (!atlas_.glyph(fonts_, op.font, op.text[i], px, g)) {
            return false;
        }
        if (g.w == 0) {
            continue;
        }
        const float left = op.x + op.xs[i] + static_cast<float>(g.left) * plane;
        const float up = op.y - static_cast<float>(g.top) * plane;
        push_on_plane(v, c, left, up, left + static_cast<float>(g.w) * plane, up + static_cast<float>(g.h) * plane,
                      g.x * inv, g.y * inv, (g.x + g.w) * inv, (g.y + g.h) * inv, op.color, 0, rect,
                      g.color ? 2.0f : 1.0f);
    }
    const float th = std::max(1.0f, op.size * 0.06f);
    if ((op.deco & ts::proto::kDecoUnderline) != 0) {
        push_rect_on_plane(v, c, op.x, op.y + op.size * 0.12f, op.w, th, th * 0.5f, op.color, 0, 0.0f);
    }
    if ((op.deco & ts::proto::kDecoStrike) != 0) {
        push_rect_on_plane(v, c, op.x, op.y - op.size * 0.3f, op.w, th, th * 0.5f, op.color, 0, 0.0f);
    }
    return true;
}

bool Renderer::draw_list(const ts::proto::DrawList& list, std::size_t begin, std::size_t end, float width,
                         float height, double anim_t, double pulse_t, double crawl_t) {
    std::vector<float> v;
    end = std::min(end, list.ops.size());
    v.reserve((end > begin ? end - begin : 0) * 6 * kOpsFloats * 4);
    const float inv = 1.0f / static_cast<float>(TextAtlas::kSize);
    const float none[4] = {0, 0, 0, 0};
    const float margin = 1.5f / render_scale_;  // anti-aliasing room for rects, in layer pixels
    // Pulse groups: each swells around the centre of its bounds, all on one beat.
    std::vector<float> bounds;  // per group: min x, min y, max x, max y
    for (std::size_t k = begin; k < end; ++k) {
        const ts::proto::DrawOp& op = list.ops[k];
        if (op.pulse == 0) {
            continue;
        }
        const std::size_t g = 4 * (op.pulse - 1);
        if (bounds.size() < g + 4) {
            const std::size_t from = bounds.size();
            bounds.resize(g + 4);
            for (std::size_t i = from; i < bounds.size(); i += 4) {
                bounds[i] = bounds[i + 1] = 1e30f;
                bounds[i + 2] = bounds[i + 3] = -1e30f;
            }
        }
        const bool text = op.kind == ts::proto::OpKind::Text;
        const float top = text ? op.y - 0.85f * op.size : op.y;
        const float bottom = text ? op.y + 0.25f * op.size : op.y + op.h;
        bounds[g] = std::min(bounds[g], op.x);
        bounds[g + 1] = std::min(bounds[g + 1], top);
        bounds[g + 2] = std::max(bounds[g + 2], op.x + op.w);
        bounds[g + 3] = std::max(bounds[g + 3], bottom);
    }
    const double period = std::max(0.1, static_cast<double>(list.pulse_period));
    const float beat = static_cast<float>(0.5 - 0.5 * std::cos(2.0 * 3.14159265358979 * pulse_t / period));
    const float grow = 0.06f * list.pulse_amount * beat;
    const float glow = std::min(0.6f, 0.22f * list.pulse_amount * beat);
    // The crawl: where its column starts and ends, and how far it has risen.
    float crawl_top = 1e30f;
    float crawl_bottom = -1e30f;
    for (std::size_t k = begin; k < end; ++k) {
        const ts::proto::DrawOp& op = list.ops[k];
        if (op.crawl) {
            crawl_top = std::min(crawl_top, op.kind == ts::proto::OpKind::Text ? op.y - op.size : op.y);
            crawl_bottom = std::max(crawl_bottom, op.kind == ts::proto::OpKind::Text ? op.y : op.y + op.h);
        }
    }
    const float crawl_k = 2.0f * std::sin(std::clamp(list.crawl_tilt, 10.0f, 80.0f) * 0.0174533f) / std::max(1.0f, height);
    const float crawl_far = 0.12f;  // scale at which the text has faded out
    const float crawl_horizon = kCrawlHorizon * height;
    float crawl_risen = static_cast<float>(std::max(0.0, crawl_t) * list.crawl_speed);
    if (list.crawl_loop && crawl_bottom > crawl_top) {
        const float total = crawl_bottom - crawl_top + (1.0f / crawl_far - 1.0f) / crawl_k + 0.1f * height;
        crawl_risen = std::fmod(crawl_risen, total);
    }
    for (std::size_t k = begin; k < end; ++k) {
        const ts::proto::DrawOp& src = list.ops[k];
        if (draw_group_ >= 0 && src.fx_group != draw_group_) {
            continue;  // another ::: effect section's (drawn in its own pass)
        }
        OpState st;
        if (src.animated) {
            op_state(src.anim, anim_t, st);
            if (st.alpha <= 0.0f) {
                continue;
            }
        }
        if (src.marquee != 0 && src.marquee <= list.marquees.size()) {
            // Marquees scroll left, a whole period at a time, on the viewer's clock.
            const ts::proto::Marquee& m = list.marquees[src.marquee - 1];
            st.dx -= static_cast<float>(std::fmod(pulse_t * static_cast<double>(m.speed), static_cast<double>(m.period)));
        }
        if (src.pulse != 0 && 4 * src.pulse <= bounds.size()) {
            const std::size_t g = 4 * (src.pulse - 1);
            st.scale = 1.0f + grow;
            st.cx = 0.5f * (bounds[g] + bounds[g + 2]);
            st.cy = 0.5f * (bounds[g + 1] + bounds[g + 3]);
            st.flash = std::max(st.flash, glow);
        }
        const ts::proto::DrawOp& op = src;
        if (op.crawl) {
            if (!draw_crawl_op(v, op, st.alpha, width, height, crawl_top, crawl_risen, crawl_k, crawl_far,
                               crawl_horizon)) {
                return false;
            }
            continue;
        }
        if (op.kind == ts::proto::OpKind::Rect) {
            std::uint32_t fill = scale_alpha(op.fill, st.alpha);
            std::uint32_t stroke = scale_alpha(op.stroke, st.alpha);
            if (op.pulse != 0) {
                fill = whiten(fill, st.flash * 0.4f);  // panels and bullets brighten less than text
                stroke = whiten(stroke, st.flash);
            }
            const float x = pulse_x(st, op.x + st.dx);
            const float y = pulse_y(st, op.y + st.dy);
            float w = op.w;
            if (op.animated && op.anim.w_from >= 0.0f) {
                w = op.anim.w_from + (op.w - op.anim.w_from) * st.grow;  // grows from its left edge
            }
            push_rect(v, x, y, w * st.scale, op.h * st.scale, op.radius * st.scale, fill, stroke,
                      op.stroke_w * st.scale, margin);
            continue;
        }
        std::uint32_t packed = scale_alpha(op.color, st.alpha);
        if (st.flash > 0.0f) {
            packed = whiten(packed, st.flash);
        }
        if (st.noise) {
            packed = scale_alpha(whiten(packed, 0.25f), 0.75f);
        }
        float color[4];
        unpack(packed, color);
        if (color[3] <= 0.0f) {
            continue;
        }
        // Rasterised for the target's pixels (a slide drawn at a reduced scale gets smaller glyphs,
        // not shrunken ones); `f` is layer pixels per atlas pixel.
        const int px = std::max(1, static_cast<int>(std::lround(op.size * render_scale_)));
        const float f = op.size / static_cast<float>(px);
        // Moving glyphs are placed at sub-pixel positions so the motion is smooth; still ones snap
        // to whole pixels (of the target) to stay crisp.
        const bool moving = st.dx != 0.0f || st.dy != 0.0f || st.scale != 1.0f;
        for (std::size_t i = 0; i < op.text.size(); ++i) {
            TextAtlas::Glyph g;
            char32_t ch = op.text[i];
            if (st.noise) {
                static constexpr char32_t kNoise[] = U"ABCDEFGHJKLMNPQRSTUVWXYZ0123456789#$%&*+=?<>";
                const std::uint32_t h = noise_hash(static_cast<std::uint32_t>(k * 131u + i),
                                                   static_cast<std::uint32_t>(std::max(0.0, anim_t) * 18.0));
                ch = kNoise[h % (std::size(kNoise) - 1)];
            }
            if (!atlas_.glyph(fonts_, op.font, ch, px, g)) {
                return false;
            }
            if (g.w == 0) {
                continue;
            }
            const float bx = op.x + op.xs[i] + st.dx;
            const float by = op.y + st.dy;
            float x0 = (moving ? bx : std::round(bx * render_scale_) / render_scale_) + static_cast<float>(g.left) * f;
            float y0 = (moving ? by : std::round(by * render_scale_) / render_scale_) - static_cast<float>(g.top) * f;
            float x1 = x0 + static_cast<float>(g.w) * f;
            float y1 = y0 + static_cast<float>(g.h) * f;
            if (st.scale != 1.0f) {
                x0 = pulse_x(st, x0);
                y0 = pulse_y(st, y0);
                x1 = pulse_x(st, x1);
                y1 = pulse_y(st, y1);
            }
            const float rect[4] = {0, 0, 0, 0};
            push_quad(v, x0, y0, x1, y1, g.x * inv, g.y * inv,
                      (g.x + g.w) * inv, (g.y + g.h) * inv, color, none, rect, g.color ? 2.0f : 1.0f);
        }
        // Decorations: thin bars under or through the run.
        const float th = std::max(1.0f, op.size * 0.06f);
        if ((op.deco & ts::proto::kDecoUnderline) != 0) {
            push_rect(v, pulse_x(st, op.x + st.dx), pulse_y(st, op.y + st.dy + op.size * 0.12f), op.w * st.scale,
                      th * st.scale, th * 0.5f * st.scale, packed, 0, 0.0f, margin);
        }
        if ((op.deco & ts::proto::kDecoStrike) != 0) {
            push_rect(v, pulse_x(st, op.x + st.dx), pulse_y(st, op.y + st.dy - op.size * 0.3f), op.w * st.scale,
                      th * st.scale, th * 0.5f * st.scale, packed, 0, 0.0f, margin);
        }
    }
    if (v.empty()) {
        return true;
    }
    glUseProgram(ops_program_);
    glUniform2f(loc(ops_program_, "u_layer"), width, height);
    glUniform1f(loc(ops_program_, "u_res"), render_scale_);
    glUniform1i(loc(ops_program_, "u_atlas"), 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, atlas_.texture());
    glBindVertexArray(ops_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, ops_vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(v.size() * sizeof(float)), v.data(), GL_STREAM_DRAW);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(v.size() / kOpsFloats));
    glBindVertexArray(0);
    return true;
}

void Renderer::timed_render(std::uint16_t id, Layer& layer, double time, bool overlay) {
    if (!profiling_) {
        render_layer(layer, time, overlay);
        return;
    }
    glFinish();
    const auto start = std::chrono::steady_clock::now();
    const std::size_t ops = layer.list.ops.size();
    render_layer(layer, time, overlay);
    glFinish();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    profile_ += std::format("{}{}: {:.1f} ms ({} ops, x{:g})", profile_.empty() ? "" : ", ", id, ms, ops, layer.res);
}

void Renderer::render_layer(Layer& layer, double time, bool overlay) {
    // The layer's own size (what its ops are laid out in), and the target's: smaller when the
    // slide is drawn at a reduced scale because it looks small on screen.
    const float lw = layer.list.width;
    const float lh = layer.list.height;
    render_scale_ = overlay ? 1.0f : layer.res;
    const int w = static_cast<int>(std::lround(lw * render_scale_));
    const int h = static_cast<int>(std::lround(lh * render_scale_));
    if (!layer.has_list || w <= 0 || h <= 0 || w > 16384 || h > 16384) {
        render_scale_ = 1.0f;
        return;
    }
    ensure_targets(layer, w, h, !overlay);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);

    // 1. Content over transparency (the overlay layer is drawn straight into its final texture).
    glBindFramebuffer(GL_FRAMEBUFFER, overlay ? layer.fbo : layer.content_fbo);
    glViewport(0, 0, w, h);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    const std::size_t n_ops = layer.list.ops.size();
    const std::size_t chrome = overlay ? n_ops : std::min<std::size_t>(layer.list.chrome_from, n_ops);
    const bool sections = !overlay && !layer.list.fx_groups.empty();
    draw_group_ = sections ? 0 : -1;  // ::: effect sections are drawn in passes of their own below
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (draw_list(layer.list, 0, chrome, lw, lh, time - layer.anim_origin,
                      time, layer.crawl_origin < 0.0 ? -1.0 : layer.crawl_t)) {
            break;
        }
        // The atlas is full: start it over (every other layer must then be drawn again too).
        atlas_.reset();
        invalidate_layers();
        glClear(GL_COLOR_BUFFER_BIT);
    }
    draw_graphics(layer, lw, lh);
    glDisable(GL_BLEND);

    if (!overlay) {
        glBindTexture(GL_TEXTURE_2D, layer.content_tex);
        glGenerateMipmap(GL_TEXTURE_2D);

        // 2. Background and effects.
        glBindFramebuffer(GL_FRAMEBUFFER, layer.fbo);
        glViewport(0, 0, w, h);
        const GLuint p = compose_program_;
        const ts::proto::BackdropSpec& bd = layer.shown;  // eased towards layer.backdrop
        glUseProgram(p);
        float clear[4];
        unpack(layer.list.clear, clear);
        glUniform2f(loc(p, "u_size"), static_cast<float>(w), static_cast<float>(h));
        glUniform3f(loc(p, "u_clear"), clear[0], clear[1], clear[2]);
        glUniform1i(loc(p, "u_effect"), bd.effect);
        const char* names[3] = {"u_c0", "u_c1", "u_c2"};
        for (int i = 0; i < 3; ++i) {
            glUniform3f(loc(p, names[i]), bd.rgb[i][0] / 255.0f, bd.rgb[i][1] / 255.0f, bd.rgb[i][2] / 255.0f);
        }
        glUniform1f(loc(p, "u_bg_t"), static_cast<float>(layer.bg_t));
        glUniform1f(loc(p, "u_cloud_t"), static_cast<float>(layer.cloud_t));
        glUniform1f(loc(p, "u_crawl_horizon"), layer.crawling ? kCrawlHorizon : -1.0f);
        glUniform1f(loc(p, "u_fx_t"), static_cast<float>(layer.fx_t));
        glUniform1f(loc(p, "u_ripple_t"), static_cast<float>(layer.ripple_t));
        glUniform1f(loc(p, "u_shine_t"), static_cast<float>(layer.shine_t));
        glUniform1f(loc(p, "u_glitch_t"), static_cast<float>(layer.glitch_t));
        glUniform1f(loc(p, "u_scale"), bd.params[1]);
        glUniform1f(loc(p, "u_intensity"), bd.params[2]);
        glUniform1i(loc(p, "u_fx"), bd.effects);
        glUniform1f(loc(p, "u_fx_intensity"), bd.fx_intensity);
        glUniform1fv(loc(p, "u_p"), static_cast<GLsizei>(bd.params.size()), bd.params.data());
        glUniform1i(loc(p, "u_content"), 0);
        glUniform1f(loc(p, "u_top_level"), std::floor(std::log2(static_cast<float>(std::max(w, h)))));
        glUniform1f(loc(p, "u_res"), render_scale_);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, layer.content_tex);
        glBindVertexArray(empty_vao_);
        glDrawArrays(GL_TRIANGLES, 0, 3);

        // 2b. Each ::: effect section: its content alone, with its own effects, over the picture
        // so far (which is its background: shadows fall on it, glass refracts it).
        if (sections) {
            ensure_spare(layer);
            glUniform1i(loc(p, "u_under_mode"), 1);
            glUniform1i(loc(p, "u_under"), 1);
            for (std::size_t g = 0; g < layer.list.fx_groups.size(); ++g) {
                const ts::proto::FxGroup& fg = layer.list.fx_groups[g];
                bool used = false;
                for (const ts::proto::DrawOp& op : layer.list.ops) {
                    used = used || op.fx_group == g + 1;
                }
                if (!used) {
                    continue;
                }
                glBindFramebuffer(GL_FRAMEBUFFER, layer.content_fbo);
                glViewport(0, 0, w, h);
                glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
                glClear(GL_COLOR_BUFFER_BIT);
                draw_group_ = static_cast<int>(g + 1);
                if (!draw_list(layer.list, 0, chrome, lw, lh,
                               time - layer.anim_origin, time,
                               layer.crawl_origin < 0.0 ? -1.0 : layer.crawl_t)) {
                    atlas_.reset();
                    invalidate_layers();  // drawn again (whole) on the next pass
                }
                glDisable(GL_BLEND);
                glBindTexture(GL_TEXTURE_2D, layer.content_tex);
                glGenerateMipmap(GL_TEXTURE_2D);
                // Compose into the spare picture, then make it the picture.
                glBindFramebuffer(GL_FRAMEBUFFER, layer.spare_fbo);
                glViewport(0, 0, w, h);
                glUseProgram(p);
                const Layer::FxClock clock = g < layer.fx_clocks.size() ? layer.fx_clocks[g] : Layer::FxClock{};
                glUniform1f(loc(p, "u_fx_t"), static_cast<float>(clock.fx_t));
                glUniform1f(loc(p, "u_ripple_t"), static_cast<float>(clock.ripple_t));
                glUniform1f(loc(p, "u_shine_t"), static_cast<float>(clock.shine_t));
                glUniform1f(loc(p, "u_glitch_t"), static_cast<float>(clock.glitch_t));
                glUniform1i(loc(p, "u_fx"), fg.effects);
                glUniform1f(loc(p, "u_fx_intensity"), fg.intensity);
                glUniform1fv(loc(p, "u_p"), static_cast<GLsizei>(fg.params.size()), fg.params.data());
                glActiveTexture(GL_TEXTURE1);
                glBindTexture(GL_TEXTURE_2D, layer.color_tex);
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, layer.content_tex);
                glBindVertexArray(empty_vao_);
                glDrawArrays(GL_TRIANGLES, 0, 3);
                std::swap(layer.fbo, layer.spare_fbo);
                std::swap(layer.color_tex, layer.spare_tex);
            }
            glUniform1i(loc(p, "u_under_mode"), 0);
            draw_group_ = -1;
        }
        glBindTexture(GL_TEXTURE_2D, layer.color_tex);
        glGenerateMipmap(GL_TEXTURE_2D);

        // 3. Chrome (footer, progress bar) goes into the content texture, which is free again. The
        // quad shader puts it on top, so neither effects nor flat transitions ever touch it.
        glBindFramebuffer(GL_FRAMEBUFFER, layer.content_fbo);
        glViewport(0, 0, w, h);
        glClear(GL_COLOR_BUFFER_BIT);
        if (chrome < n_ops &&
            !draw_list(layer.list, chrome, n_ops, lw, lh, time - layer.anim_origin,
                       time, -1.0)) {
            atlas_.reset();
            invalidate_layers();  // drawn again (whole) on the next pass
        }
        glDisable(GL_BLEND);
        glBindTexture(GL_TEXTURE_2D, layer.content_tex);
        glGenerateMipmap(GL_TEXTURE_2D);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, target_fbo_);
    render_scale_ = 1.0f;
    layer.dirty = false;
}

void Renderer::draw(const ts::Pose& camera, std::vector<LayerInstance> instances, std::uint16_t hud_id, int fb_w,
                    int fb_h, double time, bool resizing) {
    const double aspect = static_cast<double>(fb_w) / std::max(1, fb_h);
    const double fov = camera.height > 0.01 ? camera.height : 0.7;
    const double tan_half = std::tan(fov * 0.5);
    // A framed slide fills the window. When it differs from the window by an odd number of pixels,
    // shift the image by half a pixel so slide texels land on pixel centres.
    int grid_w = fb_w;
    int grid_h = fb_h;
    if (!instances.empty()) {
        grid_w = static_cast<int>(std::lround(instances.front().pose.width));
        grid_h = static_cast<int>(std::lround(instances.front().pose.height));
    }
    const double shift_x = ((fb_w - grid_w) % 2 != 0) ? 1.0 / fb_w : 0.0;
    const double shift_y = ((fb_h - grid_h) % 2 != 0) ? 1.0 / fb_h : 0.0;
    const double znear = std::max(1.0, fb_h * 0.02);
    const Mat4 proj = perspective(fov, aspect, znear, znear * 200000.0, shift_x, shift_y);
    const Mat4 view_proj = mul(proj, view_matrix(camera));

    profile_.clear();
    const double dt = last_draw_time_ < 0.0 ? 0.0 : std::clamp(time - last_draw_time_, 0.0, 0.25);
    last_draw_time_ = time;
    for (auto& entry : layers_) {
        advance_effects(entry.second, dt);
    }

    // 1. Layer images. What can be seen (inside the view, the overlay, or the old slide of a
    // running flat transition) is brought up to date now. Off-screen slides keep their last
    // image; their pending updates are spread out, one per frame, so a burst of arriving slides
    // (after connecting or a reload) never stalls a frame, and text animations off screen wait.
    std::map<std::uint16_t, bool> visible;
    std::map<std::uint16_t, float> on_screen;  // how large each visible layer looks (see screen_scale)
    for (const LayerInstance& inst : instances) {
        bool& v = visible[inst.id];
        const Mat4 mvp = mul(view_proj, model_matrix(inst.pose));
        const bool seen = inst.pose.opacity > 0.0 && quad_on_screen(mvp);
        v = v || seen;
        const auto it = layers_.find(inst.id);
        if (seen && it != layers_.end()) {
            float& f = on_screen[inst.id];
            f = std::max(f, screen_scale(mvp, fb_w, fb_h, it->second.list.width, it->second.list.height));
        }
    }
    // A slide that fills the whole window hides every slide entirely behind it (slides are
    // opaque): those need no drawing, however large they would look.
    float cover_depth = -1.0f;  // the farthest point of the nearest window-filling slide
    for (const LayerInstance& inst : instances) {
        float nx[4];
        float ny[4];
        float depth[4];
        if (inst.id == hud_id || inst.pose.opacity < 0.999 ||
            !quad_corners(mul(view_proj, model_matrix(inst.pose)), nx, ny, depth) || !covers_window(nx, ny)) {
            continue;
        }
        const float far = std::max(std::max(depth[0], depth[1]), std::max(depth[2], depth[3]));
        cover_depth = cover_depth < 0.0f ? far : std::min(cover_depth, far);
    }
    if (cover_depth > 0.0f) {
        for (const LayerInstance& inst : instances) {
            float nx[4];
            float ny[4];
            float depth[4];
            if (inst.id == hud_id || !quad_corners(mul(view_proj, model_matrix(inst.pose)), nx, ny, depth)) {
                continue;
            }
            const float near = std::min(std::min(depth[0], depth[1]), std::min(depth[2], depth[3]));
            if (near > cover_depth * 1.001f) {
                bool other = false;  // another instance of the same layer may still be seen
                for (const LayerInstance& o : instances) {
                    other = other || (o.id == inst.id && &o != &inst);
                }
                if (!other) {
                    visible[inst.id] = false;
                }
            }
        }
    }
    for (const auto& tr : transitions_) {
        if (time < tr.second.start + tr.second.spec.duration) {
            visible[tr.second.spec.from] = true;
        }
    }
    visible[hud_id] = true;
    int background_budget = 1;
    for (int pass = 0; pass < 2; ++pass) {
        // The second pass only repeats renders that a full glyph atlas undid in this frame.
        for (auto& entry : layers_) {
            Layer& l = entry.second;
            const auto vis_it = visible.find(entry.first);
            const bool vis = vis_it != visible.end() && vis_it->second;
            if (pass == 0) {
                if (l.crawling) {
                    // The crawl runs while the slide can be seen, and starts over when it comes back.
                    if (vis && l.crawl_origin < 0.0) {
                        l.crawl_origin = time;
                        l.crawl_t = 0.0;
                    } else if (!vis && l.crawl_origin >= 0.0) {
                        l.crawl_origin = -1.0;
                        l.dirty = true;  // back to the start: the text waits below the edge
                    }
                }
                if (l.anim_running) {
                    // Text animations redraw the content every frame until the last op settles,
                    // and once more after that to leave it in its final state.
                    l.dirty = true;
                    l.anim_running = time - l.anim_origin < l.anim_end;
                }
                if (l.fade_ready) {
                    // Reloaded content is about to replace the old picture: keep a copy to fade
                    // from, if the slide can be seen at all.
                    l.fade_ready = false;
                    if (vis && time < reload_until_ && l.color_tex != 0) {
                        snapshot(l);
                        l.fade_start = time;
                    }
                }
            }
            // Slides that look small are drawn at about their size on screen: far cheaper for
            // animated ones in view at the side. Coming closer, a slide is drawn again larger at
            // once; it only gets smaller when it is drawn anyway.
            float want = 1.0f;
            const auto os = on_screen.find(entry.first);
            if (vis && entry.first != hud_id && os != on_screen.end()) {
                want = render_scale_for(os->second);
            }
            if (pass == 0 && vis && want > l.res) {
                l.res = want;
                l.dirty = true;
            }
            bool render = false;
            if (l.dirty) {
                if (vis) {
                    render = true;
                } else if (pass == 0 && background_budget > 0) {
                    render = true;  // an off-screen slide, so it is ready when it comes into view
                    --background_budget;
                }
            } else if (pass == 0 && vis && animated(l)) {
                render = true;  // animated background or effects
            }
            if (render) {
                l.res = vis ? want : 1.0f;  // drawn ahead of time off screen: at full size
                timed_render(entry.first, l, time, entry.first == hud_id);
            }
        }
    }

    // 2. The stage.
    glBindFramebuffer(GL_FRAMEBUFFER, target_fbo_);
    glViewport(0, 0, fb_w, fb_h);
    // Until a slide can be shown (the viewer has just started, or is waiting for its first slide),
    // the window is a plain dark grey like the default slide background: the space behind the
    // slides only belongs around slides.
    bool any_slide = false;
    for (const LayerInstance& inst : instances) {
        const auto it = layers_.find(inst.id);
        any_slide = any_slide || (inst.id != hud_id && it != layers_.end() && it->second.color_tex != 0);
    }
    if (!any_slide) {
        glClearColor(19.0f / 255.0f, 20.0f / 255.0f, 26.0f / 255.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        return;
    }
    if (resizing) {
        // The window has outgrown the layout for a moment: fill the margin with the framed slide's
        // background, so the slide looks wider instead of the stage showing through.
        // Only that slide is drawn: neighbours on a 3D stage would show at the sides.
        float best = 1e30f;
        std::uint16_t framed = hud_id;
        float colour[3] = {19.0f / 255.0f, 20.0f / 255.0f, 26.0f / 255.0f};
        for (const LayerInstance& inst : instances) {
            const auto it = layers_.find(inst.id);
            if (inst.id == hud_id || it == layers_.end() || !it->second.has_list || inst.pose.opacity <= 0.0) {
                continue;
            }
            const float d = distance_from_centre(mul(view_proj, model_matrix(inst.pose)));
            if (d < best) {
                best = d;
                framed = inst.id;
                background_colour(it->second.backdrop, it->second.list.clear, colour);
            }
        }
        std::vector<LayerInstance> kept;
        for (const LayerInstance& inst : instances) {
            if (inst.id == framed || inst.id == hud_id) {
                kept.push_back(inst);
            }
        }
        instances = std::move(kept);
        glClearColor(colour[0], colour[1], colour[2], 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    } else {
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    }

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glUseProgram(sky_program_);
    const ts::Vec3 right = ts::rotate(camera.rotation, {1, 0, 0});
    const ts::Vec3 up = ts::rotate(camera.rotation, {0, 1, 0});
    const ts::Vec3 forward = ts::rotate(camera.rotation, {0, 0, -1});
    glUniform3f(loc(sky_program_, "u_right"), static_cast<float>(right.x), static_cast<float>(right.y), static_cast<float>(right.z));
    glUniform3f(loc(sky_program_, "u_up"), static_cast<float>(up.x), static_cast<float>(up.y), static_cast<float>(up.z));
    glUniform3f(loc(sky_program_, "u_forward"), static_cast<float>(forward.x), static_cast<float>(forward.y),
                static_cast<float>(forward.z));
    glUniform2f(loc(sky_program_, "u_tan"), static_cast<float>(tan_half * aspect), static_cast<float>(tan_half));
    glBindVertexArray(empty_vao_);
    if (!resizing) {
        glDrawArrays(GL_TRIANGLES, 0, 3);  // the space behind the slides
    }

    // Back to front, so fading slides blend over whatever is behind them.
    std::vector<std::pair<double, std::size_t>> order;
    for (std::size_t i = 0; i < instances.size(); ++i) {
        order.emplace_back(ts::length(instances[i].pose.position - camera.position), i);
    }
    std::sort(order.begin(), order.end());
    std::reverse(order.begin(), order.end());

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    const GLuint qp = quad_program_;
    glUseProgram(qp);
    glUniform1i(loc(qp, "u_tex"), 0);
    glUniform1i(loc(qp, "u_from"), 1);
    glUniform1i(loc(qp, "u_chrome"), 2);
    glBindVertexArray(quad_vao_);
    for (const auto& [distance, index] : order) {
        const LayerInstance& inst = instances[index];
        const auto it = layers_.find(inst.id);
        if (it == layers_.end() || it->second.color_tex == 0 || inst.pose.opacity <= 0.001) {
            continue;
        }
        const Mat4 mvp = mul(view_proj, model_matrix(inst.pose));
        glUniformMatrix4fv(loc(qp, "u_mvp"), 1, GL_FALSE, mvp.m);
        glUniform1f(loc(qp, "u_opacity"), static_cast<float>(std::min(1.0, inst.pose.opacity)));
        int trans = 0;
        unsigned reverse_from = 0;  // reversed transition: the picture it starts from goes on top
        const auto tr = transitions_.find(inst.id);
        if (tr != transitions_.end()) {
            const double p = (time - tr->second.start) / std::max(0.01f, tr->second.spec.duration);
            const auto from = layers_.find(tr->second.spec.from);
            if (p < 1.0 && from != layers_.end() && from->second.color_tex != 0) {
                trans = static_cast<int>(tr->second.spec.kind);
                glUniform1f(loc(qp, "u_seed"), static_cast<float>(tr->second.spec.seed % 1000u));
                if (tr->second.spec.reverse) {
                    // Backwards: the forward transition from this slide to the one being left,
                    // its progress running down from 1 to 0.
                    glUniform1f(loc(qp, "u_p"), static_cast<float>(std::clamp(1.0 - p, 0.0, 1.0)));
                    glActiveTexture(GL_TEXTURE1);
                    glBindTexture(GL_TEXTURE_2D, it->second.color_tex);
                    reverse_from = from->second.color_tex;
                } else {
                    glUniform1f(loc(qp, "u_p"), static_cast<float>(std::max(0.0, p)));
                    glActiveTexture(GL_TEXTURE1);
                    glBindTexture(GL_TEXTURE_2D, from->second.color_tex);
                }
            }
        }
        if (trans == 0 && it->second.fade_start >= 0.0) {
            // Reload: the old picture fades out over the new one.
            const double p = (time - it->second.fade_start) / std::max(0.01f, reload_fade_);
            if (p < 1.0 && it->second.snap_tex != 0) {
                trans = static_cast<int>(ts::proto::FlatTransition::Fade);
                glUniform1f(loc(qp, "u_p"), static_cast<float>(std::max(0.0, p)));
                glActiveTexture(GL_TEXTURE1);
                glBindTexture(GL_TEXTURE_2D, it->second.snap_tex);
            } else {
                it->second.fade_start = -1.0;
            }
        }
        glUniform1i(loc(qp, "u_trans"), trans);
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, it->second.content_tex);
        glUniform2f(loc(qp, "u_px"), static_cast<float>(it->second.tex_w), static_cast<float>(it->second.tex_h));
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, reverse_from != 0 ? reverse_from : it->second.color_tex);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);

    // 3. Overlay (help, go-to prompt): screen space, pixel exact, premultiplied.
    const auto hud = layers_.find(hud_id);
    if (hud != layers_.end() && hud->second.color_tex != 0) {
        const int hw = hud->second.tex_w;
        const int hh = hud->second.tex_h;
        const int ox = (fb_w - hw + 1) / 2;
        const int oy = (fb_h - hh + 1) / 2;
        glViewport(ox, oy, hw, hh);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glUseProgram(blit_program_);
        glUniform1i(loc(blit_program_, "u_tex"), 0);
        glUniform2i(loc(blit_program_, "u_origin"), ox, oy);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, hud->second.color_tex);
        glBindVertexArray(empty_vao_);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glViewport(0, 0, fb_w, fb_h);
    }
    glDisable(GL_BLEND);
    glBindVertexArray(0);
}

void Renderer::set_bitmap(std::uint32_t id, int width, int height, const std::vector<std::uint8_t>& rgba) {
    Bitmap& b = bitmaps_[id];
    if (b.tex == 0) {
        glGenTextures(1, &b.tex);
    }
    b.w = width;
    b.h = height;
    glBindTexture(GL_TEXTURE_2D, b.tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenerateMipmap(GL_TEXTURE_2D);
    // Only layers showing this bitmap change (bitmaps normally arrive before their layers).
    for (auto& entry : layers_) {
        bool uses = false;
        for (const ts::proto::GraphicItem& g : entry.second.graphics) {
            uses = uses || g.bitmap == id;
            for (const ts::proto::ShapeInstance& sh : g.shapes) {
                uses = uses || sh.bitmap == id;
            }
        }
        if (uses) {
            entry.second.dirty = true;
        }
    }
}

void Renderer::set_backdrop(std::uint16_t id, const ts::proto::BackdropSpec& spec) {
    Layer& layer = layers_[id];
    layer.backdrop = spec;
    layer.backdrop_set = true;
    layer.dirty = true;
}

void Renderer::set_graphics(std::uint16_t id, std::vector<ts::proto::GraphicItem> items) {
    Layer& layer = layers_[id];
    layer.graphics = std::move(items);
    layer.dirty = true;
}

void Renderer::draw_graphics(const Layer& layer, float width, float height) {
    if (layer.graphics.empty()) {
        return;
    }
    glEnable(GL_BLEND);
    glBindVertexArray(quad_vao_);
    glActiveTexture(GL_TEXTURE0);
    for (const ts::proto::GraphicItem& g : layer.graphics) {
        // The area in layer pixels, and the picture fitted into it with its own proportions.
        const float ax = g.x * 1.0f;
        const float ay = g.y * 1.0f;
        const float aw = g.w * 1.0f;
        const float ah = g.h * 1.0f;
        float pw = 0.0f;
        float ph = 0.0f;
        if (g.kind == ts::proto::GraphicKind::Image) {
            const auto bm = bitmaps_.find(g.bitmap);
            if (bm == bitmaps_.end()) {
                continue;
            }
            pw = static_cast<float>(bm->second.w);
            ph = static_cast<float>(bm->second.h);
        } else {
            pw = g.scene_w;
            ph = g.scene_h;
        }
        if (pw <= 0.0f || ph <= 0.0f) {
            continue;
        }
        const float k = std::min(aw / pw, ah / ph);
        const float fw = pw * k;
        const float fh = ph * k;
        const float fx = ax + (aw - fw) * 0.5f;
        const float fy = ay + (ah - fh) * 0.5f;

        if (g.kind == ts::proto::GraphicKind::Image) {
            glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            glUseProgram(picture_program_);
            glUniform2f(loc(picture_program_, "u_layer"), width, height);
            glUniform4f(loc(picture_program_, "u_rect"), fx, fy, fw, fh);
            glUniform1i(loc(picture_program_, "u_tex"), 0);
            glUniform1i(loc(picture_program_, "u_solid"), 0);
            glBindTexture(GL_TEXTURE_2D, bitmaps_[g.bitmap].tex);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            continue;
        }

        if ((g.background >> 24) != 0) {
            glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            glUseProgram(picture_program_);
            glUniform2f(loc(picture_program_, "u_layer"), width, height);
            glUniform4f(loc(picture_program_, "u_rect"), fx, fy, fw, fh);
            glUniform1i(loc(picture_program_, "u_solid"), 1);
            glUniform4f(loc(picture_program_, "u_fill"), static_cast<float>(g.background & 0xFF) / 255.0f,
                        static_cast<float>((g.background >> 8) & 0xFF) / 255.0f,
                        static_cast<float>((g.background >> 16) & 0xFF) / 255.0f, 1.0f);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }
        // Shapes: premultiplied output, clipped to the scene's frame. A scene without a background
        // has no visible frame, and a cut along an invisible line looks wrong: there shapes may
        // reach past its top and bottom (a ball bouncing above the drawing), by up to half its
        // height. The sides stay clipped: shapes that wrap around leave and return there.
        const float overflow = (g.background >> 24) != 0 ? 0.0f : 0.5f * g.scene_h;
        glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glUseProgram(shape_program_);
        const GLuint p = shape_program_;
        glUniform2f(loc(p, "u_layer"), width, height);
        glUniform3f(loc(p, "u_map"), fx, fy, k);
        glUniform1i(loc(p, "u_bitmap"), 0);
        for (const ts::proto::ShapeInstance& s : g.shapes) {
            // Screen area the shape can touch: its bounds, within its clip and the scene frame.
            const float x0 = std::max({s.bounds[0], s.clip[0], 0.0f});
            const float y0 = std::max({s.bounds[1], s.clip[1], -overflow});
            const float x1 = std::min({s.bounds[2], s.clip[2], g.scene_w});
            const float y1 = std::min({s.bounds[3], s.clip[3], g.scene_h + overflow});
            if (x1 <= x0 || y1 <= y0) {
                continue;
            }
            glUniform4f(loc(p, "u_rect"), fx + x0 * k - 1.0f, fy + y0 * k - 1.0f, (x1 - x0) * k + 2.0f,
                        (y1 - y0) * k + 2.0f);
            glUniform1i(loc(p, "u_kind"), s.kind);
            glUniform4f(loc(p, "u_color"), static_cast<float>(s.color & 0xFF) / 255.0f,
                        static_cast<float>((s.color >> 8) & 0xFF) / 255.0f,
                        static_cast<float>((s.color >> 16) & 0xFF) / 255.0f, static_cast<float>(s.color >> 24) / 255.0f);
            glUniform4f(loc(p, "u_color2"), static_cast<float>(s.color2 & 0xFF) / 255.0f,
                        static_cast<float>((s.color2 >> 8) & 0xFF) / 255.0f,
                        static_cast<float>((s.color2 >> 16) & 0xFF) / 255.0f, static_cast<float>(s.color2 >> 24) / 255.0f);
            glUniform4f(loc(p, "u_geo0"), s.x, s.y, s.x2, s.y2);
            glUniform4f(loc(p, "u_geo1"), s.w, s.h, s.r, s.thickness);
            glUniform4f(loc(p, "u_geo2"), s.count, s.spacing, s.mark, s.belt_offset);
            glUniform1f(loc(p, "u_scale"), s.scale > 0.0f ? s.scale : 1.0f);
            glUniform4f(loc(p, "u_pose0"), s.dx, s.dy, s.cos_a, s.sin_a);
            glUniform4f(loc(p, "u_pose1"), s.pivot_x, s.pivot_y, s.sx != 0.0f ? s.sx : 1.0f, s.sy != 0.0f ? s.sy : 1.0f);
            glUniform4f(loc(p, "u_pose2"), s.anchor_x, s.anchor_y, s.alpha, s.hue);
            glUniform4f(loc(p, "u_clip"), s.clip[0], s.clip[1], s.clip[2], s.clip[3]);
            const int n = std::min<int>(64, static_cast<int>(s.points.size() / 2));
            glUniform1i(loc(p, "u_npts"), n);
            if (n > 0) {
                glUniform2fv(loc(p, "u_pts"), n, s.points.data());
            }
            const auto bm = bitmaps_.find(s.bitmap);
            glBindTexture(GL_TEXTURE_2D, bm != bitmaps_.end() ? bm->second.tex : 0);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }
    }
    glDisable(GL_BLEND);
    glBindVertexArray(0);
}

void Renderer::read_pixels(int fb_w, int fb_h, std::vector<std::uint8_t>& rgb) const {
    rgb.resize(static_cast<std::size_t>(fb_w) * static_cast<std::size_t>(fb_h) * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    if (target_fbo_ == 0) {
        glReadBuffer(GL_BACK);
        glReadPixels(0, 0, fb_w, fb_h, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
        return;
    }
    // Off screen: resolve the multisampled frame, then read that.
    glBindFramebuffer(GL_READ_FRAMEBUFFER, target_fbo_);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, resolve_fbo_);
    glBlitFramebuffer(0, 0, target_w_, target_h_, 0, 0, target_w_, target_h_, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, resolve_fbo_);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glReadPixels(0, 0, fb_w, fb_h, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
    glBindFramebuffer(GL_FRAMEBUFFER, target_fbo_);
}

}  // namespace tsv
