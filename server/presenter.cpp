#include "presenter.hpp"

#include "hash.hpp"
#include "pause.hpp"
#include "render.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace ts {

namespace {

constexpr int kMinWidth = 20;
constexpr int kMinHeight = 8;
constexpr int kMaxWidth = 500;
constexpr int kMaxHeight = 250;

constexpr std::u32string_view kHelp[] = {
    U"→ ␣ n l j Enter        next step / slide",
    U"← h k Bksp             previous step / slide",
    U"p                      pause / play: animations back to their start",
    U"PgDn / PgUp            next / previous slide, fully built",
    U"g / Home               first slide",
    U"G / End                last slide",
    U"<number> Enter         go to slide",
    U"o / Tab                overview (GPU viewer):",
    U"                       arrows select, Enter go, Esc back",
    U"r / Ctrl-L             redraw",
    U"?                      toggle this help",
    U"q / Ctrl-C             quit",
};

}  // namespace

Presenter::Presenter(DeckSource& source, bool stage_3d)
    : source_(source), stage_3d_(stage_3d), epoch_(std::chrono::steady_clock::now()) {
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
    }
    dirty_ = true;
}

void Presenter::slide_size(int index, int& width, int& height) const {
    width = width_;
    height = height_;
    if (!stage_3d_ || index < 0 || index >= slide_count()) {
        return;
    }
    const double scale = deck_->slides[static_cast<std::size_t>(index)].settings.font_size;
    if (scale != 1.0) {
        width = std::clamp(static_cast<int>(std::lround(width_ / scale)), 16, kMaxWidth);
        height = std::clamp(static_cast<int>(std::lround(height_ / scale)), 6, kMaxHeight);
    }
}

void Presenter::set_size(int width, int height) {
    width = std::clamp(width, kMinWidth, kMaxWidth);
    height = std::clamp(height, kMinHeight, kMaxHeight);
    if (width == width_ && height == height_) {
        return;
    }
    width_ = width;
    height_ = height;
    repaint_ = true;
    transition_active_ = false;
    transition_end_ = 0.0;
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
    transition_active_ = false;
    transition_end_ = 0.0;
    animation_active_ = false;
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
    const double t = now();
    AnimationKind anim = AnimationKind::None;
    animation_from_name(target.settings.animation, anim);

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
        if (!stage_3d_) {
            kind = flat_transition(kind);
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
        const bool flat = !is_3d_transition(kind);
        int target_w = 0;
        int target_h = 0;
        slide_size(index, target_w, target_h);
        transition_active_ = !stage_3d_ && animate && flat && last_frame_.width() == target_w && last_frame_.height() == target_h;
        transition_end_ = animate ? t + duration : 0.0;
        if (transition_active_) {
            transition_from_ = last_frame_;
            transition_kind_ = kind;
            transition_reverse_ = reverse;
            transition_start_ = t;
            transition_duration_ = duration;
        }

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
        pause_scene_t_ = 0.0;  // ... and its scenes stand still there
        pause_scene_rate_ = 0.0;
        scene_resumed_ = false;
        animation_active_ = !instant && !backward && !interrupting && anim != AnimationKind::None;
        animation_start_ = t + (animate ? duration : 0.0);
        animation_base_step_ = -1;
    } else if (step != step_) {
        animation_active_ = !paused_ && step > step_ && anim != AnimationKind::None;
        animation_start_ = t;
        animation_base_step_ = step_;
        step_ = step;
    }
    auto_on_ = !backward && target.settings.auto_step > 0.0;
    step_shown_at_ = std::max(t, transition_end_);
    dirty_ = true;
}

double Presenter::scene_time(double t) const {
    if (paused_) {
        bool moving = false;
        return paused_glide(pause_scene_t_, t - pause_time_, pause_scene_rate_, moving);
    }
    if (!scene_resumed_) {
        return std::max(0.0, t - slide_start_);
    }
    // Picking up speed evenly over kPauseGlideTime, then at full speed.
    const double x = std::max(0.0, t - resume_time_);
    const double d = kPauseGlideTime;
    return scene_rest_ + (x < d ? x * x / (2.0 * d) : x - 0.5 * d);
}

void Presenter::toggle_pause() {
    const double t = now();
    if (!paused_) {
        pause_scene_t_ = scene_time(t);
        pause_scene_rate_ = scene_resumed_ ? resume_speed(t - resume_time_) : 1.0;
        paused_ = true;
        pause_time_ = t;
        pause_slide_t_ = std::max(0.0, t - slide_start_);
    } else {
        // Frame animations are back at their start, scenes stopped where they are: play on.
        scene_rest_ = scene_time(t);
        scene_resumed_ = true;
        resume_time_ = t;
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

double Presenter::seconds_to_auto_step() const {
    if (!auto_on_ || paused_ || slide_count() == 0) {
        return -1.0;
    }
    const Slide& slide = deck_->slides[static_cast<std::size_t>(index_)];
    if (step_ >= slide.steps || slide.settings.auto_step <= 0.0) {
        return -1.0;
    }
    return std::max(0.0, step_shown_at_ + slide.settings.auto_step - now());
}

void Presenter::next() {
    if (slide_count() == 0) {
        return;
    }
    if (step_ < deck_->slides[static_cast<std::size_t>(index_)].steps) {
        go_to(index_, step_ + 1, false);
    } else if (index_ + 1 < slide_count()) {
        go_to(index_ + 1, 0, false);
    }
}

void Presenter::prev() {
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

bool Presenter::draw_overlays(Canvas& frame) const {
    if (!overlays_visible()) {
        return false;
    }
    const SlideSettings& settings =
        slide_count() > 0 ? deck_->slides[static_cast<std::size_t>(index_)].settings : deck_->defaults;
    const Theme th = theme_for(settings);
    if (!number_.empty()) {
        Style s = th.accent;
        s.attr = static_cast<std::uint8_t>(s.attr | kAttrReverse);
        frame.write(1, frame.height() - 1, utf8_decode(std::format(" go to slide: {}_ ", number_)), s);
    }
    if (help_) {
        int w = 0;
        for (std::u32string_view l : kHelp) {
            w = std::max(w, text_width(l));
        }
        const int bw = w + 4;
        const int bh = static_cast<int>(std::size(kHelp)) + 4;
        const int x = (frame.width() - bw) / 2;
        const int y = (frame.height() - bh) / 2;
        frame.fill_rect(x, y, bw, bh, U' ', th.base);
        frame.draw_box(x, y, bw, bh, th.box_border, BoxStyle::Rounded);
        frame.write(x + 2, y, U" Keys ", th.box_title);
        for (std::size_t i = 0; i < std::size(kHelp); ++i) {
            frame.write(x + 2, y + 2 + static_cast<int>(i), kHelp[i], th.text);
        }
    }
    return true;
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
    const double scene_t = deck_->still ? 0.0 : scene_time(t_now);
    RichOutput out = render_rich(*deck_, index_, view, step_, slide_t, anim, fonts, pause_since, scene_t);
    if (animation_active_ && anim.elapsed >= 0.0 && !out.animating) {
        animation_active_ = false;
    }
    busy_ = (out.live && !deck_->still) || animation_active_;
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

Canvas Presenter::compose() {
    const double t_now = now();
    if (toast_until_ > 0.0 && t_now >= toast_until_) {
        toast_until_ = 0.0;
    }
    bool busy = false;
    Canvas frame;
    if (slide_count() == 0) {
        frame = render_slide(*deck_, 0, width_, height_, 0, 0.0).frame;
        graphics_.clear();
    } else {
        const Slide& slide = deck_->slides[static_cast<std::size_t>(index_)];
        double t = deck_->still ? 0.0 : std::max(0.0, t_now - slide_start_);
        double pause_since = -1.0;
        if (paused_ && !deck_->still) {
            t = pause_slide_t_;
            pause_since = t_now - pause_time_;
        }
        int w = 0;
        int h = 0;
        slide_size(index_, w, h);
        const double scene_t = deck_->still ? 0.0 : scene_time(t_now);
        RenderOutput cur = render_slide(*deck_, index_, w, h, step_, t, stage_3d_, pause_since, scene_t);
        busy = cur.live && !deck_->still;
        frame = std::move(cur.frame);
        graphics_ = std::move(cur.graphics);

        if (animation_active_) {
            AnimationKind kind = AnimationKind::None;
            animation_from_name(slide.settings.animation, kind);
            const Canvas base = animation_base_step_ < 0
                                    ? cur.background
                                    : render_slide(*deck_, index_, w, h, animation_base_step_, t, stage_3d_).frame;
            Canvas animated;
            const bool done = apply_animation(kind, frame, base, t_now - animation_start_,
                                              slide.settings.animation_speed, seed_, animated);
            if (done) {
                animation_active_ = false;
            } else {
                frame = std::move(animated);
                busy = true;
            }
        }
        if (transition_active_) {
            const double p = transition_duration_ > 0.0 ? (t_now - transition_start_) / transition_duration_ : 1.0;
            if (p >= 1.0 || !transition_from_.same_size(frame)) {
                transition_active_ = false;
            } else {
                // In reverse the left slide's own transition runs backwards: from the new slide
                // to the old one, its progress going from 1 down to 0.
                Canvas mixed = transition_reverse_
                                   ? apply_transition(transition_kind_, frame, transition_from_, 1.0 - p, seed_)
                                   : apply_transition(transition_kind_, transition_from_, frame, p, seed_);
                // The footer and progress bar are not part of the slide content: show the target
                // slide's chrome straight away instead of letting it wipe/slide/dissolve along.
                for (int y = frame.height() - cur.chrome_rows; y < frame.height(); ++y) {
                    for (int x = 0; x < frame.width(); ++x) {
                        mixed.at(x, y) = frame.at(x, y);
                    }
                }
                frame = std::move(mixed);
                busy = true;
                graphics_.clear();  // pictures appear once the cells have finished blending
            }
        }
    }
    busy_ = busy;
    dirty_ = false;
    last_frame_ = frame;
    return frame;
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

}  // namespace ts
