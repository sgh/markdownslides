#include "effects.hpp"

#include "hash.hpp"

#include <algorithm>

namespace mds {

namespace {

struct NamedTransition {
    std::string_view name;
    TransitionKind kind;
};

constexpr NamedTransition kTransitions[] = {
    {"none", TransitionKind::None},           {"cut", TransitionKind::None},
    {"wipe-left", TransitionKind::WipeLeft},  {"wipe-right", TransitionKind::WipeRight},
    {"wipe-up", TransitionKind::WipeUp},      {"wipe-down", TransitionKind::WipeDown},
    {"slide-left", TransitionKind::SlideLeft}, {"slide-right", TransitionKind::SlideRight},
    {"slide-up", TransitionKind::SlideUp},    {"slide-down", TransitionKind::SlideDown},
    {"dissolve", TransitionKind::Dissolve},   {"fade", TransitionKind::Fade},
    {"blinds", TransitionKind::Blinds},       {"iris", TransitionKind::Iris},
    {"matrix", TransitionKind::Matrix},       {"explode", TransitionKind::Explode},
    {"explosion", TransitionKind::Explode},   {"melt", TransitionKind::Melt},
    {"zoom-in", TransitionKind::ZoomIn},      {"zoom-out", TransitionKind::ZoomOut},
    {"morph", TransitionKind::Morph},         {"random", TransitionKind::Random},
    {"fly", TransitionKind::Fly},             {"zoom", TransitionKind::Zoom},
    {"cube", TransitionKind::Cube},           {"flip", TransitionKind::Flip},
    {"fall", TransitionKind::Fall},           {"spin", TransitionKind::Spin},
};

struct NamedAnimation {
    std::string_view name;
    AnimationKind kind;
};

constexpr NamedAnimation kAnimations[] = {
    {"none", AnimationKind::None},         {"typewriter", AnimationKind::Typewriter},
    {"lines", AnimationKind::Lines},       {"scramble", AnimationKind::Scramble},
    {"rain", AnimationKind::Rain},         {"slide-in", AnimationKind::SlideIn},
    {"glow", AnimationKind::Glow},
};

}  // namespace

bool is_one_way_transition(TransitionKind kind) {
    return kind == TransitionKind::Explode || kind == TransitionKind::Melt;
}

double default_transition_time(TransitionKind kind, double fallback) {
    switch (kind) {
        case TransitionKind::Explode: return 1.3;
        case TransitionKind::Melt: return 1.6;
        case TransitionKind::Zoom: return 2.0;  // out and back in again: a long way to go
        case TransitionKind::Spin: return 1.6;  // a whole turn
        case TransitionKind::Morph: return 1.2;
        default: return fallback;
    }
}

double transition_settle(TransitionKind kind) {
    switch (kind) {
        case TransitionKind::None: return 1.0;
        case TransitionKind::Dissolve:
        case TransitionKind::Fade: return 0.6;  // the new slide is mostly there
        case TransitionKind::Explode:
        case TransitionKind::Melt: return 0.55;  // the old slide is falling apart over the new one
        case TransitionKind::Matrix: return 0.7;
        case TransitionKind::Cube:
        case TransitionKind::Flip: return 0.65;
        case TransitionKind::Morph: return 0.9;  // the turn is eased: it creeps through its last third
        case TransitionKind::Fall: return 0.6;   // the new slide is behind the falling one all along
        case TransitionKind::Fly:
        case TransitionKind::Zoom:
        case TransitionKind::Spin:
        case TransitionKind::ZoomIn:
        case TransitionKind::ZoomOut: return 0.75;
        default: return 0.8;  // wipes, slides, blinds, iris
    }
}

bool transition_from_name(std::string_view name, TransitionKind& kind) {
    for (const NamedTransition& t : kTransitions) {
        if (t.name == name) {
            kind = t.kind;
            return true;
        }
    }
    return false;
}

bool animation_from_name(std::string_view name, AnimationKind& kind) {
    for (const NamedAnimation& a : kAnimations) {
        if (a.name == name) {
            kind = a.kind;
            return true;
        }
    }
    return false;
}

bool is_transition_name(std::string_view name) {
    TransitionKind k = TransitionKind::None;
    return transition_from_name(name, k);
}

bool is_animation_name(std::string_view name) {
    AnimationKind k = AnimationKind::None;
    return animation_from_name(name, k);
}

std::string transition_names() {
    std::string out;
    for (const NamedTransition& t : kTransitions) {
        out += out.empty() ? "" : ", ";
        out += t.name;
    }
    return out;
}

std::string animation_names() {
    std::string out;
    for (const NamedAnimation& a : kAnimations) {
        out += out.empty() ? "" : ", ";
        out += a.name;
    }
    return out;
}

TransitionKind mirrored(TransitionKind kind) {
    switch (kind) {
        case TransitionKind::WipeLeft: return TransitionKind::WipeRight;
        case TransitionKind::WipeRight: return TransitionKind::WipeLeft;
        case TransitionKind::WipeUp: return TransitionKind::WipeDown;
        case TransitionKind::WipeDown: return TransitionKind::WipeUp;
        case TransitionKind::SlideLeft: return TransitionKind::SlideRight;
        case TransitionKind::SlideRight: return TransitionKind::SlideLeft;
        case TransitionKind::SlideUp: return TransitionKind::SlideDown;
        case TransitionKind::SlideDown: return TransitionKind::SlideUp;
        default: return kind;
    }
}

TransitionKind random_transition(std::uint32_t seed) {
    static constexpr TransitionKind kChoices[] = {
        TransitionKind::WipeLeft,  TransitionKind::WipeDown, TransitionKind::SlideLeft, TransitionKind::SlideUp,
        TransitionKind::Dissolve,  TransitionKind::Fade,     TransitionKind::Blinds,    TransitionKind::Iris,
        TransitionKind::Matrix,    TransitionKind::Explode,  TransitionKind::Melt,      TransitionKind::ZoomIn,
        TransitionKind::ZoomOut,
    };
    return kChoices[hash32(seed) % std::size(kChoices)];
}

bool is_3d_transition(TransitionKind kind) {
    switch (kind) {
        case TransitionKind::Fly:
        case TransitionKind::Zoom:
        case TransitionKind::Cube:
        case TransitionKind::Flip:
        case TransitionKind::Fall:
        case TransitionKind::Spin: return true;
        default: return false;
    }
}

}  // namespace mds
