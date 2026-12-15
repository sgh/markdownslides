#pragma once

// The graphics API seen from the renderer. Renderer (renderer.cpp) decides what to draw: layer
// images, effect clocks, display-list geometry, the 3D stage. A GpuDevice draws it with one
// graphics API: gl/gl_device.cpp is the OpenGL 3.3 one. Nothing outside a device includes an API's
// headers, so another backend (Vulkan, Direct3D) is a new GpuDevice and a line in main.cpp.
//
// Each draw call is one whole pass with all of its parameters in a plain struct: a backend makes
// each kind of pass one pipeline (shaders, blending, depth) and its struct one block of constants.
// The passes' shaders live with the backend (gl/shaders/ for OpenGL): what each pass computes is
// documented at its struct, and the shader files are the reference implementation.
//
// Conventions for every backend:
//  - Colours are straight RGBA floats 0..1 unless a pass says premultiplied.
//  - Layer pixels: a slide's own coordinate system, origin top-left, y down, `layer_w` x
//    `layer_h`. A layer is drawn into a target of round(layer size * res) pixels.
//  - Textures are RGBA8, rows top to bottom; a texture's pixel (0, 0) is the top-left corner of
//    the picture drawn into it.

#include "effect_slots.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace mdsv {

// A texture of the device; 0 is none. A render texture can also be drawn into.
using TextureId = std::uint32_t;
// set_target() with this draws to the frame: the window, or the off-screen image (set_offscreen).
inline constexpr TextureId kFrameTarget = 0;

enum class Sampling {
    Linear,       // bilinear, no mipmaps
    Mipmapped,    // trilinear; generate_mipmaps() after drawing into it
    Anisotropic,  // as Mipmapped, with anisotropic filtering (seen at an angle on the 3D stage)
    LinearFloat,  // bilinear, no mipmaps, 16-bit float channels (smooth gradients: a cached glow)
};

// Display-list geometry (see Renderer::draw_list): triangles, kOpVertexFloats floats per vertex:
//   pos(2)    position in layer pixels
//   local(2)  rect: position relative to the rect's centre; glyph: atlas coordinates 0..1
//   color(4)  fill / text colour
//   color2(4) rect outline colour
//   rect(4)   rect: half width, half height, corner radius, outline width (layer pixels)
//   kind(1)   0: rounded rect as a signed distance field, anti-aliased over one target pixel;
//             1: glyph, coverage in the atlas's alpha (raised to the power 0.85);
//             2: colour glyph, premultiplied RGBA from the atlas times color.a
//   w(1)      clip w: the position is multiplied by it, so the GPU interpolates perspective-
//             correctly across a crawl's trapezoids (1 for everything flat)
// Output premultiplied, blended over the target (one, one minus source alpha).
inline constexpr std::size_t kOpVertexFloats = 18;

struct OpsPass {
    const float* vertices = nullptr;
    std::size_t vertex_count = 0;
    TextureId atlas = 0;
    float layer_w = 0.0f;
    float layer_h = 0.0f;
    float res = 1.0f;  // target pixels per layer pixel
};

// A picture (a bitmap, or a solid colour) stretched over `rect` (x, y, w, h in layer pixels),
// blended with straight alpha.
struct PicturePass {
    float layer_w = 0.0f;
    float layer_h = 0.0f;
    float rect[4] = {0, 0, 0, 0};
    TextureId texture = 0;
    bool solid = false;              // draw `fill` instead of the texture
    float fill[4] = {0, 0, 0, 1};
};

// One animated scene shape (proto::ShapeInstance), drawn as vector geometry over `rect`: every
// target pixel takes 4 x 4 samples, maps each into scene units (map), undoes the pose and tests
// the shape. Output premultiplied, blended (one, one minus source alpha).
struct ShapePass {
    float layer_w = 0.0f;
    float layer_h = 0.0f;
    float res[2] = {1, 1};           // target pixels per layer pixel, per axis
    float map[3] = {0, 0, 1};        // scene -> layer pixels: origin x, origin y, pixels per unit
    float rect[4] = {0, 0, 0, 0};    // area to cover, in layer pixels
    int kind = 0;                    // mds::ShapeKind
    float color[4] = {0, 0, 0, 0};
    float color2[4] = {0, 0, 0, 0};
    float geo0[4] = {0, 0, 0, 0};    // x y x2 y2
    float geo1[4] = {0, 0, 0, 0};    // w h r thickness
    float geo2[4] = {0, 0, 0, 0};    // count spacing mark belt_offset
    float scale = 1.0f;              // text: scene units per font pixel
    float pose0[4] = {0, 0, 1, 0};   // dx dy cos sin
    float pose1[4] = {0, 0, 1, 1};   // pivot.xy sx sy
    float pose2[4] = {0, 0, 1, 0};   // anchor.xy alpha hue
    float clip[4] = {0, 0, 0, 0};
    const float* points = nullptr;   // poly: x, y pairs
    int point_count = 0;             // ... how many (at most 64)
    TextureId bitmap = 0;            // text (block-font mask) or image shapes
};

// A layer's picture: its background (the theme colour, or an animated backdrop) and over it the
// content texture with the content effects. Replaces the target's pixels (no blending).
// See gl/shaders/compose/ for what each backdrop and effect computes.
struct ComposePass {
    TextureId content = 0;           // premultiplied, mipmapped (coarse levels serve as blurs)
    // ::: effect sections: the picture so far, which the section's effects see behind its content
    // (shadows fall on it, glass refracts it). 0: none, the backdrop is drawn instead.
    TextureId under = 0;
    float clear[3] = {0, 0, 0};      // the slide's background colour
    int backdrop = 0;                // animated background number (0: none, a plain colour)
    float colors[3][3] = {};         // its three colours
    float bg_t = 0.0f;               // its clock (time x background speed)
    float cloud_t = 0.0f;            // the stars background's nebulae clock
    float scale = 1.0f;              // background.scale
    float intensity = 1.0f;          // background.intensity
    float crawl_horizon = -1.0f;     // a crawl's horizon (fraction of the height), < 0: none
    int effects = 0;                 // content effect bits
    float fx_intensity = 1.0f;
    float fx_t = 0.0f;               // effect clocks (see EffectClock)
    float ripple_t = 0.0f;
    float shine_t = 0.0f;
    float glitch_t = 0.0f;
    float fire_t = 0.0f;
    float fireworks_t = 0.0f;        // the fireworks' clock (EffectClock::fireworks_t)
    float pause_fade = 1.0f;         // 1, easing to 0 when paused: flames die out
    float flame_drift = 0.0f;        // how fast the burning content scrolls left (marquee_velocity)
    mds::EffectParams params{};      // every property slot (common/effect_slots.hpp)
    float res = 1.0f;                // target pixels per layer pixel
    // The glow (glow.glsl): 0 worked out here from the content's blurs; 1 this pass only works it
    // out, into a target of 1 / frag_scale the content's size (full_w x full_h); 2 it is read
    // from `glow`, made by such a pass.
    int glow_mode = 0;
    TextureId glow = 0;
    float frag_scale = 1.0f;
    int full_w = 0;  // the content's size (0: the target's)
    int full_h = 0;
    // Only these target pixels are drawn (from the bottom-left corner); w = 0: all of them.
    int scissor[4] = {0, 0, 0, 0};
};

// The space behind the slides, filling the target: a dark gradient and stars fixed to directions.
// The camera's axes and the tangents of half its field of view (x, y).
struct SkyPass {
    float right[3] = {1, 0, 0};
    float up[3] = {0, 1, 0};
    float forward[3] = {0, 0, -1};
    float tan_half[2] = {1, 1};
};

// A layer on the 3D stage: the unit quad (-0.5..0.5, counter-clockwise) through `mvp`, depth
// tested (less or equal), back faces culled, blended with straight alpha at `opacity`. During a
// flat transition `from` is blended in by transition `transition` (mds::proto::FlatTransition) at
// progress 0..1; `chrome` (footer, progress bar; premultiplied) goes on top of it all.
// See gl/shaders/quad/.
struct LayerQuadPass {
    float mvp[16] = {};              // column-major
    float opacity = 1.0f;
    TextureId picture = 0;
    TextureId from = 0;
    TextureId chrome = 0;
    int transition = 0;              // 0: none
    float progress = 0.0f;
    float seed = 0.0f;               // varies patterns (dissolve) between transitions
    float picture_px[2] = {0, 0};    // the picture's size in pixels
};

class GpuDevice {
public:
    GpuDevice() = default;
    GpuDevice(const GpuDevice&) = delete;
    GpuDevice& operator=(const GpuDevice&) = delete;
    virtual ~GpuDevice() = default;

    // Shaders and fixed resources. False with `error` set if the API cannot run them.
    virtual bool init(std::string& error) = 0;
    // Frees everything; the device can still be destroyed afterwards. Call while the window lives.
    virtual void release() = 0;

    // The frame. present() shows the frame drawn (a no-op off screen); set_vsync paces it.
    virtual void present() = 0;
    virtual void set_vsync(bool on) = 0;
    virtual void finish() = 0;  // waits until the GPU is done (for timing)
    // Frames go to an off-screen image of w x h pixels (multisampled like the window) instead of
    // the window, for --export. False if the device cannot make one.
    virtual bool set_offscreen(int w, int h, int samples, std::string& error) = 0;
    // The frame just drawn (RGB, bottom row first).
    virtual void read_pixels(int w, int h, std::vector<std::uint8_t>& rgb) = 0;

    // Textures. `rgba` may be null (contents undefined until drawn or updated).
    virtual TextureId create_texture(int w, int h, Sampling sampling, const std::uint8_t* rgba) = 0;
    virtual TextureId create_render_texture(int w, int h, Sampling sampling) = 0;
    virtual void update_texture(TextureId texture, int x, int y, int w, int h, const std::uint8_t* rgba) = 0;
    virtual void destroy_texture(TextureId texture) = 0;
    virtual void generate_mipmaps(TextureId texture) = 0;
    // Copies the top-left w x h pixels of one render texture into another.
    virtual void copy_texture(TextureId from, TextureId to, int w, int h) = 0;
    // Copies a w x h rectangle at x, y (from the bottom-left corner) to the same place in another.
    virtual void copy_texture_rect(TextureId from, TextureId to, int x, int y, int w, int h) = 0;

    // A render texture's pixels (RGBA, rows top to bottom, as drawn), and its size. Waits for the
    // GPU: for small textures, now and then (the snow effect's mask).
    virtual void read_texture(TextureId texture, std::vector<std::uint8_t>& rgba, int& w, int& h) = 0;
    // Where the following draws go: a render texture or kFrameTarget, w x h pixels.
    virtual void set_target(TextureId target, int w, int h) = 0;
    // Clears the whole target (and, for the frame, its depth).
    virtual void clear(float r, float g, float b, float a) = 0;

    virtual void draw_ops(const OpsPass& pass) = 0;
    virtual void draw_picture(const PicturePass& pass) = 0;
    virtual void draw_shape(const ShapePass& pass) = 0;
    virtual void compose(const ComposePass& pass) = 0;
    virtual void draw_sky(const SkyPass& pass) = 0;
    virtual void draw_layer_quad(const LayerQuadPass& pass) = 0;
    // Copies a premultiplied texture pixel for pixel to x, y (target pixels from the bottom-left,
    // its size), blended over the target (one, one minus source alpha).
    virtual void blit(TextureId texture, int x, int y, int w, int h) = 0;
};

}  // namespace mdsv
