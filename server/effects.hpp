#pragma once

#include "canvas.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace ts {

enum class TransitionKind {
    None,
    WipeLeft,
    WipeRight,
    WipeUp,
    WipeDown,
    SlideLeft,
    SlideRight,
    SlideUp,
    SlideDown,
    Dissolve,
    Fade,
    Blinds,
    Iris,
    Matrix,
    Explode,
    Melt,
    ZoomIn,
    ZoomOut,
    Random,
    // 3D transitions: performed by the GPU client by moving the camera and slide layers through
    // the 3D stage. Terminal viewers get a flat stand-in (see flat_transition).
    Fly,
    Zoom,
    Cube,
    Flip,
    Fall,
};

enum class AnimationKind {
    None,
    Typewriter,
    Lines,
    Scramble,
    Rain,
    SlideIn,
    Glow,
};

bool transition_from_name(std::string_view name, TransitionKind& kind);
bool animation_from_name(std::string_view name, AnimationKind& kind);
bool is_transition_name(std::string_view name);
bool is_animation_name(std::string_view name);
std::string transition_names();
std::string animation_names();

// The visually opposite transition, used when navigating backwards.
TransitionKind mirrored(TransitionKind kind);
TransitionKind random_transition(std::uint32_t seed);
// True for the transitions that move slides through 3D space (fly, zoom, cube, flip, fall).
bool is_3d_transition(TransitionKind kind);
// Transitions that happen to the slide being left (an explosion, a melt): going back runs them
// forwards on the current slide instead of undoing them.
bool is_one_way_transition(TransitionKind kind);
// How long a transition takes when the deck does not say (seconds): some need longer to be seen.
double default_transition_time(TransitionKind kind, double fallback);
// The cell-based transition used instead of a 3D one where there is no 3D stage (terminals).
TransitionKind flat_transition(TransitionKind kind);

// Blends `from` into `to`; progress runs from 0 (all `from`) to 1 (all `to`).
Canvas apply_transition(TransitionKind kind, const Canvas& from, const Canvas& to, double progress,
                        std::uint32_t seed);

// Animates the cells where `content` differs from `base`, `t` seconds into the animation.
// Writes the frame to `out` and returns true once the animation has finished.
bool apply_animation(AnimationKind kind, const Canvas& content, const Canvas& base, double t, double speed,
                     std::uint32_t seed, Canvas& out);

}  // namespace ts
