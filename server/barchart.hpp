#pragma once

#include "scene.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace mds {

// `::: barchart` blocks: bars, stacked when a bar has several values, drawn as a scene with a
// value scale (axis, gridlines and numbers), a label under each bar and a legend.
//
//   ::: barchart step=100
//   series Product A color=#f5b301
//   series Product B color=#2dd4bf
//   Jan 65 16
//   Feb 97 27
//   :::

struct BarSeries {
    std::u32string name;
    bool has_color = false;
    Rgba color;
};

struct Bar {
    std::u32string label;
    std::vector<double> values;  // one per series, bottom first
    bool has_color = false;      // color=: the whole bar in one colour
    Rgba color;
    // Content effects ({flame}LABEL{/}: the whole bar; {flame}VALUE{/}: that part of it), bits as
    // SlideSettings::effects.
    std::uint16_t fx = 0;
    std::vector<std::uint16_t> value_fx;  // one per value
};

inline constexpr double kBarGrowTime = 0.4;  // grow= default (and grow=on)

struct BarChart {
    int width = 250;  // scene units (size=WxH)
    int height = 90;
    bool has_background = false;
    Rgba background;
    double max = 0.0;   // top of the scale; 0 = the tallest bar
    double step = 0.0;  // between the scale's numbers; 0 = chosen from the scale's top
    bool grid = true;
    bool has_grid_color = false;
    Rgba grid_color;
    bool has_label_color = false;  // numbers and bar labels; default: the theme's text colour
    Rgba label_color;
    bool legend = true;
    double grow = kBarGrowTime;  // seconds each bar takes to grow from 0 as the slide appears; 0 = no growing
    double stagger = 0.025;  // seconds between one bar starting to grow and the next
    std::vector<BarSeries> series;
    std::vector<Bar> bars;
};

// Applies one `key=value` of the `::: barchart` header line. Returns false if the key is not a
// bar chart key; sets `valid` to false if the value is bad.
bool apply_barchart_header(std::string_view key, std::string_view value, BarChart& chart, bool& valid);
// Parses one line of the block: `series NAME [color=C]` or `LABEL VALUE... [color=C]`. Problems
// are appended to `problems`; returns false if the line is unusable.
bool parse_barchart_line(std::u32string_view line, BarChart& chart, std::vector<std::string>& problems);
// The chart as scene shapes. Problems (labels the block font can't draw) go to `problems`.
void build_barchart_scene(const BarChart& chart, Scene& scene, std::vector<std::string>& problems);
// The legend as a paragraph's text ("{#f5b301}■{/} Product A   ..."), empty when the
// chart has no named series or the legend is off.
std::u32string barchart_legend(const BarChart& chart);
// The colour series `index` is drawn in: its color=, or one from a built-in palette.
bool barchart_series_color(const BarChart& chart, std::size_t index, Rgba& color);

}  // namespace mds
