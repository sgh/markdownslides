#pragma once

#include "gpu.hpp"
#include "protocol.hpp"
#include "snow.hpp"
#include "stage_math.hpp"
#include "text.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace mdsv {

// A slide layer to draw this frame, at its current pose.
struct LayerInstance {
    std::uint16_t id = 0;
    mds::Pose pose;
};

// The clocks of a set of content effects (a slide's, or a ::: effect section's): time times the
// effect speed, and the phases of ripple, shine and glitch at the rates their properties set.
struct EffectClock {
    double fx_t = 0.0;
    double ripple_t = 0.0;
    double shine_t = 0.0;
    double glitch_t = 0.0;
    double fire_t = 0.0;  // flames: like fx_t, but paused it slows to a stop instead of rewinding
    // Fireworks: like fx_t, but paused it runs on (kFireworksTail) with no rockets launched in
    // [quiet_from, quiet_to) of it, so the ones in the air finish.
    double fireworks_t = 0.0;
    double quiet_from = -1.0;
    double quiet_to = -1.0;
};

// Draws the 3D stage through a GpuDevice (gpu.hpp), whatever its graphics API.
//
// Each layer (slide) is rendered into its own texture in two passes:
//  1. content: the server's display list (rounded rectangles as signed distance fields, glyphs
//     from the text atlas) and its pictures, over transparency;
//  2. composite: the animated background, then the content with the slide's shader effects
//     (glow, shadow, shine, ripple, glitch, hologram, glass, outline), which read the content
//     texture and its mipmaps (a cheap blur) to bend, light or refract it.
// Then every frame: a starfield, the layers as textured quads in 3D (flat transitions blend two
// layer textures on one quad), and the overlay layer in screen space.
class Renderer {
public:
    Renderer() = default;
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;
    ~Renderer();

    // Draws with `gpu` from now on (an initialised device that outlives the renderer's use of it).
    void attach(GpuDevice& gpu);
    // Frees every texture it made; call before the device is released.
    void release();
    // Profiling (--stats): time every layer image the next draw() renders, GPU included.
    void set_profiling(bool on) noexcept { profiling_ = on; }
    // Layer renders of the last draw(), "id: ms" each.
    [[nodiscard]] const std::string& profile() const noexcept { return profile_; }
    // Forgets every layer and bitmap (the server re-sends what it needs after a Reset).
    void clear_layers();
    // The deck was reloaded or the view resized: drop slides >= `spec.slides`, and crossfade
    // visible slides to their new content as it arrives.
    void forget_bitmaps(const std::vector<std::uint32_t>& ids);
    void begin_reload(const mds::proto::ReloadSpec& spec, double now);
    // A font was replaced: cached glyphs may come from the old face.
    void reset_glyphs();
    // `now` starts the list's content animation clock (the list says how far along it already is).
    void set_draw(std::uint16_t id, mds::proto::DrawList list, double now);
    void set_bitmap(std::uint32_t id, int width, int height, const std::vector<std::uint8_t>& rgba);
    void set_graphics(std::uint16_t id, std::vector<mds::proto::GraphicItem> items);
    void set_backdrop(std::uint16_t id, const mds::proto::BackdropSpec& spec);
    // The p key: paused, every animation comes back to its start (common/pause.hpp) and holds;
    // playing again, they all run on from there. `time` is the viewer's clock.
    void set_paused(bool paused, double time);
    // Starts blending layer `from` into layer `to` at time `now` (seconds, the draw clock).
    void start_transition(const mds::proto::TransitionSpec& spec, double now);
    // Fonts changed: every layer is drawn again.
    void invalidate_layers();
    [[nodiscard]] FontStore& fonts() noexcept { return fonts_; }

    // resizing: the window is changing size and the slides are still laid out for the old one;
    // around them goes the framed slide's background colour, not the space behind the slides.
    void draw(const mds::Pose& camera, std::vector<LayerInstance> layers, std::uint16_t hud_id, int fb_w, int fb_h,
              double time, bool resizing = false);
    // True while something on screen moves by itself (the caller must keep drawing).
    [[nodiscard]] bool needs_animation(double time) const;

private:
    struct Layer {
        mds::proto::DrawList list;
        bool has_list = false;
        bool anim_running = false;  // ops with timelines that have not settled yet
        bool pulsing = false;       // the list has pulse groups: redraw while it can be seen
        bool crawling = false;      // the list has a crawl: it moves while it can be seen
        bool scrolling = false;     // the list has marquees: they move while it can be seen
        bool fx_moving = false;     // a ::: effect section of it has effects that move
        std::vector<EffectClock> fx_clocks;  // the list's ::: effect sections
        double crawl_origin = -1.0; // viewer time the crawl started (it restarts when back in view)
        double crawl_t = 0.0;       // the crawl's clock: seconds since it started, times crawl.speed
        float crawl_rate = 1.0f;    // crawl.speed as shown (gliding towards the server's value)
        double anim_origin = 0.0;   // viewer time at which the animation clock reads 0
        double anim_end = 0.0;      // clock time at which every op has settled
        std::vector<mds::proto::GraphicItem> graphics;
        // ::: scene shapes are posed every frame on this clock (scene seconds). It starts over when
        // the server's scene epoch changes (the slide was entered), and runs at scene_speed (0 in
        // a still deck); paused, it glides to a stop like the background.
        double scene_t = 0.0;
        std::uint32_t scene_epoch = 0;
        float scene_speed = 1.0f;
        mds::proto::BackdropSpec backdrop;  // as the server last sent it
        bool backdrop_set = false;         // ... if it has sent one
        // What is drawn: property values glide towards `backdrop` instead of jumping.
        mds::proto::BackdropSpec shown;
        bool shown_valid = false;
        bool easing = false;
        // Animation phases (time x speed, summed frame by frame).
        double bg_t = 0.0;
        double cloud_t = 0.0;  // the stars background's nebulae (stars.clouds)
        EffectClock fx;        // the slide's effects
        // Paused (set_paused): the clocks as the pause found them, and the rates of those that
        // run on to the end of their cycle.
        struct PauseFrom {
            bool valid = false;
            double bg_t = 0.0;
            double cloud_t = 0.0;
            double crawl_t = 0.0;
            double scene_t = 0.0;
            double scene_rate = 0.0;  // the scenes' clock glides to a stop too
            double bg_rate = 0.0;     // the background's clocks glide to a stop
            double cloud_rate = 0.0;
            EffectClock fx;           // the slide's effects, and their rates (cycle_rates)
            EffectClock fx_rates;
            std::vector<EffectClock> sections;
            std::vector<EffectClock> section_rates;
        };
        PauseFrom pause_from;
        bool dirty = true;
        // Reload crossfade: a copy of the old picture, faded out over the new one.
        bool fade_pending = false;  // reloading: snapshot when the new display list arrives
        bool fade_ready = false;    // the new display list arrived; snapshot before drawing it
        double fade_start = -1.0;
        TextureId snap_tex = 0;
        int snap_w = 0;
        int snap_h = 0;
        // The content over transparency, the chrome (footer, progress bar) likewise, and the
        // finished picture. The content is kept while nothing in it moves (content_valid): a moving
        // background or effects only compose it again.
        TextureId content_tex = 0;
        TextureId chrome_tex = 0;
        TextureId color_tex = 0;
        bool content_valid = false;
        bool content_was_moving = false;  // so it is drawn once more as it comes to rest
        // The glow's light (glow.glsl glow_light), at half size, worked out again only when the
        // content or glow.radius changes.
        TextureId glow_tex = 0;
        bool glow_valid = false;
        float glow_radius = 0.0f;
        TextureId section_glow_tex = 0;
        // The snow effect: its flakes, and the content they settle on (only text, pictures and
        // shapes such as chart bars: no lines, panels or table rules), drawn small and read back.
        SnowField snow;
        TextureId snow_mask_tex = 0;
        double snow_time = -1.0;        // when the snow last moved on
        double snow_mask_time = -1e9;   // when its mask was last made
        bool snow_mask_set = false;
        bool snow_mask_stale = false;   // the content changed since
        int snow_mask_w = 0;
        int snow_mask_h = 0;  // the same for a ::: effect section, made as it is drawn
        // A second picture, for ::: effect sections: each is composed from the picture so far
        // into the other one (ping-pong), so its effects see what is behind it.
        TextureId spare_tex = 0;
        // Drawn at this scale (1, 1/2, 1/4 or 1/8): a slide that looks small on screen is drawn
        // at about its size there instead of at full size.
        float res = 1.0f;
        int tex_w = 0;
        int tex_h = 0;
    };
    struct Bitmap {
        TextureId tex = 0;
        int w = 0;
        int h = 0;
    };
    struct Transition {
        mds::proto::TransitionSpec spec;
        double start = 0.0;
    };

    void destroy_layer(Layer& layer);
    void snapshot(Layer& layer);
    [[nodiscard]] bool animated(const Layer& layer) const;
    // Something in the layer's content itself moves (not just its background or effects).
    [[nodiscard]] bool content_moving(const Layer& layer) const;
    // Sets layer.fx_moving from its list and pictures.
    static void update_fx_moving(Layer& layer);
    // The snow effect: moves its flakes on (making its mask first when the content changed), and
    // draws them into the target.
    void update_snow(Layer& layer, double time, std::size_t chrome, double crawl_t, bool content_changed);
    void draw_snow(const Layer& layer);
    // Where ::: effect section `group` (1-based) can draw, in target pixels from the bottom-left
    // corner; false: anywhere (its effects reach all over: fireworks, confetti, a crawl).
    [[nodiscard]] bool section_area(const Layer& layer, std::size_t group, int w, int h, int area[4]) const;
    // The p key (proto::MsgType::Pause): every animation comes back to its start and holds there.
    void take_pause_snapshot(Layer& layer) const;
    void settle_paused(Layer& layer);
    // The clock of pulse beats and marquees (seconds), `time` being the viewer's: paused, it
    // slows down and stops where it is; playing again, it gets up to speed from there.
    [[nodiscard]] double glide_clock(double time) const;
    // How fast (layer widths per second) the content of pass `group` (-1: all ops, 0: those
    // outside ::: effect sections, n: section n) scrolls left, when it is all one marquee; 0
    // otherwise. Flames rise from where the text was when they left it, so they trail behind it.
    [[nodiscard]] float marquee_velocity(const Layer& layer, std::size_t chrome, int group) const;
    // Paused is no ripple and no glitch: their strength fades out when the pause begins and back
    // in when it ends. `params` as sent; the copy to give the shader.
    // 1, easing to 0 over a second when paused (and back on play): what dies out on pause.
    [[nodiscard]] float pause_fade() const;
    // The effect pass a scene's shape is drawn in: its own group, or its picture's (0: the slide's).
    static int shape_group(const mds::proto::GraphicItem& g, const mds::proto::ShapeInstance& s, const Layer& layer);
    [[nodiscard]] mds::EffectParams paused_params(const mds::EffectParams& params) const;
    void ensure_targets(Layer& layer, int w, int h, bool mipmaps);
    // Draws the display list into the bound framebuffer. Returns false if the text atlas filled up.
    // Ops [begin, end) only.
    // `anim_t`: the content animation clock for the ops' timelines.
    // One op of a crawl, stood up in perspective (see mds::proto::DrawList::crawl_speed): every
    // glyph is drawn at its own projected size.
    bool draw_crawl_op(std::vector<float>& v, const mds::proto::DrawOp& op, float alpha, float width, float height,
                       float top, float risen, float k, float far, float horizon);
    // pulse_t: the clock of pulse groups (they beat forever, so any steady clock will do).
    // crawl_t: seconds since the crawl started (negative: not yet; it waits below the edge).
    // Which ops draw_list draws: those of this ::: effect section (0: outside any), or all (-1).
    int draw_group_ = -1;
    // draw_list and draw_graphics draw the snow effect's mask: only what snow settles on.
    bool snow_mask_ = false;
    std::vector<float> snow_vertices_;
    std::vector<std::uint8_t> snow_pixels_;
    std::uint32_t snow_seed_ = 1;
    // The layer being drawn: target pixels per layer pixel (1, or less for a slide that looks small).
    float render_scale_ = 1.0f;
    void ensure_spare(Layer& layer);
    bool draw_list(const mds::proto::DrawList& list, std::size_t begin, std::size_t end, float width, float height,
                   double anim_t, double pulse_t,
                   double crawl_t);
    // Pictures and scenes over the content; in an ::: effect pass (draw_group_ >= 0), only those of
    // that section.
    void draw_graphics(const Layer& layer, float width, float height);
    // True if a ::: scene shape of the layer still moves (at its scene clock's time).
    [[nodiscard]] static bool scenes_moving(const Layer& layer);
    // Clears `target` (w x h) and draws ops [begin, end) of the layer's list into it. If the glyph
    // atlas fills up, starts it over and draws once more; other layers are drawn again later.
    void draw_content(Layer& layer, TextureId target, int w, int h, std::size_t begin, std::size_t end,
                      double time, double crawl_t);
    // One set of content effects in a compose pass.
    void set_effects(ComposePass& pass, const EffectClock& clock, int effects, float intensity,
                     const mds::EffectParams& params) const;
    void render_layer(Layer& layer, double time, bool overlay);
    // Moves a layer's shown properties towards the sent ones and advances its phases by `dt`.
    void advance_effects(Layer& layer, double dt);

    GpuDevice* gpu_ = nullptr;
    FontStore fonts_;
    TextAtlas atlas_;
    std::map<std::uint32_t, Bitmap> bitmaps_;
    double reload_until_ = -1.0;      // a reload's crossfades start before this time
    float reload_fade_ = 0.3f;
    std::map<std::uint16_t, Layer> layers_;
    std::map<std::uint16_t, Transition> transitions_;  // by target layer
    // Slides with the same background (kind, colours and speeds) share its clocks, so changing
    // between them (or seeing them side by side) shows one background running on, not a jump to
    // another moment of it. Keyed by backdrop_clock_key(); an entry no layer uses is dropped.
    struct BackdropClock {
        double bg_t = 0.0;
        double cloud_t = 0.0;
        std::uint64_t frame = 0;  // the frame it was last advanced in
    };
    std::map<std::string, BackdropClock> backdrop_clocks_;
    std::uint64_t frame_ = 0;
    double last_draw_time_ = -1.0;
    bool paused_ = false;
    double pause_time_ = 0.0;     // viewer time the pause began
    double pause_horizon_ = 0.0;  // seconds after that until every clock has arrived
    double resume_time_ = -1e9;   // viewer time the last pause ended
    bool paused_before_ = false;  // glide_clock: a pause has ended (else it reads `time`)
    double glide_at_ = 0.0;       // glide_clock when the pause began ...
    double glide_rate_ = 1.0;     // ... and its speed then (still picking up after a pause)
    double glide_rest_ = 0.0;     // ... and where it stopped, when the pause ended
    bool profiling_ = false;
    std::string profile_;
    void timed_render(std::uint16_t id, Layer& layer, double time, bool overlay);
};

}  // namespace mdsv
