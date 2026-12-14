#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace mds {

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
    Morph,  // drawn by the server: the slides' contents glide from one layout to the other
    Random,
    // 3D transitions: the viewer moves the camera and slide layers through the 3D stage.
    Fly,
    Zoom,
    Cube,
    Flip,
    Fall,
    Spin,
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
// How far into a transition (a fraction of its time) the new slide looks in place: its content
// animation, and its scenes' growing, start then. Eased moves are nearly there well before
// they end, and a slide being revealed is plain to see before it is uncovered completely.
double transition_settle(TransitionKind kind);
}  // namespace mds
