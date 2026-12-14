#pragma once

#include "deck.hpp"
#include "effects.hpp"
#include "fonts.hpp"
#include "protocol.hpp"
#include "slide_style.hpp"

#include <cstdint>
#include <string_view>
#include <vector>

namespace mds {

// Slide layout: real fonts, measured in pixels, and vector shapes in place of
// box-drawing characters. The result is a display list the viewer draws as it is.
struct RichView {
    double width = 1280.0;  // layer size in pixels (the viewer's window)
    double height = 800.0;
    double text_scale = 1.0;  // the viewer's zoom (Ctrl +/-)
};

struct RichAnimation {
    AnimationKind kind = AnimationKind::None;
    double elapsed = 0.0;  // seconds since the animation started (negative: not started yet)
    double speed = 1.0;
    int base_step = -1;  // content up to this build step is already shown and does not animate
    std::uint32_t seed = 0;
    std::uint32_t serial = 0;  // differs for every start of an animation
};

// {count} spans: their numbers count up from 0 as their build step appears.
struct RichCount {
    int from_step = 1 << 30;  // content of this build step and later counts up (it just appeared)
    double elapsed = 0.0;     // seconds since it appeared (negative: not yet in place)
};
inline constexpr double kCountTime = 1.6;  // seconds a count takes

struct RichOutput {
    proto::DrawList list;
    std::vector<Graphic> graphics;  // pictures, with areas in layer pixels
    bool live = false;              // time-dependent content (marquees, scenes, frame animations)
    // Seconds until it looks different by itself (a frame animation's next frame; 0: it changes
    // all the time; -1: never). Laying it out again sooner gives the same picture.
    double next_change = -1.0;
    bool animating = false;         // the content animation has not finished
    double settled = 0.0;           // seconds after its start at which the content animation is done
    bool counting = false;          // a {count} span has not reached its number yet
};

// Lays out slide `index` showing build steps <= `step`; `t` is the time since the slide appeared.
// `pause_since` >= 0: paused that many seconds ago, when the slide's time was `t`; frame
// animations then come back to their start (common/pause.hpp), and `live` says whether anything
// is still on the way. Scenes are not timed here: the viewer runs their clock.
// `count`: where {count} spans are in their count (by default: done, showing their numbers).
RichOutput render_rich(const Deck& deck, int index, const RichView& view, int step, double t,
                       const RichAnimation& animation, FontSet& fonts, double pause_since = -1.0,
                       const RichCount& count = RichCount{});

// Morph: `to` (the new slide) is made to grow out of `from` (the old one) over `duration` seconds
// of its animation clock. Every word of the new slide flies in from a word of the old one: the
// nearest same word if there is one, else one picked at random (`seed`), whose size it starts at;
// with no words on the old slide, from one of its rects, or from anywhere. Rects of the same
// colours glide and stretch from the nearest one; other rects fade in, and what is left of the old
// slide fades out. Chrome (footer, progress) is the new slide's, still.
void morph_lists(proto::DrawList& to, const proto::DrawList& from, double duration, std::uint32_t seed);

// The overlay layer (transparent): the help box and the go-to prompt; either may be empty.
proto::DrawList render_rich_overlay(const SlideSettings& settings, const RichView& view,
                                    const std::vector<std::u32string_view>& help, std::u32string_view prompt,
                                    FontSet& fonts);

}  // namespace mds
