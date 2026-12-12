#pragma once

#include "canvas.hpp"
#include "deck.hpp"
#include "theme.hpp"

#include <array>
#include <string>
#include <string_view>

namespace ts {

struct Theme {
    Style base;
    Style text;
    Style h1;
    Style h2;
    Style h3;
    Style bullet;
    Style code;
    Style code_border;
    Style code_keyword;
    Style code_string;
    Style code_comment;
    Style code_number;
    Style inline_code;
    Style quote;
    Style quote_bar;
    Style accent;
    Style rule;
    Style table_border;
    Style table_header;
    Style footer;
    Style progress_on;
    Style progress_off;
    Style art;
    Style box_border;
    Style box_title;
};

// Theme for a slide, including its foreground/background/accent overrides.
Theme theme_for(const SlideSettings& settings);

// A slide's animated background with every colour resolved (straight RGB, 0..255).
struct Backdrop {
    int effect = 0;            // backdrop_index(); 0 = none
    Color key = kDefaultColor; // cells with this background colour show the backdrop
    std::array<std::array<int, 3>, 3> colors{};  // base, colour 1, colour 2
    double speed = 1.0;
    double scale = 1.0;
    double intensity = 1.0;
};
// Helpers shared with the vector (GPU) layout in rich.cpp.
std::vector<Cell> highlight_code_line(std::u32string_view line, std::string_view lang, const Theme& theme);
std::vector<std::u32string> table_row_cells(std::u32string_view row);
bool table_row_is_separator(std::u32string_view row);

// Resolves a slide's background effect. Returns false if it has none.
bool backdrop_for(const SlideSettings& settings, Backdrop& out);

// A picture drawn at full resolution by GPU viewers over the (blank) cells it occupies.
struct Graphic {
    enum class Kind { Image, Scene };
    Kind kind = Kind::Image;
    const Block* block = nullptr;  // owns the Image / Scene; valid while the deck is alive
    double x = 0.0;                // area in cells; the picture keeps its aspect ratio inside it
    double y = 0.0;
    double w = 0.0;
    double h = 0.0;
    Color ink = kDefaultColor;  // theme text colour (scene shapes without a colour)
    double t = 0.0;             // seconds since the slide appeared (scene animation clock)
};

struct RenderOutput {
    Canvas frame;       // the fully rendered slide
    Canvas background;  // the same slide with only chrome (footer, progress bar)
    bool live = false;  // true if the slide contains time-dependent content
    int chrome_rows = 0;  // rows at the bottom holding the footer / progress bar (0 = none)
    std::vector<Graphic> graphics;  // only with native_graphics
};

// Renders slide `index` at the given size, showing build steps <= `step`.
// `t` is the time in seconds since the slide was entered (drives animated blocks).
// `native_graphics`: leave images and scenes out of the cells (blank space of the same size) and
// list them in RenderOutput::graphics instead, for viewers that draw them at full resolution.
// `pause_since` >= 0: paused that many seconds ago, when the slide's time was `t` (see
// render_rich): animated blocks come back to their start.
RenderOutput render_slide(const Deck& deck, int index, int width, int height, int step, double t,
                          bool native_graphics = false, double pause_since = -1.0, double scene_t = -1.0);

}  // namespace ts
