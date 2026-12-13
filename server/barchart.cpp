#include "barchart.hpp"

#include "cells.hpp"
#include "deck.hpp"
#include "font.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace mds {

namespace {

// Series without color= take these, in order.
constexpr Rgba kPalette[] = {
    {0xf5, 0xb3, 0x01, 255}, {0x2d, 0xd4, 0xbf, 255}, {0xf9, 0x73, 0x16, 255}, {0x9c, 0xa3, 0xaf, 255},
    {0xa7, 0x8b, 0xfa, 255}, {0xf4, 0x72, 0xb6, 255}, {0x60, 0xa5, 0xfa, 255}, {0x84, 0xcc, 0x16, 255},
};
constexpr std::size_t kPaletteSize = sizeof(kPalette) / sizeof(kPalette[0]);

constexpr Rgba kGridColor{128, 128, 128, 64};   // see-through grey: shows on dark and light slides
constexpr Rgba kAxisColor{128, 128, 128, 200};
constexpr double kNumberScale = 0.6;  // the scale's numbers: 3 units tall
constexpr double kLabelScale = 1.0;   // the labels under the bars: 5 units tall
constexpr double kBarShare = 0.68;    // of each bar's slot; the rest is the gap
constexpr int kMaxTicks = 50;

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

bool parse_switch(std::string_view value, bool& out) {
    if (value == "on" || value == "yes" || value == "true" || value.empty()) {
        out = true;
    } else if (value == "off" || value == "no" || value == "false" || value == "none") {
        out = false;
    } else {
        return false;
    }
    return true;
}

// A step of 1, 2, 2.5 or 5 times a power of ten that gives the scale up to five numbers
// above zero.
double nice_step(double top) {
    const double rough = top / 5.0;
    const double magnitude = std::pow(10.0, std::floor(std::log10(rough)));
    constexpr double kSteps[] = {1.0, 2.0, 2.5, 5.0, 10.0};
    for (double s : kSteps) {
        if (s * magnitude >= rough * 0.999) {
            return s * magnitude;
        }
    }
    return 10.0 * magnitude;
}

// The digits after the point that multiples of `step` need (0 to 3).
int step_decimals(double step) {
    for (int d = 0; d < 3; ++d) {
        const double scaled = step * std::pow(10.0, d);
        if (std::abs(scaled - std::round(scaled)) < 1e-6 * std::max(1.0, scaled)) {
            return d;
        }
    }
    return 3;
}

int glyph_columns(const std::vector<std::u32string>& glyphs) {
    std::size_t cols = 0;
    for (const std::u32string& row : glyphs) {
        cols = std::max(cols, row.size());
    }
    return static_cast<int>(cols);
}

SceneElement make_line(double x1, double y1, double x2, double y2, double thickness, Rgba color) {
    SceneElement e;
    e.kind = ShapeKind::Line;
    e.x = x1;
    e.y = y1;
    e.x2 = x2;
    e.y2 = y2;
    e.thickness = thickness;
    e.has_color = true;
    e.color = color;
    return e;
}

SceneElement make_text(std::vector<std::u32string> glyphs, double x, double y, double scale, const BarChart& chart) {
    SceneElement e;
    e.kind = ShapeKind::Text;
    e.glyphs = std::move(glyphs);
    e.x = x;
    e.y = y;
    e.scale = scale;
    e.has_color = chart.has_label_color;
    e.color = chart.label_color;
    return e;
}

std::string hex(Rgba c) {
    return std::format("#{:02x}{:02x}{:02x}", c.r, c.g, c.b);
}

}  // namespace

bool apply_barchart_header(std::string_view key, std::string_view value, BarChart& chart, bool& valid) {
    valid = true;
    if (key == "size" || key == "background" || key == "bg") {
        Scene scene;
        scene.width = chart.width;
        scene.height = chart.height;
        apply_scene_header(key, value, scene, valid);
        chart.width = scene.width;
        chart.height = scene.height;
        if (scene.has_background) {
            chart.has_background = true;
            chart.background = scene.background;
        }
    } else if (key == "max") {
        valid = parse_scene_number(value, chart.max) && chart.max > 0.0;
    } else if (key == "step") {
        valid = parse_scene_number(value, chart.step) && chart.step > 0.0;
    } else if (key == "grid") {
        if (!parse_switch(value, chart.grid)) {
            valid = parse_scene_color(value, chart.grid_color);
            chart.has_grid_color = valid;
            chart.grid = true;
        }
    } else if (key == "labels" || key == "text") {
        valid = parse_scene_color(value, chart.label_color);
        chart.has_label_color = valid;
    } else if (key == "grow") {
        bool on = true;
        if (parse_switch(value, on)) {
            chart.grow = on ? kBarGrowTime : 0.0;
        } else {
            valid = parse_scene_number(value, chart.grow) && chart.grow >= 0.0;
        }
    } else if (key == "stagger") {
        valid = parse_scene_number(value, chart.stagger) && chart.stagger >= 0.0;
    } else if (key == "legend") {
        valid = parse_switch(value, chart.legend);
    } else {
        return false;
    }
    return true;
}

namespace {

// {name}TEXT{/} around a bar's label or value, name a content effect: TEXT, and the effect's bit.
std::u32string strip_effect(const std::u32string& token, std::uint16_t& fx, std::vector<std::string>& problems) {
    const std::u32string close = U"{/}";
    const std::size_t end = token.find(U'}');
    if (token.size() < 2 || token.front() != U'{' || end == std::u32string::npos ||
        token.size() < end + 1 + close.size() || token.substr(token.size() - close.size()) != close) {
        return token;
    }
    const std::string name = utf8_encode(std::u32string_view(token).substr(1, end - 1));
    const int index = content_effect_index(name);
    if (index == 0) {
        problems.push_back(std::format("'{}' is not a content effect (as in {{flame}}169{{/}})", name));
    } else {
        fx = static_cast<std::uint16_t>(fx | (1u << (index - 1)));
    }
    return token.substr(end + 1, token.size() - close.size() - end - 1);
}

}  // namespace

bool parse_barchart_line(std::u32string_view line, BarChart& chart, std::vector<std::string>& problems) {
    std::vector<std::u32string> tokens = scene_tokens(line);
    if (tokens.empty()) {
        return false;
    }
    const bool is_series = lower(utf8_encode(tokens.front())) == "series";
    bool has_color = false;
    Rgba color;
    std::u32string name;
    std::vector<double> values;
    std::vector<std::uint16_t> value_fx;
    std::uint16_t bar_fx = 0;
    if (!is_series) {
        tokens.front() = strip_effect(tokens.front(), bar_fx, problems);
    }
    for (std::size_t i = 1; i < tokens.size(); ++i) {
        const std::u32string& t = tokens[i];
        const std::size_t eq = t.find(U'=');
        if (eq != std::u32string::npos) {
            const std::string key = lower(utf8_encode(std::u32string_view(t).substr(0, eq)));
            const std::string value = utf8_encode(std::u32string_view(t).substr(eq + 1));
            if (key != "color" && key != "colour") {
                problems.push_back(std::format("unknown barchart parameter '{}' (expected color=)", key));
            } else if (parse_scene_color(value, color)) {
                has_color = true;
            } else {
                problems.push_back(std::format("invalid value '{}' for '{}'", value, key));
            }
            continue;
        }
        if (is_series) {
            if (!name.empty()) {
                name.push_back(U' ');
            }
            name += t;
            continue;
        }
        std::uint16_t fx = 0;
        const std::u32string number = strip_effect(t, fx, problems);
        double v = 0.0;
        if (!parse_scene_number(utf8_encode(number), v) || v < 0.0) {
            problems.push_back(std::format("'{}' is not a bar value (a number, 0 or more)", utf8_encode(t)));
            continue;
        }
        values.push_back(v);
        value_fx.push_back(fx);
    }
    if (is_series) {
        BarSeries& s = chart.series.emplace_back();
        s.name = name;
        s.has_color = has_color;
        s.color = color;
        return true;
    }
    if (values.empty()) {
        problems.push_back(std::format("bar '{}' has no values (expected LABEL VALUE...)", utf8_encode(tokens.front())));
        return false;
    }
    Bar& b = chart.bars.emplace_back();
    b.label = tokens.front();
    b.values = std::move(values);
    b.value_fx = std::move(value_fx);
    b.fx = bar_fx;
    b.has_color = has_color;
    b.color = color;
    return true;
}

bool barchart_series_color(const BarChart& chart, std::size_t index, Rgba& color) {
    if (index < chart.series.size() && chart.series[index].has_color) {
        color = chart.series[index].color;
        return true;
    }
    std::size_t series = chart.series.size();
    for (const Bar& b : chart.bars) {
        series = std::max(series, b.values.size());
    }
    if (series <= 1) {
        return false;  // one series: the theme's text colour
    }
    color = kPalette[index % kPaletteSize];
    return true;
}

void build_barchart_scene(const BarChart& chart, Scene& scene, std::vector<std::string>& problems) {
    scene.width = chart.width;
    scene.height = chart.height;
    scene.has_background = chart.has_background;
    scene.background = chart.background;
    scene.elements.clear();

    const double width = chart.width;
    const double height = chart.height;
    double tallest = 0.0;
    bool labelled = false;
    for (const Bar& b : chart.bars) {
        double sum = 0.0;
        for (double v : b.values) {
            sum += v;
        }
        tallest = std::max(tallest, sum);
        labelled = labelled || !b.label.empty();
    }
    double top_value = chart.max > 0.0 ? chart.max : tallest;
    if (top_value <= 0.0) {
        top_value = 1.0;
    }
    const double step = chart.step > 0.0 ? chart.step : nice_step(top_value);
    const int decimals = step_decimals(step);

    // Vertical layout: the scale's top number needs half its height above the top.
    const double top = 2.5;
    const double base = height - (labelled ? 4.0 + 5.0 * kLabelScale + 1.0 : 2.5);
    const double per_value = (base - top) / top_value;

    // The scale's numbers decide where the axis goes.
    struct Tick {
        double value = 0.0;
        std::vector<std::u32string> glyphs;
    };
    std::vector<Tick> ticks;
    double widest = 0.0;
    for (int k = 0; k <= kMaxTicks; ++k) {
        const double v = step * k;
        if (v > top_value * (1.0 + 1e-9)) {
            break;
        }
        Tick t;
        t.value = v;
        render_big_text(utf8_decode(std::format("{:.{}f}", v, decimals)), t.glyphs);
        widest = std::max(widest, glyph_columns(t.glyphs) * kNumberScale);
        ticks.push_back(std::move(t));
    }
    const double axis = 1.0 + widest + 1.5;
    const double right = width - 1.0;
    const Rgba grid = chart.has_grid_color ? chart.grid_color : kGridColor;

    if (chart.grid) {
        for (const Tick& t : ticks) {
            if (t.value > 0.0) {
                const double y = base - t.value * per_value;
                scene.elements.push_back(make_line(axis, y, right, y, 0.4, grid));
            }
        }
    }

    const double slot = chart.bars.empty() ? 0.0 : (right - axis) / static_cast<double>(chart.bars.size());
    const double bar_w = slot * kBarShare;
    for (std::size_t i = 0; i < chart.bars.size(); ++i) {
        const Bar& b = chart.bars[i];
        const double x = axis + slot * static_cast<double>(i) + (slot - bar_w) / 2.0;
        double y = base;
        for (std::size_t s = 0; s < b.values.size(); ++s) {
            const double h = std::min(b.values[s] * per_value, y - top);
            if (h <= 0.0) {
                continue;
            }
            SceneElement e;
            e.kind = ShapeKind::Rect;
            e.fx = static_cast<std::uint16_t>(b.fx | (s < b.value_fx.size() ? b.value_fx[s] : 0));
            e.x = x;
            e.y = y - h;
            e.w = bar_w;
            e.h = h;
            if (chart.grow > 0.0) {
                // The whole bar grows up from the axis, its parts with it.
                e.grow = GrowFrom::Up;
                e.has_pivot = true;
                e.pivot = Point{x + bar_w / 2.0, base};
                e.grow_time = chart.grow;
                e.delay = chart.stagger * static_cast<double>(i);
            }
            if (b.has_color) {
                e.has_color = true;
                e.color = b.color;
            } else {
                e.has_color = barchart_series_color(chart, s, e.color);
            }
            scene.elements.push_back(std::move(e));
            y -= h;
        }
    }

    scene.elements.push_back(make_line(axis, top, axis, base, 0.6, kAxisColor));
    scene.elements.push_back(make_line(axis, base, right, base, 0.8, kAxisColor));

    for (Tick& t : ticks) {
        const double w = glyph_columns(t.glyphs) * kNumberScale;
        const double y = base - t.value * per_value - 5.0 * kNumberScale / 2.0;
        scene.elements.push_back(make_text(std::move(t.glyphs), axis - 1.5 - w, y, kNumberScale, chart));
    }
    for (std::size_t i = 0; i < chart.bars.size(); ++i) {
        const Bar& b = chart.bars[i];
        if (b.label.empty()) {
            continue;
        }
        std::vector<std::u32string> glyphs;
        if (!render_big_text(b.label, glyphs)) {
            problems.push_back(std::format("bar label '{}' can't be drawn (letters, digits and common punctuation)",
                                           utf8_encode(b.label)));
            continue;
        }
        const double w = glyph_columns(glyphs) * kLabelScale;
        const double cx = axis + slot * (static_cast<double>(i) + 0.5);
        scene.elements.push_back(make_text(std::move(glyphs), cx - w / 2.0, base + 4.0, kLabelScale, chart));
    }
}

std::u32string barchart_legend(const BarChart& chart) {
    std::u32string out;
    if (!chart.legend) {
        return out;
    }
    for (std::size_t i = 0; i < chart.series.size(); ++i) {
        const BarSeries& s = chart.series[i];
        if (s.name.empty()) {
            continue;
        }
        if (!out.empty()) {
            out += U"   ";
        }
        Rgba color;
        if (barchart_series_color(chart, i, color)) {
            out += utf8_decode(std::format("{{{}}}■{{/}} ", hex(color)));
        } else {
            out += U"■ ";
        }
        out += s.name;
    }
    return out;
}

}  // namespace mds
