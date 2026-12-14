#include "presenter.hpp"

#include "hash.hpp"
#include "pause.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace mds {

namespace {

constexpr std::u32string_view kHelp[] = {
    U"→ ␣ n l j Enter        next step / slide",
    U"← h k Bksp             previous step / slide",
    U"p                      pause / play: animations back to their start",
    U"PgDn / PgUp            next / previous slide, fully built",
    U"g / Home               first slide",
    U"G / End                last slide",
    U"<number> Enter         go to slide",
    U"o / Tab                overview:",
    U"                       arrows select, Enter go, Esc back",
    U"r / Ctrl-L             redraw",
    U"?                      toggle this help",
    U"q / Ctrl-C             quit",
};

}  // namespace

Presenter::Presenter(DeckSource& source) : source_(source), epoch_(std::chrono::steady_clock::now()) {
    deck_ = source_.current(generation_);
}

double Presenter::now() const {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - epoch_).count();
}

int Presenter::slide_count() const {
    return static_cast<int>(deck_->slides.size());
}

void Presenter::start(double delay) {
    slide_start_ = now();
    if (slide_count() > 0) {
        AnimationKind anim = AnimationKind::None;
        animation_from_name(deck_->slides.front().settings.animation, anim);
        animation_active_ = anim != AnimationKind::None;
        animation_start_ = slide_start_ + delay;
        auto_on_ = deck_->slides.front().settings.auto_step > 0.0;
        step_shown_at_ = slide_start_ + delay;
        if (deck_->text) {
            step_ = deck_->slides.front().steps;  // --text: every slide shown whole
        }
        count_from_step_ = 0;
        count_start_ = slide_start_ + delay;
    }
    dirty_ = true;
}

bool Presenter::refresh_deck() {
    source_.poll();
    std::uint64_t gen = 0;
    std::shared_ptr<const Deck> deck = source_.current(gen);
    if (gen == generation_) {
        return false;
    }
    deck_ = std::move(deck);
    generation_ = gen;
    index_ = std::clamp(index_, 0, std::max(0, slide_count() - 1));
    step_ = slide_count() > 0 ? std::clamp(step_, 0, deck_->slides[static_cast<std::size_t>(index_)].steps) : 0;
    if (deck_->text && slide_count() > 0) {
        step_ = deck_->slides[static_cast<std::size_t>(index_)].steps;  // --text: every slide shown whole
    }
    transition_end_ = 0.0;
    animation_active_ = false;
    count_from_step_ = 1 << 30;  // a reloaded slide shows its numbers
    // An edited auto-step takes effect at once, counting from now.
    auto_on_ = slide_count() > 0 && deck_->slides[static_cast<std::size_t>(index_)].settings.auto_step > 0.0;
    step_shown_at_ = now();
    // The deck changed underneath the viewer: repaint everything instead of sending a diff, so
    // nothing from the old version can linger on screen.
    repaint_ = true;
    dirty_ = true;
    return true;
}

void Presenter::go_to(int index, int step, bool backward, bool instant) {
    if (slide_count() == 0) {
        return;
    }
    instant = instant || paused_;  // paused, nothing moves: no transitions or text animations
    index = std::clamp(index, 0, slide_count() - 1);
    const Slide& target = deck_->slides[static_cast<std::size_t>(index)];
    step = std::clamp(step, 0, target.steps);
    if (deck_->text) {
        step = target.steps;  // --text: every slide shown whole, its build steps all revealed
    }
    const double t = now();
    AnimationKind anim = AnimationKind::None;
    animation_from_name(target.settings.animation, anim);

    // Back to the slide a running transition is leaving: it turns round, from where it is.
    if (index != index_ && !instant && t < transition_end_ && !navigation_.cut && navigation_.duration > 0.0 &&
        navigation_.to == index_ && navigation_.from == index && navigation_.kind != TransitionKind::Morph) {
        const double D = navigation_.duration;
        const double done = std::clamp((t - transition_start_) / D, 0.0, 1.0);
        navigation_.from = index_;
        navigation_.to = index;
        navigation_.backward = !navigation_.backward;
        navigation_.reverse = !navigation_.reverse;
        navigation_.retrace = true;
        navigation_.at = 1.0 - done;
        if (navigated_) {
            // The move it turns round was never handed on (both keys came at once): it is simply
            // called off, and the front end stays where it was.
            navigation_.retrace = false;
            navigation_.cut = true;
            navigation_.duration = 0.0;
            navigation_.at = 0.0;
        }
        navigated_ = true;
        transition_start_ = t - navigation_.at * D;
        transition_end_ = navigation_.cut ? 0.0 : t + done * D;
        index_ = index;
        step_ = step;
        slide_start_ = t;
        pause_time_ = t;
        pause_slide_t_ = 0.0;
        ++scene_epoch_;
        scene_start_ = t;
        grow_end_ = 0.0;
        revealed_ = false;
        scene_entry_time_ = 0.0;
        animation_active_ = false;  // it is shown as it was: no text animation
        count_from_step_ = 1 << 30;
        auto_on_ = !navigation_.backward && target.settings.auto_step > 0.0;
        step_shown_at_ = transition_end_;
        dirty_ = true;
        return;
    }
    if (index != index_) {
        // Navigating while a transition is still running means the viewer is flipping through
        // quickly: cut straight to the target slide instead of starting another transition.
        const bool interrupting = t < transition_end_;
        // Forward: the target slide's transition. Backward: the one that brought the slide being
        // left onto the screen, undone (played in reverse), so going back retraces going forward.
        const Slide& source = deck_->slides[static_cast<std::size_t>(std::clamp(index_, 0, slide_count() - 1))];
        const SlideSettings& by = backward ? source.settings : target.settings;
        TransitionKind kind = TransitionKind::None;
        transition_from_name(by.transition, kind);
        seed_ = hash32(static_cast<std::uint32_t>(index), static_cast<std::uint32_t>(generation_),
                       static_cast<std::uint32_t>(t * 1000.0));
        if (kind == TransitionKind::Random) {
            kind = random_transition(seed_);
        }
        // An explosion or a melt is not undone: going back does it to the slide being left.
        const bool reverse = backward && !is_3d_transition(kind) && !is_one_way_transition(kind);
        if (backward && !reverse) {
            kind = mirrored(kind);  // camera moves: the same move, the other way
        }
        // Some transitions need time to be seen: unless the deck says otherwise they take longer.
        const double duration =
            by.transition_time_set ? by.transition_time : default_transition_time(kind, by.transition_time);
        const bool animate = !instant && !interrupting && kind != TransitionKind::None && duration > 0.0;
        transition_end_ = animate ? t + duration : 0.0;
        transition_start_ = t;
        navigation_.retrace = false;
        navigation_.at = 0.0;

        // Morph: the new slide's layer draws the change itself; the old one is kept as it is now.
        morph_from_ = animate && kind == TransitionKind::Morph ? index_ : -1;
        morph_step_ = step_;
        morph_start_ = t;
        morph_end_ = t + duration;

        navigation_.from = index_;
        navigation_.to = index;
        navigation_.kind = kind;
        navigation_.backward = backward;
        navigation_.reverse = reverse;
        navigation_.cut = !animate;
        navigation_.duration = animate ? duration : 0.0;
        navigated_ = true;

        index_ = index;
        step_ = step;
        slide_start_ = t;
        pause_time_ = t;  // paused: the new slide is at its start already
        pause_slide_t_ = 0.0;
        ++scene_epoch_;
        scene_start_ = t;
        grow_end_ = 0.0;
        revealed_ = false;
        // The slide's own animations start once it looks in place, before the transition's end.
        const double settle = animate ? duration * transition_settle(kind) : 0.0;
        // Its numbers count up once the transition is over (all of them: it appears whole): while
        // the slide still moves in, the count would be half over before anyone can read it.
        count_from_step_ = backward || instant ? 1 << 30 : 0;
        count_start_ = animate ? t + duration : t;
        scene_entry_time_ = settle;
        animation_active_ = !instant && !backward && !interrupting && anim != AnimationKind::None;
        animation_active_ = animation_active_ && morph_from_ < 0;  // the morph brings it in
        animation_start_ = t + settle;
        animation_base_step_ = -1;
    } else if (step != step_) {
        // The steps that just appeared count up; going back, nothing does.
        count_from_step_ = step > step_ && !instant ? step_ + 1 : 1 << 30;
        count_start_ = t;
        animation_active_ = !paused_ && !instant && step > step_ && anim != AnimationKind::None;
        animation_start_ = t;
        animation_base_step_ = step_;
        step_ = step;
    }
    auto_on_ = !backward && target.settings.auto_step > 0.0;
    step_shown_at_ = std::max(t, transition_end_);
    dirty_ = true;
}

void Presenter::toggle_pause() {
    const double t = now();
    if (!paused_) {
        paused_ = true;
        pause_time_ = t;
        pause_slide_t_ = std::max(0.0, t - slide_start_);
    } else {
        // Frame animations are back at their start: play on.
        paused_ = false;
        slide_start_ = t;
        step_shown_at_ = t;  // a pending auto-step counts from now
    }
    toast_ = paused_ ? U"paused  (p to play)" : U"playing";
    toast_until_ = t + 1.5;
    dirty_ = true;
}

void Presenter::tick() {
    if (seconds_to_auto_step() == 0.0) {
        go_to(index_, step_ + 1, false);
    }
}

double Presenter::seconds_to_wake() const {
    if (wake_at_ <= 0.0 || busy_) {
        return -1.0;
    }
    return std::max(0.0, wake_at_ - now());
}

double Presenter::seconds_to_auto_step() const {
    if (!auto_on_ || paused_ || slide_count() == 0) {
        return -1.0;
    }
    const Slide& slide = deck_->slides[static_cast<std::size_t>(index_)];
    if (step_ >= slide.steps || slide.settings.auto_step <= 0.0) {
        return -1.0;
    }
    // The next step waits for the one being shown to finish appearing, so it is never cut short.
    double at = step_shown_at_ + slide.settings.auto_step;
    if (animation_active_) {
        at = std::max(at, animation_end_);
    }
    return std::max(0.0, at - now());
}

void Presenter::next() {
    if (slide_count() == 0) {
        return;
    }
    if (deck_->text) {
        next_page();  // --text: slide by slide, each one whole, as with PgDn
        return;
    }
    const Slide& slide = deck_->slides[static_cast<std::size_t>(index_)];
    // On an auto-stepping slide, every step that is still to come shows at once, as it ends up (a
    // text animation would only play them one after another): the presenter wants to get on, not
    // to wait for the steps. Likewise anything still coming into view (a typewriter still typing,
    // bars still growing) is finished first, before going on.
    if (auto_on_ && step_ < slide.steps) {
        go_to(index_, slide.steps, false, true);
        finish_reveal();
        return;
    }
    if (revealing()) {
        finish_reveal();
        return;
    }
    if (step_ < slide.steps) {
        go_to(index_, step_ + 1, false);
    } else if (index_ + 1 < slide_count()) {
        go_to(index_ + 1, 0, false);
    }
}

bool Presenter::revealing() const {
    if (deck_->still || paused_) {
        return false;  // nothing comes into view, or it stands still: the key moves on
    }
    const double t = now();
    const bool text = animation_active_ && (animation_end_ <= 0.0 || t < animation_end_);
    const bool shapes = !revealed_ && t < grow_end_;
    return text || shapes || (counting_ && !revealed_);
}

void Presenter::finish_reveal() {
    animation_active_ = false;
    revealed_ = true;
    dirty_ = true;
}

void Presenter::prev() {
    if (slide_count() > 0 && deck_->text) {
        prev_page();  // --text: slide by slide, each one whole, as with PgUp
        return;
    }
    if (step_ > 0) {
        go_to(index_, step_ - 1, true);
    } else if (index_ > 0) {
        go_to(index_ - 1, deck_->slides[static_cast<std::size_t>(index_ - 1)].steps, true);
    }
}

// PgDn / PgUp always land on a fully built slide: every build step already revealed.
void Presenter::next_page() {
    if (slide_count() == 0) {
        return;
    }
    const int target = std::min(index_ + 1, slide_count() - 1);
    go_to(target, deck_->slides[static_cast<std::size_t>(target)].steps, false, true);
}

void Presenter::prev_page() {
    if (slide_count() == 0) {
        return;
    }
    const int target = std::max(index_ - 1, 0);
    go_to(target, deck_->slides[static_cast<std::size_t>(target)].steps, true, true);
}

EffectParams Presenter::effect_params(int index) const {
    const auto found = tuned_.find(index);
    if (found != tuned_.end()) {
        return found->second;
    }
    if (index < 0 || index >= slide_count()) {
        return default_effect_params(0);
    }
    return deck_->slides[static_cast<std::size_t>(index)].settings.fx_params;
}

bool Presenter::take_params_changed(int& index) {
    if (params_changed_ < 0) {
        return false;
    }
    index = params_changed_;
    params_changed_ = -1;
    return true;
}

namespace {

// One multiplicative step of property `def` from `v`, up (`factor`) or down (1 / factor). Zero
// is not a dead end: going up from (about) zero starts at a fifth of the default (or 5 % of the
// range), and going down snaps to zero once the value gets tiny. Below zero, "up" moves towards
// zero.
float multiply_step(float v, float factor, bool up, const EffectParam& def) {
    const float range = def.max - def.min;
    const float tiny = std::max(1e-6f, range * 0.005f);
    const float start = std::max(def.def != 0.0f ? std::abs(def.def) * 0.2f : range * 0.05f, tiny * 2.0f);
    if (std::abs(v) <= tiny) {
        if (up) {
            return start;
        }
        return def.min < 0.0f ? -start : 0.0f;
    }
    const bool grow = (v > 0.0f) == up;  // away from zero
    const float next = grow ? v * factor : v / factor;
    return std::abs(next) <= tiny ? 0.0f : next;
}

}  // namespace

bool Presenter::apply_binding(char32_t c) {
    if (slide_count() == 0) {
        return false;
    }
    const SlideSettings& settings = deck_->slides[static_cast<std::size_t>(index_)].settings;
    const int bidx = settings.backdrop.empty() ? 0 : backdrop_index(settings.backdrop);
    // Bindings are letters: lowercase raises the property, the capital lowers it.
    const bool lower = c >= U'A' && c <= U'Z';
    const char32_t letter = lower ? c - U'A' + U'a' : c;
    // Later bindings (the slide's own) win over earlier ones (the deck header's).
    for (auto it = settings.bindings.rbegin(); it != settings.bindings.rend(); ++it) {
        const KeyBinding& b = *it;
        if (b.key != letter) {
            continue;
        }
        if (b.ref.backdrop && (bidx == 0 || (b.ref.effect != 0 && b.ref.effect != bidx))) {
            continue;  // written for another background
        }
        const int slot = param_slot(b.ref);
        const EffectParam& def = param_def(b.ref, bidx);
        EffectParams params = effect_params(index_);
        float& v = params[static_cast<std::size_t>(slot)];
        switch (b.op) {
            case BindOp::Add: v += lower ? -b.value : b.value; break;
            case BindOp::Multiply: v = multiply_step(v, b.value, !lower, def); break;
        }
        v = std::clamp(v, def.min, def.max);
        tuned_[index_] = params;
        params_changed_ = index_;
        toast_ = utf8_decode(std::format("{}  {:.2f}", param_label(slot, bidx), v));
        toast_until_ = now() + 1.5;
        dirty_ = true;
        return true;
    }
    return false;
}

std::vector<std::u32string> Presenter::binding_help() const {
    std::vector<std::u32string> out;
    if (slide_count() == 0) {
        return out;
    }
    const SlideSettings& settings = deck_->slides[static_cast<std::size_t>(index_)].settings;
    const int bidx = settings.backdrop.empty() ? 0 : backdrop_index(settings.backdrop);
    for (const KeyBinding& b : settings.bindings) {
        if (b.ref.backdrop && (bidx == 0 || (b.ref.effect != 0 && b.ref.effect != bidx))) {
            continue;
        }
        const int slot = param_slot(b.ref);
        const std::string step = b.op == BindOp::Add ? std::format("+{0:g} / -{0:g}", b.value)
                                                      : std::format("×{0:.3g} / ÷{0:.3g}", b.value);
        std::u32string line = {b.key, U' ', U'/', U' ', static_cast<char32_t>(b.key - U'a' + U'A')};
        line.resize(23, U' ');
        line += utf8_decode(std::format("{} {}", param_label(slot, bidx), step));
        out.push_back(std::move(line));
    }
    return out;
}

void Presenter::handle_key(const KeyEvent& ev) {
    if (ev.code == KeyCode::Interrupt) {
        quit_ = true;
        return;
    }
    if (help_) {
        help_ = false;  // any key closes the help overlay
        dirty_ = true;
        return;
    }
    // Keys bound on the slide come first: they may reuse any character.
    if (ev.code == KeyCode::Char && number_.empty() && apply_binding(ev.ch)) {
        return;
    }
    switch (ev.code) {
        case KeyCode::Right:
        case KeyCode::Down: next(); return;
        case KeyCode::PageDown: next_page(); return;
        case KeyCode::Left:
        case KeyCode::Up: prev(); return;
        case KeyCode::PageUp: prev_page(); return;
        case KeyCode::Home: go_to(0, 0, true); return;
        case KeyCode::End:
            if (slide_count() > 0) {
                go_to(slide_count() - 1, deck_->slides.back().steps, false);
            }
            return;
        case KeyCode::Escape:
            number_.clear();
            dirty_ = true;
            return;
        case KeyCode::Enter:
            if (number_.empty()) {
                next();
            } else {
                const int target = std::stoi(number_) - 1;
                number_.clear();
                go_to(target, 0, target < index_);
            }
            dirty_ = true;
            return;
        case KeyCode::Backspace:
            if (number_.empty()) {
                prev();
            } else {
                number_.pop_back();
                dirty_ = true;
            }
            return;
        default: break;
    }
    if (ev.code != KeyCode::Char) {
        return;
    }
    const char32_t c = ev.ch;
    if (c >= U'0' && c <= U'9') {
        if (number_.size() < 4) {
            number_.push_back(static_cast<char>(c));
        }
        dirty_ = true;
        return;
    }
    switch (c) {
        case U' ':
        case U'n':
        case U'l':
        case U'j': next(); break;
        case U'h':
        case U'k': prev(); break;
        case U'p': toggle_pause(); break;
        case U'g': go_to(0, 0, true); break;
        case U'G':
            if (slide_count() > 0) {
                go_to(slide_count() - 1, deck_->slides.back().steps, false);
            }
            break;
        case U'q':
        case U'Q': quit_ = true; break;
        case U'r':
        case U'\x0c':
            repaint_ = true;
            dirty_ = true;
            break;
        case U'?':
            help_ = true;
            dirty_ = true;
            break;
        default: break;
    }
}

RichOutput Presenter::compose_rich(const RichView& view, FontSet& fonts) {
    const double t_now = now();
    if (toast_until_ > 0.0 && t_now >= toast_until_) {
        toast_until_ = 0.0;  // this frame drops the toast from the overlay
    }
    if (slide_count() == 0) {
        busy_ = false;
        dirty_ = false;
        return render_rich(*deck_, 0, view, 0, 0.0, RichAnimation{}, fonts);
    }
    const Slide& slide = deck_->slides[static_cast<std::size_t>(index_)];
    RichAnimation anim;
    if (animation_active_) {
        animation_from_name(slide.settings.animation, anim.kind);
        anim.elapsed = t_now - animation_start_;
        anim.speed = slide.settings.animation_speed;
        anim.base_step = animation_base_step_;
        anim.seed = seed_;
        anim.serial = static_cast<std::uint32_t>(std::llround(animation_start_ * 1000.0)) ^
                      static_cast<std::uint32_t>(animation_base_step_ + 1) * 2654435761u;
    }
    // A still deck is always shown at time 0: scenes and frame animations hold their start.
    // Paused, they go back to it from where the pause found them.
    double slide_t = deck_->still ? 0.0 : std::max(0.0, t_now - slide_start_);
    double pause_since = -1.0;
    if (paused_ && !deck_->still) {
        slide_t = pause_slide_t_;
        pause_since = t_now - pause_time_;
    }
    // {count} spans: done once finished by a key, paused, or in a still deck.
    RichCount count;
    count.from_step = count_from_step_;
    count.elapsed = revealed_ || paused_ || deck_->still ? 1e9 : t_now - count_start_;
    RichOutput out = render_rich(*deck_, index_, view, step_, slide_t, anim, fonts, pause_since, count);
    counting_ = out.counting;
    if (morph_from_ >= 0 && (t_now >= morph_end_ || morph_from_ >= slide_count() || deck_->still)) {
        morph_from_ = -1;  // done: the plain list from now on
    }
    const bool morphing = morph_from_ >= 0;
    if (morphing) {
        const RichOutput old = render_rich(*deck_, morph_from_, view, morph_step_, 0.0, RichAnimation{}, fonts);
        morph_lists(out.list, old.list, morph_end_ - morph_start_,
                    static_cast<std::uint32_t>(std::llround(morph_start_ * 1000.0)));
        out.list.anim_time = static_cast<float>(t_now - morph_start_);
        out.list.anim_serial = static_cast<std::uint32_t>(std::llround(morph_start_ * 1000.0)) ^ 0x6d6f7270u;
    }
    if (animation_active_) {
        animation_end_ = animation_start_ + out.settled;
    }
    // Scenes' shapes growing in: when the last one is done, on the scene clock.
    double grow = -1.0;
    for (const Graphic& g : out.graphics) {
        if (g.kind != Graphic::Kind::Scene || g.block == nullptr || !g.block->scene) {
            continue;
        }
        for (const SceneElement& e : g.block->scene->elements) {
            if (e.grow != GrowFrom::None) {
                grow = std::max(grow, e.delay + e.grow_time);
            }
        }
    }
    grow_end_ = grow < 0.0 ? 0.0 : scene_start_ + scene_entry_time_ + grow;
    if (animation_active_ && anim.elapsed >= 0.0 && !out.animating) {
        animation_active_ = false;
    }
    // Frame animations change a few times a second: the slide is laid out again when the next
    // frame is due, not on every frame in between.
    const bool live = out.live && !deck_->still;
    const bool timed = live && out.next_change > 0.0;
    wake_at_ = timed ? t_now + out.next_change + 0.001 : 0.0;
    busy_ = (live && !timed) || animation_active_ || out.counting || morphing;
    dirty_ = false;
    return out;
}

std::u32string Presenter::slide_label(int index) const {
    std::u32string out = utf8_decode(std::format("{} / {}", index + 1, slide_count()));
    if (index >= 0 && index < slide_count()) {
        const std::u32string title = plain_text(deck_->slides[static_cast<std::size_t>(index)].title);
        if (!title.empty()) {
            out += U"  \u00b7  " + title;
        }
    }
    return out;
}

proto::DrawList Presenter::overlays_rich(const RichView& view, FontSet& fonts) const {
    const SlideSettings& settings =
        slide_count() > 0 ? deck_->slides[static_cast<std::size_t>(index_)].settings : deck_->defaults;
    std::vector<std::u32string_view> help;
    const std::vector<std::u32string> slide_keys = help_ ? binding_help() : std::vector<std::u32string>{};
    if (help_) {
        for (std::u32string_view l : kHelp) {
            help.push_back(l);
        }
        if (!slide_keys.empty()) {
            help.push_back(U"");
            help.push_back(U"on this slide:");
            for (const std::u32string& l : slide_keys) {
                help.push_back(l);
            }
        }
    }
    std::u32string prompt = number_.empty() ? std::u32string{} : utf8_decode(std::format("go to slide {}_", number_));
    if (!number_.empty() && number_.size() <= 6) {
        // Name the slide the number points at, so the jump goes where it is meant to.
        const int target = std::stoi(number_) - 1;
        if (target >= 0 && target < slide_count()) {
            prompt += U"   " + slide_label(target);
        }
    }
    if (prompt.empty() && toast_until_ > now()) {
        prompt = toast_;
    }
    if (prompt.empty()) {
        prompt = caption_;
    }
    return render_rich_overlay(settings, view, help, prompt, fonts);
}

bool Presenter::take_navigation(Navigation& out) {
    if (!navigated_) {
        return false;
    }
    navigated_ = false;
    out = navigation_;
    return true;
}

bool Presenter::take_repaint() {
    const bool r = repaint_;
    repaint_ = false;
    return r;
}

}  // namespace mds
