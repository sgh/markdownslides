#pragma once

#include "deck_source.hpp"
#include "effects.hpp"
#include "keys.hpp"
#include "rich.hpp"

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <string>

namespace mds {

// A change of slide, reported to front ends that stage slides in 3D.
struct Navigation {
    int from = 0;
    int to = 0;
    TransitionKind kind = TransitionKind::None;  // random resolved
    bool backward = false;
    // Going back: `kind` and `duration` are the transition into `from` (the slide being left),
    // played backwards; flat transitions run in reverse, 3D ones are mirrored.
    bool reverse = false;
    bool cut = false;  // the viewer interrupted a running transition: jump without animating
    double duration = 0.0;
    // Back to where a running transition came from: it turns round and runs back from where it
    // is, `at` (0..1) of `duration` of the way through already, instead of starting over.
    bool retrace = false;
    double at = 0.0;
};

// One viewer's presentation state: navigation, build steps, transitions, content animations and
// overlays, as display lists. It knows nothing about how they reach the viewer.
class Presenter {
public:
    explicit Presenter(DeckSource& source);

    // Seconds since the presenter was created.
    [[nodiscard]] double now() const;
    // Starts the presentation on the first slide; its animation begins `delay` seconds from now.
    void start(double delay);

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
    [[nodiscard]] int step() const noexcept { return step_; }
    [[nodiscard]] std::uint32_t scene_epoch() const noexcept { return scene_epoch_; }
    // Seconds from the slide's entry (the scene clock's start) until it looks in place: its
    // transition's transition_settle() point.
    [[nodiscard]] double scene_entry_time() const noexcept { return scene_entry_time_; }
    // A key press forward finished what was still coming into view on this slide (its text
    // animation, its scenes' shapes growing in): show it as it ends up.
    [[nodiscard]] bool revealed() const noexcept { return revealed_; }
    // Something on the slide is still coming into view.
    [[nodiscard]] bool revealing() const;

    // True if the next compose_rich() would differ from the last one (navigation, animation, live
    // content).
    [[nodiscard]] bool needs_frame() const {
        return busy_ || dirty_ || toast_until_ > 0.0 || (wake_at_ > 0.0 && now() >= wake_at_);
    }
    // Seconds until the current slide changes by itself and needs laying out again (-1: never,
    // or it is laid out on every frame anyway).
    [[nodiscard]] double seconds_to_wake() const;
    // The current slide as a display list, content animation applied. Transitions are the
    // viewer's (see Navigation).
    RichOutput compose_rich(const RichView& view, FontSet& fonts);
    // The overlay layer (help box, go-to prompt); empty when nothing is shown.
    proto::DrawList overlays_rich(const RichView& view, FontSet& fonts) const;
    // A line shown at the bottom when no prompt is (the overview's selected slide); empty for none.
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
    // Returns true (once) when the viewer asked for a full repaint (r / Ctrl-L, reload).
    bool take_repaint();
    [[nodiscard]] bool quit_requested() const noexcept { return quit_; }
    // The p key: every animation comes back to its start and holds there (common/pause.hpp);
    // slide changes cut, auto-steps wait. The viewer is told, as its clocks are its own.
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
    std::shared_ptr<const Deck> deck_;
    bool paused_ = false;
    double pause_time_ = 0.0;     // when the pause began (or the slide was entered while paused)
    double pause_slide_t_ = 0.0;  // the slide's time then
    // Counts slide entries: the viewer starts the slide's scenes over when it changes (it runs
    // their clock, and slows it to a stop on pause).
    std::uint32_t scene_epoch_ = 0;
    double scene_entry_time_ = 0.0;
    void finish_reveal();
    double scene_start_ = 0.0;  // when the slide was entered (its scenes' clock started)
    double grow_end_ = 0.0;     // when its scenes' last shape has grown in (known once composed)
    bool revealed_ = false;
    // {count} spans: content of this build step and later counts up, from count_start_ on.
    int count_from_step_ = 1 << 30;
    // A morph into the current slide: from slide morph_from_ (as it was, at morph_step_), on the
    // content animation clock from morph_start_ (-1: none).
    int morph_from_ = -1;
public:
    // The slide being morphed from (-1: none), as of the last compose_rich.
    [[nodiscard]] int morph_from() const noexcept { return morph_from_; }

private:
    int morph_step_ = 0;
    double morph_start_ = 0.0;
    double morph_end_ = 0.0;
    double count_start_ = 0.0;
    bool counting_ = false;  // the last composed frame was still counting
    std::uint64_t generation_ = 0;
    std::chrono::steady_clock::time_point epoch_;

    int index_ = 0;
    int step_ = 0;
    double slide_start_ = 0.0;

    double transition_end_ = 0.0;  // end of the current transition
    double transition_start_ = 0.0;  // when it would have started, run from its beginning
    std::uint32_t seed_ = 0;

    bool animation_active_ = false;
    double animation_end_ = 0.0;  // when the running content animation is done (known once composed)
    double animation_start_ = 0.0;
    int animation_base_step_ = -1;  // -1: animate from the empty slide, else from that build step

    // auto-step: the next step is revealed auto_step seconds after the current one started to
    // appear (for the first, once the slide's transition is over), whatever its animation. Going
    // back stops it until the next step forward.
    bool auto_on_ = false;
    double step_shown_at_ = 0.0;  // when the current step started to appear

    bool dirty_ = true;
    bool busy_ = true;
    double wake_at_ = 0.0;  // when the slide's next frame animation frame is due (0: none)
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

}  // namespace mds
