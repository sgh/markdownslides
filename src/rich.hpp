#pragma once

#include "deck.hpp"
#include "effects.hpp"
#include "fonts.hpp"
#include "protocol.hpp"
#include "render.hpp"

#include <cstdint>
#include <string_view>
#include <vector>

namespace ts {

// Slide layout for GPU viewers: real fonts, measured in pixels, and vector shapes in place of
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

struct RichOutput {
    proto::DrawList list;
    std::vector<Graphic> graphics;  // pictures, with areas in layer pixels
    bool live = false;              // time-dependent content (marquees, scenes, frame animations)
    bool animating = false;         // the content animation has not finished
};

// Lays out slide `index` showing build steps <= `step`; `t` is the time since the slide appeared.
RichOutput render_rich(const Deck& deck, int index, const RichView& view, int step, double t,
                       const RichAnimation& animation, FontSet& fonts);

// The overlay layer (transparent): the help box and the go-to prompt; either may be empty.
proto::DrawList render_rich_overlay(const SlideSettings& settings, const RichView& view,
                                    const std::vector<std::u32string_view>& help, std::u32string_view prompt,
                                    FontSet& fonts);

}  // namespace ts
