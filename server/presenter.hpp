#pragma once

#include "canvas.hpp"
#include "deck_source.hpp"
#include "effects.hpp"
#include "input.hpp"
#include "render.hpp"
#include "rich.hpp"

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <string>

namespace ts {

// A change of slide, reported to front ends that stage slides in 3D.
struct Navigation {
    int from = 0;
    int to = 0;
    TransitionKind kind = TransitionKind::None;  // random resolved; 3D kinds are not flattened
    bool backward = false;
    // Going back: `kind` and `duration` are the transition into `from` (the slide being left),
    // played backwards; flat transitions run in reverse, 3D ones are mirrored.
    bool reverse = false;
    bool cut = false;  // the viewer interrupted a running transition: jump without animating
    double duration = 0.0;
};

// One viewer's presentation state: navigation, build steps, transitions, content animations and
// overlays. It produces cell canvases and knows nothing about how they reach the viewer.
class Presenter {
public:
    // `stage_3d`: the front end performs 3D transitions itself (GPU viewers). Otherwise every 3D
    // transition is replaced by its flat, cell-based stand-in.
    Presenter(DeckSource& source, bool stage_3d);

    // Seconds since the presenter was created.
    [[nodiscard]] double now() const;
    // Starts the presentation on the first slide; its animation begins `delay` seconds from now.
    void start(double delay);

    void set_size(int width, int height);
    [[nodiscard]] int width() const noexcept { return width_; }
    [[nodiscard]] int height() const noexcept { return height_; }
    // Cell grid slide `index` is laid out on. With a 3D stage, a slide's font-size setting shrinks
    // the grid (the viewer draws it over the same area, so text gets larger); otherwise the
    // viewer's own size.
    void slide_size(int index, int& width, int& height) const;

    void handle_key(const KeyEvent& ev);
    void toggle_pause();
    // `instant`: no transition and no content animation (page jumps).
    void go_to(int index, int step, bool backward, bool instant = false);
    // Picks up a reloaded deck. Returns true if the deck changed.
    bool refresh_deck();
    // Reveals the next build step of an `auto-step` slide once it is due. Call often.
    void tick();
    // Seconds until tick() reveals a step (0 if due now), or -1 if none is pending: the longest a
    // front end may sleep without input.
    [[nodiscard]] double seconds_to_auto_step() const;

    [[nodiscard]] const Deck& deck() const { return *deck_; }
    [[nodiscard]] std::uint64_t generation() const noexcept { return generation_; }
    [[nodiscard]] int slide_count() const;
    [[nodiscard]] int index() const noexcept { return index_; }

    // True if the next compose() would differ from the last one (navigation, animation, live content).
    [[nodiscard]] bool needs_frame() const noexcept { return busy_ || dirty_ || toast_until_ > 0.0; }
    // The current slide's content: animations and flat transitions applied, no overlays.
    Canvas compose();
    // Native graphics of the last compose() (GPU viewers only; empty during flat transitions).
    [[nodiscard]] const std::vector<Graphic>& graphics() const noexcept { return graphics_; }
    // GPU viewers: the current slide as a display list, content animation applied. Flat
    // transitions are left to the viewer (see Navigation).
    RichOutput compose_rich(const RichView& view, FontSet& fonts);
    // GPU viewers: the overlay layer (help box, go-to prompt); empty when nothing is shown.
    proto::DrawList overlays_rich(const RichView& view, FontSet& fonts) const;
    // Draws the go-to prompt and help box. Returns false if there is nothing to draw.
    bool draw_overlays(Canvas& frame) const;
    [[nodiscard]] bool overlays_visible() const {
        return help_ || !number_.empty() || toast_until_ > 0.0 || !caption_.empty();
    }
    // GPU viewers: a line shown at the bottom when no prompt is (the overview's selected slide);
    // empty for none.
    void set_caption(std::u32string text) { caption_ = std::move(text); }
    // "6 / 9  ·  Results": slide `index`'s number and title, for captions and the go-to prompt.
    [[nodiscard]] std::u32string slide_label(int index) const;

    // Effect properties of slide `index`: the deck's values, as changed with the slide's bound keys
    // in this session.
    [[nodiscard]] EffectParams effect_params(int index) const;
    // Returns true (once) after a bound key changed a property of slide `index`.
    bool take_params_changed(int& index);

    // Returns true (once) after a slide change.
    bool take_navigation(Navigation& out);
    // Returns true (once) when the viewer asked for a full repaint (r / Ctrl-L, reload, resize).
    bool take_repaint();
    [[nodiscard]] bool quit_requested() const noexcept { return quit_; }
    // The p key: every animation comes back to its start and holds there (common/pause.hpp);
    // slide changes cut, auto-steps wait. GPU viewers are told, as their clocks are their own.
    [[nodiscard]] bool paused() const noexcept { return paused_; }
    void request_quit() noexcept { quit_ = true; }

private:
    // Applies the current slide's binding for `c`, if it has one.
    bool apply_binding(char32_t c);
    // Help lines for the current slide's bound keys.
    [[nodiscard]] std::vector<std::u32string> binding_help() const;

    void next();
    void prev();
    void next_page();
    void prev_page();

    DeckSource& source_;
    bool stage_3d_;
    std::shared_ptr<const Deck> deck_;
    bool paused_ = false;
    double pause_time_ = 0.0;     // when the pause began (or the slide was entered while paused)
    double pause_slide_t_ = 0.0;  // the slide's time then
    // Scenes slow down to a stop when paused and pick up speed again on play, so after a pause
    // they run on a clock of their own (scene_time) rather than the slide's.
    bool scene_resumed_ = false;    // a pause on this slide has ended
    double scene_rest_ = 0.0;       // where the scenes stopped
    double resume_time_ = 0.0;      // when play began again
    double pause_scene_t_ = 0.0;    // the scenes' time when the pause began ...
    double pause_scene_rate_ = 1.0; // ... and their speed then
    [[nodiscard]] double scene_time(double t) const;
    std::uint64_t generation_ = 0;
    std::chrono::steady_clock::time_point epoch_;

    int width_ = 80;
    int height_ = 24;
    int index_ = 0;
    int step_ = 0;
    double slide_start_ = 0.0;

    bool transition_active_ = false;  // a flat (cell-based) transition is blending
    double transition_end_ = 0.0;     // end of the current transition, flat or 3D
    TransitionKind transition_kind_ = TransitionKind::None;
    bool transition_reverse_ = false;  // playing the left slide's transition backwards
    double transition_start_ = 0.0;
    double transition_duration_ = 0.0;
    std::uint32_t seed_ = 0;
    Canvas transition_from_;

    bool animation_active_ = false;
    double animation_start_ = 0.0;
    int animation_base_step_ = -1;  // -1: animate from the empty slide, else from that build step

    // auto-step: the next step is revealed auto_step seconds after the current one started to
    // appear (for the first, once the slide's transition is over), whatever its animation. Going
    // back stops it until the next step forward.
    bool auto_on_ = false;
    double step_shown_at_ = 0.0;  // when the current step started to appear

    Canvas last_frame_;
    std::vector<Graphic> graphics_;
    bool dirty_ = true;
    bool busy_ = true;
    bool help_ = false;
    bool quit_ = false;
    bool repaint_ = false;
    bool navigated_ = false;
    Navigation navigation_;
    std::string number_;
    std::map<int, EffectParams> tuned_;  // slides whose properties were changed with bound keys
    int params_changed_ = -1;
    std::u32string caption_;
    std::u32string toast_;  // "glow.radius 1.50" after a bound key, until toast_until_
    double toast_until_ = 0.0;
};

}  // namespace ts
