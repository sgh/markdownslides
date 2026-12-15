#include "deck.hpp"

#include "barchart.hpp"

#include "effects.hpp"
#include "parse.hpp"
#include "slide_style.hpp"

#include <algorithm>
#include <charconv>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>

namespace mds {

namespace {

bool is_blank_char(char32_t c) {
    return c == U' ' || c == U'\t' || c == U'\r';
}

bool is_digit32(char32_t c) {
    return c >= U'0' && c <= U'9';
}

bool is_word_char(char32_t c) {
    return is_digit32(c) || (c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z') || c > 0x7F;
}

std::u32string_view trim(std::u32string_view s) {
    while (!s.empty() && is_blank_char(s.front())) {
        s.remove_prefix(1);
    }
    while (!s.empty() && is_blank_char(s.back())) {
        s.remove_suffix(1);
    }
    return s;
}

std::u32string rtrim(std::u32string_view s) {
    while (!s.empty() && is_blank_char(s.back())) {
        s.remove_suffix(1);
    }
    return std::u32string(s);
}

int leading_spaces(std::u32string_view s) {
    int n = 0;
    while (n < static_cast<int>(s.size()) && s[static_cast<std::size_t>(n)] == U' ') {
        ++n;
    }
    return n;
}

std::string ascii_lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

std::string narrow_lower(std::u32string_view s) {
    return ascii_lower(utf8_encode(s));
}

bool parse_bool_value(std::string_view v, bool& out) {
    const std::string l = ascii_lower(v);
    if (l == "true" || l == "yes" || l == "on" || l == "1") {
        out = true;
        return true;
    }
    if (l == "false" || l == "no" || l == "off" || l == "0") {
        out = false;
        return true;
    }
    return false;
}

std::vector<std::u32string> split_lines(std::string_view source) {
    std::vector<std::u32string> lines;
    std::u32string all = utf8_decode(source);
    if (!all.empty() && all.front() == U'﻿') {
        all.erase(0, 1);
    }
    std::u32string cur;
    for (char32_t c : all) {
        if (c == U'\n') {
            lines.push_back(cur);
            cur.clear();
        } else if (c == U'\r') {
            continue;
        } else if (c == U'\t') {
            const std::size_t spaces = 4 - (cur.size() % 4);
            cur.append(spaces, U' ');
        } else if (c < 0x20 || (c >= 0x7F && c < 0xA0)) {
            continue;  // strip control characters
        } else {
            cur.push_back(c);
        }
    }
    if (!cur.empty()) {
        lines.push_back(cur);
    }
    return lines;
}

void dedent(std::vector<std::u32string>& lines) {
    int common = -1;
    for (const std::u32string& l : lines) {
        if (trim(l).empty()) {
            continue;
        }
        const int n = leading_spaces(l);
        common = common < 0 ? n : std::min(common, n);
    }
    if (common <= 0) {
        return;
    }
    for (std::u32string& l : lines) {
        l.erase(0, std::min(l.size(), static_cast<std::size_t>(common)));
    }
}

bool is_separator(std::u32string_view line) {
    const std::u32string_view t = trim(line);
    if (t.size() < 3 || line.front() != U'-') {
        return false;
    }
    for (char32_t c : t) {
        if (c != U'-') {
            return false;
        }
    }
    return true;
}

bool is_rule(std::u32string_view t) {
    if (t.size() < 3) {
        return false;
    }
    const char32_t c = t.front();
    if (c != U'*' && c != U'_' && c != U'=') {
        return false;
    }
    for (char32_t x : t) {
        if (x != c) {
            return false;
        }
    }
    return true;
}

// "key: value" where key is lower-case ASCII. Returns false if the line does not have that shape.
bool split_key_value(std::u32string_view line, std::string& key, std::u32string& value) {
    if (line.empty() || line.front() < U'a' || line.front() > U'z') {
        return false;
    }
    std::size_t i = 0;
    while (i < line.size() &&
           ((line[i] >= U'a' && line[i] <= U'z') || is_digit32(line[i]) || line[i] == U'-' || line[i] == U'_')) {
        ++i;
    }
    if (i >= line.size() || line[i] != U':') {
        return false;
    }
    if (i + 1 < line.size() && line[i + 1] != U' ') {
        return false;
    }
    key = utf8_encode(line.substr(0, i));
    std::replace(key.begin(), key.end(), '_', '-');
    value = std::u32string(trim(line.substr(i + 1)));
    return true;
}

constexpr std::string_view kSlideKeys[] = {
    "transition", "transition-time", "transition-duration", "animation", "animation-speed",
    "align",      "valign",          "footer",              "build",     "theme",
    "title",      "foreground",      "background",          "accent",    "fg",
    "bg",         "position",        "rotation",            "font-size", "text-size",
    "effect",     "effects",         "bind",                "pulse",     "auto-step",
};

// auto-step: true: seconds between build steps.
constexpr double kDefaultAutoStep = 0.3;

bool is_slide_key(std::string_view key) {
    for (std::string_view k : kSlideKeys) {
        if (k == key) {
            return true;
        }
    }
    return false;
}

bool is_deck_key(std::string_view key) {
    return is_slide_key(key) || key == "author" || key == "layout" || key == "font" || key == "code-font";
}

enum class SettingResult { Unknown, Applied, Invalid };

// Sets property `k` of `params` (the background's if `effect` is 0, else that content effect's)
// if `d` is in its range.
bool set_effect_param(EffectParams& params, int effect, const EffectParam* defs, int k, double d) {
    const int count = effect == 0 ? kBackdropParamCount : kParamsPerEffect;
    if (k < 0 || k >= count || defs[k].name.empty() || d < defs[k].min || d > defs[k].max) {
        return false;
    }
    const int slot = effect == 0 ? backdrop_slot(k) : content_effect_slot(effect, k);
    params[static_cast<std::size_t>(slot)] = static_cast<float>(d);
    return true;
}

int effect_param_index(const EffectParam* defs, std::string_view name) {
    for (int k = 0; k < kBackdropParamCount; ++k) {
        if (!defs[k].name.empty() && defs[k].name == name) {
            return k;
        }
    }
    return -1;
}

// "bind: LETTER PROPERTY STEP": STEP is +N or N (added), or *N with N > 1 (multiplied). The
// lowercase letter applies it, the capital undoes it.
bool parse_binding(const std::string& raw, KeyBinding& out) {
    std::vector<std::string_view> words;
    std::string_view rest = raw;
    while (!rest.empty()) {
        const std::size_t sp = rest.find_first_of(" \t");
        if (sp != 0) {
            words.push_back(rest.substr(0, sp));
        }
        if (sp == std::string_view::npos) {
            break;
        }
        rest.remove_prefix(sp + 1);
    }
    if (words.size() != 3 || words[0].size() != 1) {
        return false;
    }
    const char letter = words[0][0];
    if (letter >= 'A' && letter <= 'Z') {
        out.key = static_cast<char32_t>(letter - 'A' + 'a');
    } else if (letter >= 'a' && letter <= 'z') {
        out.key = static_cast<char32_t>(letter);
    } else {
        return false;
    }
    if (!parse_param_ref(ascii_lower(std::string(words[1])), out.ref)) {
        return false;
    }
    std::string_view step = words[2];
    double d = 0.0;
    if (!step.empty() && (step.front() == '*' || step.front() == 'x')) {
        out.op = BindOp::Multiply;
        if (!parse_number(step.substr(1), d) || d <= 1.0) {
            return false;
        }
    } else {
        out.op = BindOp::Add;
        if (!step.empty() && step.front() == '+') {
            step.remove_prefix(1);
        }
        if (!parse_number(step, d) || d <= 0.0) {
            return false;
        }
    }
    out.value = static_cast<float>(d);
    return true;
}

constexpr std::string_view kBackdrops[] = {"gradient", "aurora", "plasma", "waves", "stars",
                                           "bokeh",    "grid",   "clouds"};

constexpr std::string_view kContentEffects[] = {"glow",     "shadow", "shine",   "ripple",     "glitch",
                                                "hologram", "glass",  "outline", "text-color", "fireworks",
                                                "flame",    "confetti", "snow"};

constexpr std::string_view kLayouts[] = {"line", "grid", "circle", "helix", "stack", "scatter"};

// "x,y" or "x,y,z" (spaces allowed); a missing z is 0.
bool parse_vector_value(std::string_view v, std::array<double, 3>& out) {
    std::array<double, 3> r{};
    int n = 0;
    while (!v.empty()) {
        const std::size_t comma = v.find(',');
        std::string_view part = v.substr(0, comma);
        while (!part.empty() && part.front() == ' ') {
            part.remove_prefix(1);
        }
        while (!part.empty() && part.back() == ' ') {
            part.remove_suffix(1);
        }
        if (n >= 3 || !parse_number(part, r[static_cast<std::size_t>(n)])) {
            return false;
        }
        ++n;
        if (comma == std::string_view::npos) {
            break;
        }
        v.remove_prefix(comma + 1);
    }
    if (n < 2) {
        return false;
    }
    out = r;
    return true;
}

// "background: COLOUR", or "background: EFFECT [COLOUR...] [speed=S] [scale=S] [intensity=I]"
SettingResult apply_background(SlideSettings& s, std::string_view value) {
    double d = 0.0;
    std::vector<std::string_view> words;
    std::string_view rest = value;
    while (!rest.empty()) {
        const std::size_t sp = rest.find_first_of(" \t,");
        if (sp != 0) {
            words.push_back(rest.substr(0, sp));
        }
        if (sp == std::string_view::npos) {
            break;
        }
        rest.remove_prefix(sp + 1);
    }
    if (words.empty()) {
        return SettingResult::Invalid;
    }
    if (!is_backdrop_name(words[0])) {
        Color c = kDefaultColor;
        if (words.size() != 1 || (words[0] != "default" && !color_by_name(words[0], c))) {
            return SettingResult::Invalid;
        }
        s.background = c;
        s.backdrop.clear();
        return SettingResult::Applied;
    }
    SlideSettings r = s;
    r.backdrop = std::string(words[0]);
    r.backdrop_colors = {kUnsetColor, kUnsetColor, kUnsetColor};
    const int bidx = backdrop_index(words[0]);
    const EffectParam* defs = backdrop_params(bidx);
    const EffectParams fresh = default_effect_params(bidx);
    for (int k = 0; k < kBackdropParamCount; ++k) {
        r.fx_params[static_cast<std::size_t>(backdrop_slot(k))] = fresh[static_cast<std::size_t>(backdrop_slot(k))];
    }
    std::size_t colours = 0;
    for (std::size_t i = 1; i < words.size(); ++i) {
        const std::string_view w = words[i];
        const std::size_t eq = w.find('=');
        if (eq != std::string_view::npos) {
            // speed=, scale=, intensity=, the background's own property (height= ...), or
            // the same written in full: aurora.height=, background.speed=
            const std::string_view name = w.substr(0, eq);
            if (!parse_number(w.substr(eq + 1), d)) {
                return SettingResult::Invalid;
            }
            int k = -1;
            if (name.find('.') != std::string_view::npos) {
                ParamRef ref;
                if (parse_param_ref(name, ref) && !ref.crawl && ref.backdrop && (ref.effect == 0 || ref.effect == bidx)) {
                    k = ref.k;
                }
            } else {
                k = effect_param_index(defs, name);
            }
            if (!set_effect_param(r.fx_params, 0, defs, k, d)) {
                return SettingResult::Invalid;
            }
            continue;
        }
        Color c = kDefaultColor;
        if (colours >= 3 || !color_by_name(w, c)) {
            return SettingResult::Invalid;
        }
        r.backdrop_colors[colours++] = c;
    }
    if (r.backdrop_colors[0] != kUnsetColor) {
        r.background = r.backdrop_colors[0];
    }
    s = r;
    return SettingResult::Applied;
}

// "effect: NAME [NAME...] [intensity=I] [speed=S] [NAME.PROPERTY=V...]", or "none". text-color
// may be followed by its colour: "effect: glow text-color #ffb000".
SettingResult apply_effects(SlideSettings& s, std::string_view value) {
    double d = 0.0;
    SlideSettings r = s;
    r.effects = 0;
    r.effect_intensity = 1.0;
    r.effect_speed = 1.0;
    const EffectParams fresh = default_effect_params(0);
    for (std::size_t slot = kParamsPerEffect; slot < static_cast<std::size_t>(kContentSlotsEnd); ++slot) {
        r.fx_params[slot] = fresh[slot];
    }
    const int text_color = content_effect_index("text-color");
    bool colour_may_follow = false;  // the previous word was text-color
    std::string_view rest = value;
    while (!rest.empty()) {
        const std::size_t sp = rest.find_first_of(" \t,+");
        const std::string_view w = rest.substr(0, sp);
        rest = sp == std::string_view::npos ? std::string_view{} : rest.substr(sp + 1);
        if (w.empty() || w == "none") {
            continue;
        }
        Color colour = kDefaultColor;
        int rgb[3] = {0, 0, 0};
        if (colour_may_follow && color_by_name(w, colour) && color_to_rgb(colour, rgb[0], rgb[1], rgb[2])) {
            for (int k = 0; k < 3; ++k) {
                r.fx_params[static_cast<std::size_t>(content_effect_slot(text_color, k))] =
                    static_cast<float>(rgb[k]) / 255.0f;
            }
            colour_may_follow = false;
            continue;
        }
        colour_may_follow = false;
        const std::size_t eq = w.find('=');
        if (eq != std::string_view::npos) {
            const std::string_view k = w.substr(0, eq);
            if (!parse_number(w.substr(eq + 1), d)) {
                return SettingResult::Invalid;
            }
            ParamRef ref;
            if (k == "intensity" && d >= 0.0 && d <= 4.0) {
                r.effect_intensity = d;
            } else if (k == "speed" && d >= -20.0 && d <= 20.0) {  // < 0: runs backwards
                r.effect_speed = d;
            } else if (!parse_param_ref(k, ref) || ref.backdrop || ref.crawl ||
                       !set_effect_param(r.fx_params, ref.effect, content_effect_params(ref.effect), ref.k, d)) {
                return SettingResult::Invalid;  // glow.radius=1.5 sets one property
            }
            continue;
        }
        const int idx = content_effect_index(w);
        if (idx == 0) {
            return SettingResult::Invalid;
        }
        r.effects = static_cast<std::uint16_t>(r.effects | (1u << (idx - 1)));
        colour_may_follow = idx == text_color;
    }
    s = r;
    return SettingResult::Applied;
}

constexpr Named<Align> kAligns[] = {
    {"block", Align::Block}, {"center", Align::Center}, {"centre", Align::Center}, {"left", Align::Left}};
constexpr Named<VAlign> kVAligns[] = {
    {"middle", VAlign::Middle}, {"center", VAlign::Middle}, {"centre", VAlign::Middle}, {"top", VAlign::Top}};

SettingResult result(bool ok) {
    return ok ? SettingResult::Applied : SettingResult::Invalid;
}

// "pulse: PERIOD [AMOUNT]"
bool parse_pulse(std::string_view value, SlideSettings& s) {
    const std::size_t sp = value.find(' ');
    double period = 0.0;
    double amount = s.pulse_amount;
    if (!parse_number_in(value.substr(0, sp), 0.1, 30.0, period)) {
        return false;
    }
    if (sp != std::string_view::npos) {
        std::string_view rest = value.substr(sp + 1);
        while (!rest.empty() && rest.front() == ' ') {
            rest.remove_prefix(1);
        }
        if (!parse_number_in(rest, 0.0, 5.0, amount)) {
            return false;
        }
    }
    s.pulse_period = period;
    s.pulse_amount = amount;
    return true;
}

// "auto-step: SECONDS" (0: off), "auto-step: true" (kDefaultAutoStep), or "false". A number is read
// as seconds first: "1" is a second, not "true".
bool parse_auto_step(std::string_view value, double& out) {
    double d = 0.0;
    bool b = false;
    if (parse_number(value, d)) {
        if (d != 0.0 && (d < 0.1 || d > 60.0)) {
            return false;
        }
        out = d;
        return true;
    }
    if (!parse_bool_value(value, b)) {
        return false;
    }
    out = b ? kDefaultAutoStep : 0.0;
    return true;
}

// "font-size: 2", "0.75" or "150%"
bool parse_font_scale(std::string_view v, double& out) {
    double scale = 1.0;
    const bool percent = v.ends_with('%');
    if (percent) {
        v.remove_suffix(1);
    }
    if (!parse_number(v, scale)) {
        return false;
    }
    if (percent) {
        scale /= 100.0;
    }
    if (scale < 0.5 || scale > 4.0) {
        return false;
    }
    out = scale;
    return true;
}

bool parse_color_value(std::string_view value, Color& out) {
    Color c = kDefaultColor;
    if (value != "default" && !color_by_name(value, c)) {
        return false;
    }
    out = c;
    return true;
}

SettingResult apply_setting(SlideSettings& s, const std::string& key, const std::string& raw_value) {
    const std::string value = ascii_lower(raw_value);
    if (key == "transition" || key == "animation") {
        if (!(key == "transition" ? is_transition_name(value) : is_animation_name(value))) {
            return SettingResult::Invalid;
        }
        (key == "transition" ? s.transition : s.animation) = value;
        return SettingResult::Applied;
    }
    if (key == "transition-time" || key == "transition-duration") {
        const bool ok = parse_number_in(value, 0.0, 10.0, s.transition_time);
        s.transition_time_set = s.transition_time_set || ok;
        return result(ok);
    }
    if (key == "animation-speed") {
        return result(parse_number_in(value, kAboveZero, 20.0, s.animation_speed));
    }
    if (key == "pulse") {
        return result(parse_pulse(value, s));
    }
    if (key == "align") {
        return result(lookup(kAligns, value, s.align));
    }
    if (key == "valign") {
        return result(lookup(kVAligns, value, s.valign));
    }
    if (key == "footer" || key == "build") {
        return result(parse_bool_value(value, key == "footer" ? s.footer : s.build));
    }
    if (key == "auto-step") {
        const bool ok = parse_auto_step(value, s.auto_step);
        s.auto_step_set = s.auto_step_set || ok;
        return result(ok);
    }
    if (key == "background" || key == "bg") {
        return apply_background(s, value);
    }
    if (key == "effect" || key == "effects") {
        return apply_effects(s, value);
    }
    if (key == "bind") {
        KeyBinding binding;
        if (!parse_binding(raw_value, binding)) {
            return SettingResult::Invalid;
        }
        s.bindings.push_back(binding);
        return SettingResult::Applied;
    }
    if (key == "foreground" || key == "fg") {
        return result(parse_color_value(value, s.foreground));
    }
    if (key == "accent") {
        return result(parse_color_value(value, s.accent));
    }
    if (key == "font-size" || key == "text-size") {
        return result(parse_font_scale(value, s.font_size));
    }
    if (key == "position") {
        const bool ok = parse_vector_value(value, s.position);
        s.has_position = s.has_position || ok;
        return result(ok);
    }
    if (key == "rotation") {
        return result(parse_vector_value(value, s.rotation));
    }
    if (key == "theme") {
        // Any name: built-in or a theme file, found when the deck is loaded (load_deck_themes).
        if (value.empty()) {
            return SettingResult::Invalid;
        }
        s.theme = value;
        s.theme_loaded = false;
        return SettingResult::Applied;
    }
    return SettingResult::Unknown;
}

struct Section {
    std::vector<std::u32string> lines;
    int first_line = 1;  // 1-based source line of lines[0]
};

// "# Title" -> 1, "## Title" -> 2, ...; 0 for anything else.
int atx_level(std::u32string_view raw) {
    if (leading_spaces(raw) >= 4) {
        return 0;
    }
    const std::u32string_view t = trim(raw);
    std::size_t level = 0;
    while (level < t.size() && t[level] == U'#') {
        ++level;
    }
    if (level == 0 || level > 6 || level >= t.size() || t[level] != U' ') {
        return 0;
    }
    return static_cast<int>(level);
}

// Code fences: ``` always, ~~~ in plain Markdown (in decks ~~~ separates animation frames).
// `fence` is the open fence's character, 0 outside one; returns true if `t` opened or closed it.
bool track_fence(std::u32string_view t, bool plain, char32_t& fence) {
    if (fence == 0) {
        if (t.starts_with(U"```")) {
            fence = U'`';
            return true;
        }
        if (plain && t.starts_with(U"~~~")) {
            fence = U'~';
            return true;
        }
        return false;
    }
    if ((fence == U'`' && t.starts_with(U"```")) || (fence == U'~' && t.starts_with(U"~~~"))) {
        fence = 0;
        return true;
    }
    return false;
}

// "::: vfill [weight]": a one-line block (no closing ":::").
bool is_fill_line(std::u32string_view t) {
    if (!t.starts_with(U":::")) {
        return false;
    }
    const std::u32string_view header = trim(t.substr(3));
    const std::string kind = narrow_lower(header.substr(0, header.find(U' ')));
    return kind == "vfill";
}

// Split on "---" lines, ignoring separators inside ``` fences and ::: blocks. In plain Markdown
// (`plain`) every "#" and "##" heading starts a slide too.
std::vector<Section> split_sections(const std::vector<std::u32string>& lines, bool plain) {
    std::vector<Section> out(1);
    char32_t fence = 0;
    bool in_block = false;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const std::u32string_view t = trim(lines[i]);
        const bool fence_line = !in_block && track_fence(t, plain, fence);
        if (!fence_line && fence == 0 && t.starts_with(U":::") && !is_fill_line(t)) {
            if (in_block) {
                in_block = t != U":::";
            } else {
                in_block = t.size() > 3;
            }
        }
        const bool in_code = fence != 0 || fence_line;
        if (!in_code && !in_block && is_separator(lines[i])) {
            out.emplace_back();
            out.back().first_line = static_cast<int>(i) + 2;
            continue;
        }
        if (plain && !in_code && !in_block) {
            const int level = atx_level(lines[i]);
            bool has_content = false;
            for (const std::u32string& l : out.back().lines) {
                has_content = has_content || !trim(l).empty();
            }
            if (level >= 1 && level <= 2 && has_content) {
                out.emplace_back();
            }
        }
        if (out.back().lines.empty()) {
            out.back().first_line = static_cast<int>(i) + 1;
        }
        out.back().lines.push_back(lines[i]);
    }
    return out;
}

bool section_is_blank(const Section& s) {
    for (const std::u32string& l : s.lines) {
        const std::u32string_view t = trim(l);
        if (!t.empty() && !t.starts_with(U"//")) {
            return false;
        }
    }
    return true;
}

bool is_deck_header(const Section& s);

// A file with no slideshow syntax: no deck header, no slide settings, no ::: blocks. Such a file
// is read as plain Markdown (see setext_headings and split_sections).
bool is_plain_markdown(const std::vector<std::u32string>& lines) {
    const std::vector<Section> sections = split_sections(lines, false);
    if (!sections.empty() && is_deck_header(sections.front())) {
        return false;
    }
    for (const Section& sec : sections) {
        for (const std::u32string& l : sec.lines) {
            if (trim(l).empty()) {
                continue;
            }
            std::string key;
            std::u32string value;
            if (split_key_value(l, key, value) && is_slide_key(key)) {
                return false;
            }
            break;
        }
    }
    char32_t fence = 0;
    for (const std::u32string& l : lines) {
        const std::u32string_view t = trim(l);
        if (!track_fence(t, true, fence) && fence == 0 && t.starts_with(U":::")) {
            return false;
        }
    }
    return true;
}

// A line that can be part of a Markdown paragraph (and so of a setext heading).
bool is_paragraph_line(std::u32string_view raw) {
    const std::u32string_view t = trim(raw);
    if (t.empty() || leading_spaces(raw) >= 4 || is_rule(t) || is_separator(raw)) {
        return false;
    }
    const char32_t c = t.front();
    if (c == U'#' || c == U'>' || c == U'|' || t.starts_with(U"```") || t.starts_with(U"~~~") ||
        t.starts_with(U"![")) {
        return false;
    }
    if (t.size() >= 2 && (c == U'-' || c == U'*' || c == U'+') && t[1] == U' ') {
        return false;
    }
    std::size_t d = 0;
    while (d < t.size() && is_digit32(t[d])) {
        ++d;
    }
    return !(d > 0 && d + 1 < t.size() && (t[d] == U'.' || t[d] == U')') && t[d + 1] == U' ');
}

// Plain Markdown: a paragraph underlined with === or --- is a heading (level 1 or 2). It becomes
// "# text" on the paragraph's first line, the rest blank, so line numbers stay the same.
void setext_headings(std::vector<std::u32string>& lines) {
    char32_t fence = 0;
    for (std::size_t i = 1; i < lines.size(); ++i) {
        const std::u32string_view t = trim(lines[i]);
        if (track_fence(t, true, fence) || fence != 0) {
            continue;
        }
        if (leading_spaces(lines[i]) >= 4 || t.empty() || (t.front() != U'=' && t.front() != U'-')) {
            continue;
        }
        bool same = true;
        for (char32_t c : t) {
            same = same && c == t.front();
        }
        if (!same || !is_paragraph_line(lines[i - 1])) {
            continue;
        }
        std::size_t start = i - 1;
        while (start > 0 && is_paragraph_line(lines[start - 1])) {
            --start;
        }
        std::u32string text = t.front() == U'=' ? U"# " : U"## ";
        for (std::size_t k = start; k < i; ++k) {
            text += k > start ? U" " : U"";
            text += trim(lines[k]);
            lines[k].clear();
        }
        lines[start] = text;
        lines[i].clear();
    }
}

bool is_deck_header(const Section& s) {
    bool any = false;
    for (const std::u32string& l : s.lines) {
        const std::u32string_view t = trim(l);
        if (t.empty() || t.starts_with(U"//")) {
            continue;
        }
        std::string key;
        std::u32string value;
        if (!split_key_value(l, key, value) || !is_deck_key(key)) {
            return false;
        }
        any = true;
    }
    return any;
}

class BodyParser {
public:
    // `plain`: the file is plain Markdown (is_plain_markdown): ~~~ fences and indented code.
    BodyParser(Slide& slide, std::vector<std::string>& warnings, int line_base, bool plain)
        : slide_(slide), warnings_(warnings), line_base_(line_base), plain_(plain) {}

    void parse(const std::vector<std::u32string>& lines, std::size_t start);

private:
    enum class Ctx { None, Paragraph, List, Quote, Table };

    void flush_paragraph();
    Block& add(BlockKind kind);
    void warn(std::size_t line_index, std::string_view message);
    // A new effect section with the effects of `value` (as the effect: setting); its number (1-based)
    // in `number`. False, and 0, if `value` is not valid or the slide has 255 already.
    bool add_effect_section(const std::string& value, int& number, std::size_t line_index);
    bool try_list_item(std::u32string_view raw);
    std::size_t parse_fenced(const std::vector<std::u32string>& lines, std::size_t start);
    void apply_param(Block& block, std::string_view kind, std::u32string_view token, std::size_t line_index);
    void apply_params(Block& block, std::string_view kind, std::u32string_view rest, std::size_t line_index);
    bool close_section();
    bool try_image(std::u32string_view t, std::size_t line_index);
    void parse_scene(const std::vector<std::u32string>& lines, std::size_t start, std::size_t end,
                     std::u32string_view header);
    void parse_barchart(const std::vector<std::u32string>& lines, std::size_t start, std::size_t end,
                        std::u32string_view header);
    void apply_image_attr(Block& block, std::u32string_view token, std::size_t line_index);

    Slide& slide_;
    std::vector<std::string>& warnings_;
    int line_base_;
    bool plain_;
    std::vector<int> list_indents_;  // indents of the open list levels, outermost first
    std::u32string paragraph_;
    Ctx ctx_ = Ctx::None;
    int step_ = 0;
    int pulse_ = 0;         // the open ::: pulse section, 0 = none
    int pulse_count_ = 0;   // sections opened so far
    std::size_t pulse_line_ = 0;
    bool crawl_ = false;           // inside the ::: crawl section
    bool crawled_ = false;         // the slide has had one
    std::size_t crawl_line_ = 0;
    std::vector<char> sections_;   // open sections, innermost last: 'p' pulse, 'c' crawl, 'f' effect
    std::vector<int> fx_stack_;    // open ::: effect sections (their numbers), innermost last
    std::size_t fx_line_ = 0;
    int body_fx_ = 0;  // the effect section of content outside ::: effect (body effect: lines)
};

// A bare ::: closes the innermost open ::: pulse or ::: crawl section (false: none is open).
bool BodyParser::close_section() {
    if (sections_.empty()) {
        return false;
    }
    if (sections_.back() == 'p') {
        pulse_ = 0;
    } else if (sections_.back() == 'f') {
        fx_stack_.pop_back();
    } else {
        crawl_ = false;
    }
    sections_.pop_back();
    return true;
}

void BodyParser::apply_params(Block& block, std::string_view kind, std::u32string_view rest, std::size_t line_index) {
    std::size_t pos = 0;
    while (pos < rest.size()) {
        std::size_t end = rest.find(U' ', pos);
        if (end == std::u32string_view::npos) {
            end = rest.size();
        }
        if (end > pos) {
            apply_param(block, kind, rest.substr(pos, end - pos), line_index);
        }
        pos = end + 1;
    }
}

bool BodyParser::add_effect_section(const std::string& value, int& number, std::size_t line_index) {
    SlideSettings probe = slide_.settings;
    const bool ok = slide_.effect_sections.size() < 255 &&
                    apply_setting(probe, "effect", value) == SettingResult::Applied;
    if (ok) {
        EffectSection sec;
        sec.effects = probe.effects;
        sec.intensity = probe.effect_intensity;
        sec.speed = probe.effect_speed;
        sec.params = probe.fx_params;
        // Inside another ::: effect section: its effects too (with their properties), so a
        // ::: effect flame around a ::: effect glow burns and glows.
        const int outer = fx_stack_.empty() ? 0 : fx_stack_.back();
        if (outer > 0) {
            const EffectSection& o = slide_.effect_sections[static_cast<std::size_t>(outer - 1)];
            for (int e = 1; e <= kContentEffectCount; ++e) {
                const std::uint16_t bit = static_cast<std::uint16_t>(1u << (e - 1));
                if ((o.effects & bit) == 0 || (sec.effects & bit) != 0) {
                    continue;
                }
                sec.effects = static_cast<std::uint16_t>(sec.effects | bit);
                for (int k = 0; k < kParamsPerEffect; ++k) {
                    const std::size_t slot = static_cast<std::size_t>(content_effect_slot(e, k));
                    sec.params[slot] = o.params[slot];
                }
            }
        }
        const std::uint16_t snow = static_cast<std::uint16_t>(1u << (content_effect_index("snow") - 1));
        if ((probe.effects & snow) != 0) {
            warn(line_index, "snow falls over the whole slide: use it as the slide's effect, not in a section");
        }
        slide_.effect_sections.push_back(sec);
    }
    number = ok ? static_cast<int>(slide_.effect_sections.size()) : 0;  // 0: the slide's own effects
    return ok;
}

void BodyParser::warn(std::size_t line_index, std::string_view message) {
    warnings_.push_back(std::format("line {}: {}", line_base_ + static_cast<int>(line_index), message));
}

Block& BodyParser::add(BlockKind kind) {
    if (kind != BlockKind::Bullet && kind != BlockKind::Numbered) {
        list_indents_.clear();
    }
    Block& b = slide_.blocks.emplace_back();
    b.kind = kind;
    b.step = step_;
    b.pulse = pulse_;
    b.crawl = crawl_;
    b.fx = fx_stack_.empty() ? body_fx_ : fx_stack_.back();
    return b;
}

void BodyParser::flush_paragraph() {
    while (!paragraph_.empty() && paragraph_.back() == U'\n') {
        paragraph_.pop_back();
    }
    if (!paragraph_.empty()) {
        add(BlockKind::Paragraph).text = paragraph_;
    }
    paragraph_.clear();
}

bool BodyParser::try_list_item(std::u32string_view raw) {
    const int indent = leading_spaces(raw);
    const std::u32string_view t = trim(raw);
    const bool bullet = t.size() >= 2 && (t[0] == U'-' || t[0] == U'*' || t[0] == U'+') && t[1] == U' ';
    int number = 0;
    std::size_t text_start = 2;
    if (!bullet) {
        std::size_t d = 0;
        while (d < t.size() && is_digit32(t[d])) {
            number = number * 10 + static_cast<int>(t[d] - U'0');
            ++d;
        }
        if (d == 0 || d > 4 || d + 1 >= t.size() || (t[d] != U'.' && t[d] != U')') || t[d + 1] != U' ') {
            return false;
        }
        text_start = d + 2;
    }
    flush_paragraph();
    // Nesting by indent relative to the items above, so two or four spaces both mean one level.
    while (!list_indents_.empty() && list_indents_.back() > indent) {
        list_indents_.pop_back();
    }
    if (list_indents_.empty() || list_indents_.back() < indent) {
        list_indents_.push_back(indent);
    }
    const int level = static_cast<int>(list_indents_.size()) - 1;
    if (slide_.settings.build && level == 0) {
        ++step_;
    }
    Block& b = add(bullet ? BlockKind::Bullet : BlockKind::Numbered);
    b.level = level;
    b.number = number;
    b.text = std::u32string(trim(t.substr(text_start)));
    ctx_ = Ctx::List;
    return true;
}

void BodyParser::apply_param(Block& block, std::string_view kind, std::u32string_view token, std::size_t line_index) {
    const std::size_t eq = token.find(U'=');
    if (eq == std::u32string_view::npos) {
        warn(line_index, std::format("ignoring '{}' in ::: {} header (expected key=value)", utf8_encode(token), kind));
        return;
    }
    const std::string key = narrow_lower(token.substr(0, eq));
    const std::string value = narrow_lower(token.substr(eq + 1));
    bool ok = true;
    if (key == "color" || key == "colour") {
        ok = color_by_name(value, block.color);
    } else if (key == "fps") {
        ok = parse_number_in(value, kAboveZero, 60.0, block.fps);
    } else if (key == "speed") {
        ok = parse_number_in(value, kAboveZero, 500.0, block.speed);
    } else if (key == "loop") {
        ok = parse_bool_value(value, block.loop);
    } else if (key == "size" && block.kind == BlockKind::Marquee) {
        ok = parse_number_in(value, 0.2, 4.0, block.size);
    } else if (key == "tilt" && block.kind == BlockKind::Crawl) {
        ok = parse_number_in(value, 10.0, 80.0, block.tilt);
    } else {
        warn(line_index, std::format("unknown parameter '{}' for ::: {}", key, kind));
        return;
    }
    if (!ok) {
        warn(line_index, std::format("invalid value '{}' for '{}'", value, key));
    }
}

bool parse_dimension(std::string_view text, Dimension& d) {
    bool percent = false;
    if (!text.empty() && text.back() == '%') {
        percent = true;
        text.remove_suffix(1);
    }
    int v = 0;
    if (!parse_number_in(text, 1, percent ? 100 : 1000, v)) {
        return false;
    }
    d.value = v;
    d.percent = percent;
    return true;
}

void BodyParser::apply_image_attr(Block& block, std::u32string_view token, std::size_t line_index) {
    const std::size_t eq = token.find(U'=');
    const std::string key = narrow_lower(token.substr(0, eq));
    const std::string value = eq == std::u32string_view::npos ? std::string{} : narrow_lower(token.substr(eq + 1));
    bool ok = false;
    if (key == "width" || key == "w") {
        ok = parse_dimension(value, block.width);
    } else if (key == "height" || key == "h") {
        ok = parse_dimension(value, block.height);
    } else {
        warn(line_index, std::format("unknown image attribute '{}' (expected width= or height=)", utf8_encode(token)));
        return;
    }
    if (!ok) {
        warn(line_index, std::format("invalid value '{}' for '{}' (use characters/lines like 40, or a percentage like 60%)",
                                     value, key));
    }
}

// A line of the form  ![caption](path)  optionally followed by  {width=60% height=12}.
bool BodyParser::try_image(std::u32string_view t, std::size_t line_index) {
    if (!t.starts_with(U"![")) {
        return false;
    }
    const std::size_t close = t.find(U"](");
    if (close == std::u32string_view::npos) {
        return false;
    }
    const std::size_t paren = t.find(U')', close + 2);
    if (paren == std::u32string_view::npos) {
        return false;
    }
    const std::u32string_view rest = trim(t.substr(paren + 1));
    if (!rest.empty() && (rest.front() != U'{' || rest.back() != U'}')) {
        return false;  // something else follows: treat the line as ordinary text
    }
    const std::u32string_view path = trim(t.substr(close + 2, paren - close - 2));
    flush_paragraph();
    Block& b = add(BlockKind::Image);
    b.text = std::u32string(trim(t.substr(2, close - 2)));
    b.src = utf8_encode(path);
    b.source_line = line_base_ + static_cast<int>(line_index);
    if (path.empty()) {
        warn(line_index, "image without a path");
    }
    if (!rest.empty()) {
        const std::u32string_view attrs = rest.substr(1, rest.size() - 2);
        std::size_t pos = 0;
        while (pos < attrs.size()) {
            std::size_t end = attrs.find_first_of(U" ,", pos);
            if (end == std::u32string_view::npos) {
                end = attrs.size();
            }
            if (end > pos) {
                apply_image_attr(b, attrs.substr(pos, end - pos), line_index);
            }
            pos = end + 1;
        }
    }
    ctx_ = Ctx::None;
    return true;
}

void BodyParser::parse_scene(const std::vector<std::u32string>& lines, std::size_t start, std::size_t end,
                             std::u32string_view header) {
    Block& b = add(BlockKind::Scene);
    b.source_line = line_base_ + static_cast<int>(start);
    b.scene = std::make_shared<Scene>();
    Scene& scene = *b.scene;

    std::size_t pos = 0;
    while (pos < header.size()) {
        std::size_t stop = header.find(U' ', pos);
        if (stop == std::u32string_view::npos) {
            stop = header.size();
        }
        const std::u32string_view token = header.substr(pos, stop - pos);
        pos = stop + 1;
        if (token.empty()) {
            continue;
        }
        const std::size_t eq = token.find(U'=');
        const std::string key = narrow_lower(token.substr(0, eq));
        const std::string value = eq == std::u32string_view::npos ? std::string{} : narrow_lower(token.substr(eq + 1));
        bool valid = true;
        if ((key == "width" || key == "w") && value == "full") {
            b.full_width = true;  // edge to edge
        } else if (key == "width" || key == "w") {
            valid = parse_dimension(value, b.width);
        } else if (key == "height" || key == "h") {
            valid = parse_dimension(value, b.height);
        } else if (!apply_scene_header(key, value, scene, valid)) {
            warn(start, std::format("unknown parameter '{}' for ::: scene (expected size=, background=, width=, height=)", key));
            continue;
        }
        if (!valid) {
            warn(start, std::format("invalid value '{}' for '{}'", value, key));
        }
    }

    for (std::size_t i = start + 1; i < end && i < lines.size(); ++i) {
        const std::u32string_view t = trim(lines[i]);
        if (t.empty() || t.front() == U'#' || t.starts_with(U"//")) {
            continue;
        }
        SceneElement element;
        std::vector<std::string> problems;
        const bool ok = parse_scene_element(t, element, problems);
        for (const std::string& problem : problems) {
            warn(i, problem);
        }
        if (ok) {
            element.source_line = line_base_ + static_cast<int>(i);
            scene.elements.push_back(std::move(element));
        }
    }
}

void BodyParser::parse_barchart(const std::vector<std::u32string>& lines, std::size_t start, std::size_t end,
                                std::u32string_view header) {
    Block& b = add(BlockKind::Scene);
    b.source_line = line_base_ + static_cast<int>(start);
    b.scene = std::make_shared<Scene>();
    BarChart chart;

    for (const std::u32string& token : scene_tokens(header)) {
        const std::size_t eq = token.find(U'=');
        const std::string key = narrow_lower(std::u32string_view(token).substr(0, eq));
        const std::string value =
            eq == std::u32string::npos ? std::string{} : narrow_lower(std::u32string_view(token).substr(eq + 1));
        bool valid = true;
        if ((key == "width" || key == "w") && value == "full") {
            b.full_width = true;
        } else if (key == "width" || key == "w") {
            valid = parse_dimension(value, b.width);
        } else if (key == "height" || key == "h") {
            valid = parse_dimension(value, b.height);
        } else if (!apply_barchart_header(key, value, chart, valid)) {
            warn(start, std::format("unknown parameter '{}' for ::: barchart (expected size=, max=, step=, grid=, "
                                    "labels=, legend=, grow=, stagger=, background=, width=, height=)",
                                    key));
            continue;
        }
        if (!valid) {
            warn(start, std::format("invalid value '{}' for '{}'", value, key));
        }
    }

    for (std::size_t i = start + 1; i < end && i < lines.size(); ++i) {
        const std::u32string_view t = trim(lines[i]);
        if (t.empty() || t.front() == U'#' || t.starts_with(U"//")) {
            continue;
        }
        std::vector<std::string> problems;
        parse_barchart_line(t, chart, problems);
        for (const std::string& problem : problems) {
            warn(i, problem);
        }
    }
    if (chart.bars.empty()) {
        warn(start, "::: barchart has no bars (expected lines of LABEL VALUE...)");
    }
    std::vector<std::string> problems;
    build_barchart_scene(chart, *b.scene, problems);
    for (const std::string& problem : problems) {
        warn(start, problem);
    }
    const std::u32string legend = barchart_legend(chart);
    if (!legend.empty()) {
        add(BlockKind::Paragraph).text = legend;
    }
}

std::size_t BodyParser::parse_fenced(const std::vector<std::u32string>& lines, std::size_t start) {
    const std::u32string_view header = trim(trim(lines[start]).substr(3));
    const std::size_t sp = header.find(U' ');
    std::string kind = narrow_lower(header.substr(0, sp));
    const std::u32string_view rest = sp == std::u32string_view::npos ? std::u32string_view{} : trim(header.substr(sp + 1));

    std::vector<std::u32string> body;
    std::size_t j = start + 1;
    for (; j < lines.size(); ++j) {
        if (trim(lines[j]) == U":::") {
            break;
        }
        body.push_back(rtrim(lines[j]));
    }
    if (j >= lines.size()) {
        warn(start, "unterminated ::: block");
    }

    if (kind == "scene") {
        parse_scene(lines, start, j, rest);
        return j;
    }
    if (kind == "barchart" || kind == "bars") {
        parse_barchart(lines, start, j, rest);
        return j;
    }
    if (kind == "box" || kind == "note" || kind == "callout") {
        Block& b = add(BlockKind::Box);
        b.text = std::u32string(rest);
        std::u32string para;
        for (const std::u32string& l : body) {
            const std::u32string_view t = trim(l);
            if (t.empty()) {
                if (!para.empty()) {
                    b.lines.push_back(para);
                    para.clear();
                }
                continue;
            }
            if (!para.empty()) {
                para.push_back(U' ');
            }
            para.append(t);
        }
        if (!para.empty()) {
            b.lines.push_back(para);
        }
        return j;
    }

    Block* block = nullptr;
    if (kind == "anim" || kind == "animation" || kind == "frames") {
        block = &add(BlockKind::Animation);
        dedent(body);
        block->frames.emplace_back();
        for (const std::u32string& l : body) {
            if (trim(l) == U"~~~") {
                block->frames.emplace_back();
            } else {
                block->frames.back().push_back(l);
            }
        }
    } else if (kind == "marquee" || kind == "ticker") {
        block = &add(BlockKind::Marquee);
        for (const std::u32string& l : body) {
            const std::u32string_view t = trim(l);
            if (t.empty()) {
                continue;
            }
            if (!block->text.empty()) {
                block->text.push_back(U' ');
            }
            block->text.append(t);
        }
    } else {
        if (kind != "art" && kind != "ascii" && kind != "pre") {
            warn(start, std::format("unknown block type '::: {}', treating it as art", kind));
            kind = "art";
        }
        block = &add(BlockKind::Art);
        dedent(body);
        block->lines = body;
    }

    apply_params(*block, kind, rest, start);
    return j;
}

void BodyParser::parse(const std::vector<std::u32string>& lines, std::size_t start) {
    for (std::size_t i = start; i < lines.size(); ++i) {
        const std::u32string& raw = lines[i];
        const std::u32string_view t = trim(raw);
        if (t.empty()) {
            flush_paragraph();
            ctx_ = Ctx::None;
            continue;
        }
        // Plain Markdown: lines indented four spaces, not under a list item, are code.
        if (plain_ && ctx_ == Ctx::None && list_indents_.empty() && leading_spaces(raw) >= 4) {
            Block& b = add(BlockKind::Code);
            std::size_t j = i;
            for (; j < lines.size(); ++j) {
                if (leading_spaces(lines[j]) >= 4) {
                    b.lines.push_back(rtrim(std::u32string_view(lines[j]).substr(4)));
                } else if (!trim(lines[j]).empty()) {
                    break;
                } else {
                    b.lines.emplace_back();
                }
            }
            while (!b.lines.empty() && b.lines.back().empty()) {
                b.lines.pop_back();
            }
            i = j - 1;
            continue;
        }
        if (t.starts_with(U"//")) {
            continue;
        }
        // "effect: ..." on a line of its own, in the body: the content below it, up to the next
        // such line or the end of the slide, has these effects instead of the slide's (an effect
        // section without fences). A line whose value is not a list of effects stays text.
        std::string key;
        std::u32string setting;
        if (!plain_ && split_key_value(raw, key, setting) && (key == "effect" || key == "effects")) {
            int number = 0;
            if (add_effect_section(utf8_encode(setting), number, i)) {
                flush_paragraph();
                ctx_ = Ctx::None;
                body_fx_ = number;
                continue;
            }
        }
        if (t.starts_with(U"```") || (plain_ && t.starts_with(U"~~~"))) {
            flush_paragraph();
            const std::u32string_view fence = t.substr(0, 3);
            Block& b = add(BlockKind::Code);
            b.lang = narrow_lower(trim(t.substr(3)));
            std::size_t j = i + 1;
            for (; j < lines.size(); ++j) {
                if (trim(lines[j]).starts_with(fence)) {
                    break;
                }
                b.lines.push_back(rtrim(lines[j]));
            }
            if (j >= lines.size()) {
                warn(i, "unterminated code fence");
            }
            dedent(b.lines);
            i = j;
            ctx_ = Ctx::None;
            continue;
        }
        // "::: pulse" ... ":::" wraps ordinary content (any blocks) that pulses as one section.
        if (t.starts_with(U":::") && narrow_lower(trim(t.substr(3))) == "pulse") {
            flush_paragraph();
            ctx_ = Ctx::None;
            if (pulse_ != 0) {
                warn(i, "::: pulse inside ::: pulse; continuing the outer section");
            } else {
                pulse_ = ++pulse_count_;
                pulse_line_ = i;
                sections_.push_back('p');
            }
            continue;
        }
        // "::: crawl [speed= tilt= loop= color=]" ... ":::" wraps ordinary content (headings,
        // paragraphs, lists, tables, code ...), laid out as usual and then sent receding into the
        // distance on a tilted plane.
        if (t.starts_with(U":::") && narrow_lower(trim(t.substr(3)).substr(0, 5)) == "crawl" &&
            (trim(t.substr(3)).size() == 5 || trim(t.substr(3))[5] == U' ')) {
            flush_paragraph();
            ctx_ = Ctx::None;
            if (crawl_) {
                warn(i, "::: crawl inside ::: crawl; continuing the outer one");
                continue;
            }
            if (crawled_) {
                warn(i, "a second ::: crawl on one slide joins the first");
            }
            Block& m = add(BlockKind::Crawl);
            m.speed = 0.8;
            m.loop = false;
            const std::u32string_view header = trim(t.substr(3));
            apply_params(m, "crawl", trim(header.substr(5)), i);
            crawl_ = true;
            crawled_ = true;
            crawl_line_ = i;
            sections_.push_back('c');
            continue;
        }
        // "::: effect glow [glitch ...] [intensity=] [speed=] [glow.radius=]" ... ":::" gives the
        // content inside it effects of its own (the same words as the effect: setting).
        if (t.starts_with(U":::") && (narrow_lower(trim(t.substr(3)).substr(0, 7)) == "effect " ||
                                      narrow_lower(trim(t.substr(3)).substr(0, 8)) == "effects ")) {
            flush_paragraph();
            ctx_ = Ctx::None;
            const std::u32string_view header = trim(t.substr(3));
            const std::u32string_view value = trim(header.substr(header.find(U' ')));
            int number = 0;
            if (!add_effect_section(utf8_encode(value), number, i)) {
                warn(i, std::format("invalid ::: effect section '{}'", utf8_encode(value)));
            }
            fx_stack_.push_back(number);
            fx_line_ = i;
            sections_.push_back('f');
            continue;
        }
        // "::: vfill [weight]": empty space taking a share of the height the slide's content leaves
        // over (all of it, if it is the only one). It needs no closing ":::" (one right after it
        // is taken as its own).
        if (is_fill_line(t)) {
            const std::u32string_view header = trim(t.substr(3));
            const std::size_t sp = header.find(U' ');
            {
                flush_paragraph();
                ctx_ = Ctx::None;
                Block& b = add(BlockKind::Fill);
                if (sp != std::u32string_view::npos) {
                    const std::string value = narrow_lower(trim(header.substr(sp + 1)));
                    double weight = 0.0;
                    if (parse_number(value, weight) && weight >= 0.0 && weight <= 1000.0) {
                        b.fill = weight;
                    } else {
                        warn(i, std::format("invalid ::: vfill weight '{}' (expected a number, like ::: vfill 2)", value));
                    }
                }
                if (i + 1 < lines.size() && trim(lines[i + 1]) == U":::") {
                    ++i;
                }
                continue;
            }
        }
        if (t == U":::" && !sections_.empty()) {
            flush_paragraph();  // the section's last paragraph is still inside it
            ctx_ = Ctx::None;
            close_section();
            continue;
        }
        if (t.starts_with(U":::") && t.size() > 3) {
            flush_paragraph();
            i = parse_fenced(lines, i);
            ctx_ = Ctx::None;
            continue;
        }
        if (t == U". . ." || t == U"<pause>" || t == U"<!-- pause -->") {
            flush_paragraph();
            ++step_;
            ctx_ = Ctx::None;
            continue;
        }
        if (t.front() == U'#') {
            std::size_t level = 0;
            while (level < t.size() && t[level] == U'#') {
                ++level;
            }
            if (level <= 6 && level < t.size() && t[level] == U' ') {
                flush_paragraph();
                Block& b = add(BlockKind::Heading);
                b.level = static_cast<int>(level);
                b.text = std::u32string(trim(t.substr(level)));
                ctx_ = Ctx::None;
                continue;
            }
        }
        if (try_image(t, i)) {
            continue;
        }
        if (is_rule(t)) {
            flush_paragraph();
            add(BlockKind::Rule);
            ctx_ = Ctx::None;
            continue;
        }
        if (try_list_item(raw)) {
            continue;
        }
        if (t.front() == U'>') {
            flush_paragraph();
            const std::u32string_view body = trim(t.substr(1));
            if (ctx_ != Ctx::Quote) {
                add(BlockKind::Quote).lines.emplace_back();
                ctx_ = Ctx::Quote;
            }
            Block& q = slide_.blocks.back();
            if (body.empty()) {
                if (!q.lines.back().empty()) {
                    q.lines.emplace_back();
                }
            } else {
                if (!q.lines.back().empty()) {
                    q.lines.back().push_back(U' ');
                }
                q.lines.back().append(body);
            }
            continue;
        }
        if (t.front() == U'|') {
            flush_paragraph();
            if (ctx_ != Ctx::Table) {
                add(BlockKind::Table);
                ctx_ = Ctx::Table;
            }
            slide_.blocks.back().lines.emplace_back(t);
            continue;
        }
        if (ctx_ == Ctx::List && leading_spaces(raw) > 0) {
            Block& b = slide_.blocks.back();
            b.text.push_back(U' ');
            b.text.append(t);
            continue;
        }
        if (ctx_ != Ctx::Paragraph) {
            flush_paragraph();
            ctx_ = Ctx::Paragraph;
        }
        const bool hard_break = t.back() == U'\\' || raw.ends_with(U"  ");
        const std::u32string_view body = t.back() == U'\\' ? trim(t.substr(0, t.size() - 1)) : t;
        if (!paragraph_.empty() && paragraph_.back() != U'\n') {
            paragraph_.push_back(U' ');
        }
        paragraph_.append(body);
        if (hard_break) {
            paragraph_.push_back(U'\n');
        }
    }
    flush_paragraph();
    if (pulse_ != 0) {
        warn(pulse_line_, "unterminated ::: pulse section (it pulses to the end of the slide)");
    }
    if (crawl_) {
        warn(crawl_line_, "unterminated ::: crawl section (it runs to the end of the slide)");
    }
    if (!fx_stack_.empty()) {
        warn(fx_line_, "unterminated ::: effect section (it runs to the end of the slide)");
    }
}

void report_setting(std::vector<std::string>& warnings, int line, const std::string& key, const std::u32string& value,
                    SettingResult r) {
    if (r == SettingResult::Invalid) {
        std::string hint;
        if (key == "transition") {
            hint = " (valid: " + transition_names() + ")";
        } else if (key == "animation") {
            hint = " (valid: " + animation_names() + ")";
        } else if (key == "theme") {
            hint = " (valid: " + theme_names() + ")";
        }
        warnings.push_back(std::format("line {}: invalid value '{}' for '{}'{}", line, utf8_encode(value), key, hint));
    }
}

}  // namespace

bool color_by_name(std::string_view name, Color& color) {
    struct Named {
        std::string_view name;
        Color index;
    };
    static constexpr Named kColors[] = {
        {"black", 16},  {"red", 196},   {"green", 46},  {"yellow", 226}, {"blue", 33},   {"magenta", 201},
        {"cyan", 51},   {"white", 231}, {"gray", 245},  {"grey", 245},   {"orange", 208}, {"pink", 218},
        {"purple", 135}, {"lime", 118}, {"teal", 37},   {"brown", 130},  {"gold", 220},  {"silver", 250},
    };
    const std::string lower = ascii_lower(name);
    for (const Named& n : kColors) {
        if (n.name == lower) {
            color = n.index;
            return true;
        }
    }
    if (lower.size() > 1 && lower.front() == '#') {
        const char* first = lower.data() + 1;
        const char* last = lower.data() + lower.size();
        int v = 0;
        if (lower.size() == 7) {  // #rrggbb
            const std::from_chars_result r = std::from_chars(first, last, v, 16);
            if (r.ec == std::errc{} && r.ptr == last) {
                color = kRgbFlag | v;
                return true;
            }
            return false;
        }
        const std::from_chars_result r = std::from_chars(first, last, v);
        if (r.ec == std::errc{} && r.ptr == last && v >= 0 && v <= 255) {
            color = v;
            return true;
        }
    }
    return false;
}

namespace {

struct InlineTag {
    std::uint8_t attr = 0;
    Color fg = kDefaultColor;
    std::uint8_t pulse = 0;  // {pulse}: the span's number
    bool rainbow = false;
    std::uint16_t fx = 0;  // {flame}, {glow}, ...: a content effect
    std::uint8_t count = 0;  // {count}: the span's number
};

constexpr Color kRainbow[] = {196, 208, 226, 46, 51, 33, 201};

void push_char(std::vector<Span>& out, char32_t c, std::uint8_t attr, Color fg, bool code, std::uint8_t pulse,
               std::uint16_t fx, std::uint8_t count) {
    if (out.empty() || out.back().attr != attr || out.back().fg != fg || out.back().code != code ||
        out.back().pulse != pulse || out.back().fx != fx || out.back().count != count) {
        Span s;
        s.attr = attr;
        s.fg = fg;
        s.code = code;
        s.pulse = pulse;
        s.fx = fx;
        s.count = count;
        out.push_back(s);
    }
    out.back().text.push_back(c);
}

bool tag_by_name(std::string_view name, InlineTag& tag) {
    if (name == "b" || name == "bold") {
        tag.attr = kAttrBold;
    } else if (name == "i" || name == "italic") {
        tag.attr = kAttrItalic;
    } else if (name == "u" || name == "underline") {
        tag.attr = kAttrUnderline;
    } else if (name == "blink") {
        tag.attr = kAttrBlink;
    } else if (name == "dim") {
        tag.attr = kAttrDim;
    } else if (name == "rev" || name == "reverse") {
        tag.attr = kAttrReverse;
    } else if (name == "rainbow") {
        tag.rainbow = true;
    } else if (content_effect_index(name) != 0) {
        tag.fx = static_cast<std::uint16_t>(1u << (content_effect_index(name) - 1));
    } else {
        return color_by_name(name, tag.fg);
    }
    return true;
}

}  // namespace

std::vector<Span> verbatim(std::u32string_view text) {
    std::vector<Span> out;
    if (!text.empty()) {
        Span s;
        s.text = std::u32string(text);
        out.push_back(std::move(s));
    }
    return out;
}

std::vector<Span> parse_inline(std::u32string_view s) {
    std::vector<Span> out;
    std::vector<InlineTag> tags;
    std::uint8_t md_attr = 0;
    bool code = false;
    std::size_t rainbow_index = 0;
    int pulses = 0;
    int counts = 0;
    // An open [link](url): where its text ends and its ")" is; the URL itself is not shown.
    std::size_t link_text_end = std::u32string_view::npos;
    std::size_t link_end = 0;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const char32_t c = s[i];
        std::uint8_t attr = md_attr;
        Color fg = kDefaultColor;
        std::uint8_t pulse = 0;
        std::uint16_t fx = 0;
        std::uint8_t count = 0;
        for (const InlineTag& t : tags) {
            attr = static_cast<std::uint8_t>(attr | t.attr);
            fx = static_cast<std::uint16_t>(fx | t.fx);
            if (t.count != 0) {
                count = t.count;  // the innermost {count} span
            }
            if (t.pulse != 0) {
                pulse = t.pulse;  // the innermost {pulse} span
            }
            if (t.fg != kDefaultColor) {
                fg = t.fg;
            }
            if (t.rainbow) {
                fg = kRainbow[rainbow_index % std::size(kRainbow)];
                if (c != U' ') {
                    ++rainbow_index;
                }
            }
        }
        if (code) {
            if (c == U'`') {
                code = false;
            } else {
                push_char(out, c, attr, fg, true, pulse, fx, count);
            }
            continue;
        }
        const char32_t next = i + 1 < s.size() ? s[i + 1] : U'\0';
        const char32_t prev = i > 0 ? s[i - 1] : U' ';
        if (c == U'\\' && i + 1 < s.size()) {
            push_char(out, next, attr, fg, false, pulse, fx, count);
            ++i;
            continue;
        }
        if (c == U'`') {
            code = true;
            continue;
        }
        if (i == link_text_end) {
            md_attr = static_cast<std::uint8_t>(md_attr & ~kAttrUnderline);
            link_text_end = std::u32string_view::npos;
            i = link_end;
            continue;
        }
        if (c == U'[' && link_text_end == std::u32string_view::npos) {
            const std::size_t mid = s.find(U"](", i + 1);
            const std::size_t close = mid == std::u32string_view::npos ? mid : s.find(U')', mid + 2);
            if (close != std::u32string_view::npos && s.substr(mid + 2, close - mid - 2).find(U' ') ==
                                                          std::u32string_view::npos) {
                link_text_end = mid;
                link_end = close;
                md_attr = static_cast<std::uint8_t>(md_attr | kAttrUnderline);
                continue;
            }
        }
        // <https://...>: the address, underlined, without the brackets.
        if (c == U'<' && (s.substr(i + 1).starts_with(U"http://") || s.substr(i + 1).starts_with(U"https://") ||
                          s.substr(i + 1).starts_with(U"mailto:"))) {
            const std::size_t close = s.find(U'>', i);
            if (close != std::u32string_view::npos && s.substr(i, close - i).find(U' ') == std::u32string_view::npos) {
                for (std::size_t k = i + 1; k < close; ++k) {
                    push_char(out, s[k], static_cast<std::uint8_t>(attr | kAttrUnderline), fg, false, pulse, fx, count);
                }
                i = close;
                continue;
            }
        }
        if (c == U'*' && next == U'*') {
            md_attr ^= kAttrBold;
            ++i;
            continue;
        }
        if (c == U'~' && next == U'~') {
            md_attr ^= kAttrStrike;
            ++i;
            continue;
        }
        if (c == U'*' && !(prev == U' ' && (next == U' ' || next == U'\0'))) {
            md_attr ^= kAttrItalic;
            continue;
        }
        if (c == U'_' && !(is_word_char(prev) && is_word_char(next))) {
            md_attr ^= kAttrItalic;
            continue;
        }
        if (c == U'{') {
            const std::size_t close = s.find(U'}', i);
            if (close != std::u32string_view::npos && close - i <= 18) {
                const std::string name = narrow_lower(s.substr(i + 1, close - i - 1));
                InlineTag tag;
                if (name == "/") {
                    if (!tags.empty()) {
                        tags.pop_back();
                    }
                    i = close;
                    continue;
                }
                if (name == "count" && counts < 255) {
                    tag.count = static_cast<std::uint8_t>(++counts);
                    tags.push_back(tag);
                    i = close;
                    continue;
                }
                if (name == "pulse" && pulses < 255) {
                    tag.pulse = static_cast<std::uint8_t>(++pulses);
                    tags.push_back(tag);
                    i = close;
                    continue;
                }
                if (tag_by_name(name, tag)) {
                    tags.push_back(tag);
                    i = close;
                    continue;
                }
            }
        }
        push_char(out, c, attr, fg, false, pulse, fx, count);
    }
    return out;
}

bool is_backdrop_name(std::string_view name) {
    return backdrop_index(name) != 0;
}

int backdrop_index(std::string_view name) {
    for (std::size_t i = 0; i < std::size(kBackdrops); ++i) {
        if (kBackdrops[i] == name) {
            return static_cast<int>(i) + 1;
        }
    }
    return 0;
}

int content_effect_index(std::string_view name) {
    for (std::size_t i = 0; i < std::size(kContentEffects); ++i) {
        if (kContentEffects[i] == name) {
            return static_cast<int>(i) + 1;
        }
    }
    return 0;
}

std::string_view backdrop_name(int index) {
    return (index >= 1 && index <= static_cast<int>(std::size(kBackdrops))) ? kBackdrops[index - 1] : std::string_view{};
}

std::string_view content_effect_name(int index) {
    return (index >= 1 && index <= static_cast<int>(std::size(kContentEffects))) ? kContentEffects[index - 1]
                                                                                  : std::string_view{};
}

std::string content_effect_names() {
    std::string out;
    for (std::string_view n : kContentEffects) {
        out += out.empty() ? "" : ", ";
        out += n;
    }
    return out;
}

std::string backdrop_names() {
    std::string out;
    for (std::string_view n : kBackdrops) {
        if (!out.empty()) {
            out += ", ";
        }
        out += n;
    }
    return out;
}

bool is_layout_name(std::string_view name) {
    for (std::string_view l : kLayouts) {
        if (l == name) {
            return true;
        }
    }
    return false;
}

std::string layout_names() {
    std::string out;
    for (std::string_view l : kLayouts) {
        out += out.empty() ? "" : ", ";
        out += l;
    }
    return out;
}

std::u32string plain_text(std::u32string_view text) {
    std::u32string out;
    for (const Span& s : parse_inline(text)) {
        out += s.text;
    }
    return out;
}

namespace {

// Removes Markdown/HTML comments, <!-- ... -->, which may span lines. Every line stays in place
// (warnings keep their line numbers); a line that held nothing but comment becomes blank, which
// ends a paragraph as in Markdown. Code fences and `inline code` are left alone, and so is a
// line that is just <!-- pause --> (a pause). Returns false, with the line index of its start,
// if the last comment is never closed (it then runs to the end of the deck).
bool strip_comments(std::vector<std::u32string>& lines, std::size_t& open_line) {
    bool in_comment = false;
    bool in_fence = false;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        std::u32string& line = lines[i];
        const std::u32string_view t = trim(line);
        if (!in_comment && t.starts_with(U"```")) {
            in_fence = !in_fence;
            continue;
        }
        if (in_fence || (!in_comment && t == U"<!-- pause -->")) {
            continue;
        }
        if (!in_comment && line.find(U"<!--") == std::u32string::npos) {
            continue;
        }
        std::u32string kept;
        bool had_comment = in_comment;
        bool in_code = false;
        std::size_t k = 0;
        while (k < line.size()) {
            if (in_comment) {
                const std::size_t end = line.find(U"-->", k);
                if (end == std::u32string::npos) {
                    k = line.size();
                    break;
                }
                in_comment = false;
                k = end + 3;
                // "a <!-- b --> c" reads "a c": one space where the comment was.
                if (!kept.empty() && kept.back() == U' ') {
                    while (k < line.size() && line[k] == U' ') {
                        ++k;
                    }
                }
                continue;
            }
            if (line[k] == U'`') {
                in_code = !in_code;
            } else if (!in_code && line.compare(k, 4, U"<!--") == 0) {
                in_comment = true;
                had_comment = true;
                open_line = i;
                k += 4;
                continue;
            }
            kept.push_back(line[k]);
            ++k;
        }
        if (had_comment) {
            line = trim(kept).empty() ? std::u32string{} : kept;
        }
    }
    return !in_comment;
}

}  // namespace

Deck parse_deck(std::string_view source, const SlideSettings* base) {
    Deck deck;
    if (base != nullptr) {
        deck.defaults = *base;
    }
    std::vector<std::u32string> lines = split_lines(source);
    std::size_t open_comment = 0;
    if (!strip_comments(lines, open_comment)) {
        deck.warnings.push_back(
            std::format("line {}: unterminated <!-- comment (it runs to the end of the deck)", open_comment + 1));
    }
    // A file without slideshow syntax is plain Markdown: setext headings, and a slide per heading.
    const bool plain = is_plain_markdown(lines);
    if (plain) {
        setext_headings(lines);
    }
    const std::vector<Section> sections = split_sections(lines, plain);

    std::size_t first = 0;
    if (!sections.empty() && is_deck_header(sections.front())) {
        const Section& head = sections.front();
        for (std::size_t i = 0; i < head.lines.size(); ++i) {
            std::string key;
            std::u32string value;
            if (!split_key_value(head.lines[i], key, value)) {
                continue;
            }
            const int line = head.first_line + static_cast<int>(i);
            if (key == "title") {
                deck.title = value;
            } else if (key == "author") {
                deck.author = value;
            } else if (key == "font" || key == "code-font") {
                (key == "font" ? deck.font : deck.code_font) = utf8_encode(value);
            } else if (key == "layout") {
                const std::string name = ascii_lower(utf8_encode(value));
                if (is_layout_name(name)) {
                    deck.layout = name;
                } else {
                    deck.warnings.push_back(std::format("line {}: invalid value '{}' for 'layout' (valid: {})", line,
                                                        utf8_encode(value), layout_names()));
                }
            } else {
                report_setting(deck.warnings, line, key, value, apply_setting(deck.defaults, key, utf8_encode(value)));
            }
        }
        first = 1;
    }

    for (std::size_t s = first; s < sections.size(); ++s) {
        const Section& sec = sections[s];
        if (section_is_blank(sec)) {
            continue;
        }
        Slide slide;
        slide.settings = deck.defaults;
        // A transition-time in the deck header is the default for ordinary transitions; slow ones
        // (explode, melt) keep their own unless the slide itself gives a time.
        slide.settings.transition_time_set = false;
        slide.source_line = sec.first_line;

        std::size_t i = 0;
        bool saw_meta = false;
        for (; i < sec.lines.size(); ++i) {
            const std::u32string_view t = trim(sec.lines[i]);
            if (t.empty()) {
                if (saw_meta) {
                    ++i;
                    break;
                }
                continue;
            }
            std::string key;
            std::u32string value;
            if (!split_key_value(sec.lines[i], key, value) || !is_slide_key(key)) {
                break;
            }
            saw_meta = true;
            const int line = sec.first_line + static_cast<int>(i);
            if (key == "title") {
                slide.title = value;
            } else {
                report_setting(deck.warnings, line, key, value, apply_setting(slide.settings, key, utf8_encode(value)));
            }
        }

        BodyParser parser(slide, deck.warnings, sec.first_line, plain);
        parser.parse(sec.lines, i);
        // build: true reveals its steps by itself, unless auto-step says otherwise.
        if (slide.settings.build && !slide.settings.auto_step_set) {
            slide.settings.auto_step = kDefaultAutoStep;
        }

        for (const Block& b : slide.blocks) {
            slide.steps = std::max(slide.steps, b.step);
            if (slide.title.empty() && b.kind == BlockKind::Heading) {
                slide.title = plain_text(b.text);
            }
            // Plain Markdown has no deck header: the first "#" heading names the deck (footer).
            if (plain && deck.title.empty() && b.kind == BlockKind::Heading && b.level == 1) {
                deck.title = b.text;
            }
        }
        deck.slides.push_back(std::move(slide));
    }
    return deck;
}

bool deck_directory_files(const std::string& dir, std::vector<std::string>& files, std::string& error) {
    std::error_code ec;
    std::filesystem::directory_iterator it(dir, ec);
    if (ec) {
        error = std::format("cannot read directory '{}': {}", dir, ec.message());
        return false;
    }
    files.clear();
    for (const std::filesystem::directory_entry& e : it) {
        const std::filesystem::path& p = e.path();
        const std::string name = p.filename().string();
        const std::string ext = ascii_lower(p.extension().string());
        std::error_code fec;
        if (name.empty() || name.front() == '.' || !e.is_regular_file(fec) ||
            (ext != ".md" && ext != ".markdown" && ext != ".slides")) {
            continue;
        }
        files.push_back(p.string());
    }
    std::sort(files.begin(), files.end());
    if (files.empty()) {
        error = std::format("no deck files (.md, .markdown, .slides) in '{}'", dir);
        return false;
    }
    return true;
}

namespace {

constexpr int kMaxIncludeDepth = 16;
// Stands for the slides of an include: on a slide of its own until they are spliced in (a
// private-use character first: no deck text looks like it).
constexpr const char* kPlaceholder = "\xEE\x80\x80include #";

bool read_text_file(const std::string& path, std::string& text, std::string& error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = std::format("cannot open '{}'", path);
        return false;
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    if (in.bad()) {
        error = std::format("error reading '{}'", path);
        return false;
    }
    text = buffer.str();
    return true;
}

// "include: PATH" at the start of a line, like the settings (PATH may be quoted): true, with PATH.
bool include_line(std::u32string_view raw, std::string& target) {
    if (!raw.starts_with(U"include:")) {
        return false;
    }
    std::u32string_view t = trim(raw.substr(8));
    if (t.size() >= 2 && (t.front() == U'"' || t.front() == U'\'') && t.back() == t.front()) {
        t = t.substr(1, t.size() - 2);
    }
    if (t.empty()) {
        return false;
    }
    target = utf8_encode(t);
    return true;
}

std::string resolve_include(const std::string& including_file, const std::string& target) {
    std::filesystem::path p(target);
    if (p.is_relative()) {
        p = std::filesystem::path(including_file).parent_path() / p;
    }
    return p.lexically_normal().string();
}

// The path a cycle is recognised by.
std::string include_identity(const std::string& path) {
    std::error_code ec;
    const std::filesystem::path c = std::filesystem::weakly_canonical(path, ec);
    return ec ? path : c.string();
}

// Where a line of the expanded text came from.
struct LineOrigin {
    std::string file;
    int line = 0;  // 1-based
};

struct IncludeState {
    std::vector<std::string> stack;       // files being included (cycle check)
    std::vector<std::string> standalone;  // placeholders (kPlaceholder N): the files they stand for
    std::vector<std::string> standalone_at;  // ... and where they are ("FILE line N")
    std::vector<std::string> warnings;
    std::vector<std::string> dependencies;
};

// A deck's lines, expanded: an include: inside a slide is replaced by the file's (expanded)
// text; one alone between slide separators becomes a placeholder line, kPlaceholder N (its
// slides are spliced in after parsing, see splice_included).
void expand_lines(const std::string& file, const std::vector<std::u32string>& lines, IncludeState& state,
                  std::vector<std::u32string>& out, std::vector<LineOrigin>& origins) {
    char32_t fence = 0;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const std::u32string_view t = trim(lines[i]);
        const bool fence_line = track_fence(t, true, fence);
        std::string target;
        if (fence_line || fence != 0 || !include_line(lines[i], target)) {
            out.push_back(lines[i]);
            origins.push_back(LineOrigin{file, static_cast<int>(i) + 1});
            continue;
        }
        const std::string path = resolve_include(file, target);
        // Alone between separators (or the file's ends): its own slides.
        std::size_t before = i;
        while (before > 0 && trim(lines[before - 1]).empty()) {
            --before;
        }
        std::size_t after = i + 1;
        while (after < lines.size() && trim(lines[after]).empty()) {
            ++after;
        }
        const bool alone = (before == 0 || is_separator(lines[before - 1])) &&
                           (after == lines.size() || is_separator(lines[after]));
        std::error_code ec;
        const bool directory = std::filesystem::is_directory(path, ec);
        if (alone) {
            out.push_back(utf8_decode(std::format("{}{}", kPlaceholder, state.standalone.size())));
            origins.push_back(LineOrigin{file, static_cast<int>(i) + 1});
            state.standalone.push_back(path);
            state.standalone_at.push_back(std::format("{} line {}", file, i + 1));
            continue;
        }
        const std::string where = std::format("{} line {}", file, i + 1);
        std::string text;
        std::string error;
        const std::string id = include_identity(path);
        if (directory) {
            state.warnings.push_back(std::format("{}: include: {}: a directory goes on slides of its own (put the "
                                                 "line between --- separators)", where, target));
            continue;
        }
        if (std::find(state.stack.begin(), state.stack.end(), id) != state.stack.end()) {
            state.warnings.push_back(std::format("{}: include: {}: includes itself", where, target));
            continue;
        }
        if (state.stack.size() >= static_cast<std::size_t>(kMaxIncludeDepth)) {
            state.warnings.push_back(std::format("{}: include: {}: nested too deep", where, target));
            continue;
        }
        state.dependencies.push_back(path);
        if (!read_text_file(path, text, error)) {
            state.warnings.push_back(std::format("{}: include: {}: {}", where, target, error));
            continue;
        }
        state.stack.push_back(id);
        expand_lines(path, split_lines(text), state, out, origins);
        state.stack.pop_back();
    }
}

// "line N: ..." of the expanded text, as the file and line it came from.
std::string locate_warning(const std::string& w, const std::string& file, const std::vector<LineOrigin>& origins) {
    if (!w.starts_with("line ")) {
        return w;
    }
    int n = 0;
    const char* first = w.data() + 5;
    const char* last = w.data() + w.size();
    const std::from_chars_result r = std::from_chars(first, last, n);
    if (r.ec != std::errc{} || n < 1 || n > static_cast<int>(origins.size())) {
        return w;
    }
    const LineOrigin& o = origins[static_cast<std::size_t>(n - 1)];
    const std::string rest(r.ptr, last);
    if (o.file == file) {
        return std::format("line {}{}", o.line, rest);
    }
    return std::format("{} line {}{}", o.file, o.line, rest);
}

bool load_deck_at(const std::string& path, const SlideSettings* base, std::vector<std::string>& stack, Deck& deck,
                  std::string& error);

// A slide that is only a placeholder line (kPlaceholder N): N.
bool placeholder_slide(const Slide& slide, std::size_t& n) {
    if (slide.blocks.size() != 1 || slide.blocks.front().kind != BlockKind::Paragraph) {
        return false;
    }
    const std::string text = utf8_encode(plain_text(slide.blocks.front().text));
    const std::string_view mark(kPlaceholder);
    if (!text.starts_with(mark)) {
        return false;
    }
    std::size_t v = 0;
    const std::from_chars_result r = std::from_chars(text.data() + mark.size(), text.data() + text.size(), v);
    if (r.ec != std::errc{} || r.ptr != text.data() + text.size()) {
        return false;
    }
    n = v;
    return true;
}

// Puts the slides of every include: on a slide of its own where its placeholder slide is.
void splice_included(Deck& deck, const IncludeState& state, std::vector<std::string>& stack) {
    std::vector<Slide> slides;
    for (Slide& slide : deck.slides) {
        std::size_t n = 0;
        if (!placeholder_slide(slide, n) || n >= state.standalone.size()) {
            slides.push_back(std::move(slide));
            continue;
        }
        const std::string& path = state.standalone[n];
        Deck part;
        std::string error;
        if (!load_deck_at(path, &deck.defaults, stack, part, error)) {
            deck.warnings.push_back(std::format("{}: include: {}", state.standalone_at[n], error));
            continue;
        }
        for (Slide& s : part.slides) {
            slides.push_back(std::move(s));
        }
        deck.warnings.insert(deck.warnings.end(), part.warnings.begin(), part.warnings.end());
        deck.dependencies.insert(deck.dependencies.end(), part.dependencies.begin(), part.dependencies.end());
    }
    deck.slides = std::move(slides);
}

// The files of a directory as one deck: the first one's deck header counts for them all.
bool load_deck_directory(const std::string& dir, const SlideSettings* base, std::vector<std::string>& stack,
                         Deck& deck, std::string& error) {
    std::vector<std::string> files;
    if (!deck_directory_files(dir, files, error)) {
        return false;
    }
    deck.dependencies.push_back(dir);  // a file added or removed changes its modification time
    for (std::size_t i = 0; i < files.size(); ++i) {
        Deck part;
        std::string part_error;
        if (!load_deck_at(files[i], i == 0 ? base : &deck.defaults, stack, part, part_error)) {
            deck.warnings.push_back(part_error);
            continue;
        }
        if (deck.slides.empty() && deck.title.empty()) {
            deck.title = part.title;
            deck.author = part.author;
            deck.font = part.font;
            deck.code_font = part.code_font;
            deck.layout = part.layout;
            deck.defaults = part.defaults;
        }
        for (Slide& s : part.slides) {
            deck.slides.push_back(std::move(s));
        }
        deck.warnings.insert(deck.warnings.end(), part.warnings.begin(), part.warnings.end());
        deck.dependencies.insert(deck.dependencies.end(), part.dependencies.begin(), part.dependencies.end());
    }
    return true;
}

bool load_deck_at(const std::string& path, const SlideSettings* base, std::vector<std::string>& stack, Deck& deck,
                  std::string& error) {
    const std::string id = include_identity(path);
    if (std::find(stack.begin(), stack.end(), id) != stack.end()) {
        error = "includes itself";
        return false;
    }
    if (stack.size() >= static_cast<std::size_t>(kMaxIncludeDepth)) {
        error = "nested too deep";
        return false;
    }
    const bool nested = !stack.empty();
    stack.push_back(id);
    std::error_code ec;
    bool ok = false;
    if (std::filesystem::is_directory(path, ec)) {
        ok = load_deck_directory(path, base, stack, deck, error);
        stack.pop_back();
        return ok;
    }
    std::string text;
    if (!read_text_file(path, text, error)) {
        stack.pop_back();
        return false;
    }
    IncludeState state;
    state.stack = stack;
    std::vector<std::u32string> lines;
    std::vector<LineOrigin> origins;
    expand_lines(path, split_lines(text), state, lines, origins);
    std::u32string joined;
    for (const std::u32string& l : lines) {
        joined += l;
        joined.push_back(U'\n');
    }
    deck = parse_deck(utf8_encode(joined), base);
    const std::string dir = std::filesystem::path(path).parent_path().string();
    load_deck_images(deck, dir);
    load_deck_themes(deck, dir);
    for (std::string& w : deck.warnings) {
        w = locate_warning(w, path, origins);
    }
    // An included deck's own warnings name it.
    if (nested) {
        for (std::string& w : deck.warnings) {
            if (!w.starts_with(path)) {
                w = std::format("{}: {}", path, w);
            }
        }
    }
    deck.warnings.insert(deck.warnings.end(), state.warnings.begin(), state.warnings.end());
    deck.dependencies.insert(deck.dependencies.end(), state.dependencies.begin(), state.dependencies.end());
    if (nested) {
        deck.dependencies.push_back(path);
    }
    splice_included(deck, state, stack);
    stack.pop_back();
    return true;
}

}  // namespace

bool load_deck_file(const std::string& path, Deck& deck, std::string& error) {
    std::vector<std::string> stack;
    return load_deck_at(path, nullptr, stack, deck, error);
}

namespace {

using ImageMap = std::map<std::string, std::shared_ptr<const Image>>;

// Loads (or reuses) one image file; the same file used several times is decoded once.
std::shared_ptr<const Image> load_image_once(Deck& deck, ImageMap& loaded, const std::string& base_dir,
                                             const std::string& src, int line) {
    std::filesystem::path p(src);
    if (p.is_relative() && !base_dir.empty()) {
        p = std::filesystem::path(base_dir) / p;
    }
    const std::string resolved = p.lexically_normal().string();
    const ImageMap::const_iterator it = loaded.find(resolved);
    if (it != loaded.end()) {
        return it->second;
    }
    deck.dependencies.push_back(resolved);
    std::shared_ptr<Image> image = std::make_shared<Image>();
    std::string error;
    std::shared_ptr<const Image> result;
    if (image->load(resolved, error)) {
        result = image;
    } else {
        deck.warnings.push_back(std::format("line {}: image '{}': {}", line, src, error));
    }
    loaded.emplace(resolved, result);
    return result;
}

}  // namespace

void load_deck_themes(Deck& deck, const std::string& base_dir) {
    struct Loaded {
        std::string name;
        ThemeColors colors;
    };
    std::vector<Loaded> loaded;
    std::vector<std::string> files;
    ThemeColors fallback;
    builtin_theme_colors("default", fallback);
    std::vector<SlideSettings*> all;
    all.push_back(&deck.defaults);
    for (Slide& slide : deck.slides) {
        all.push_back(&slide.settings);
    }
    for (std::size_t i = 0; i < all.size(); ++i) {
        SlideSettings& s = *all[i];
        if (s.theme_loaded) {
            continue;  // inherited from an including deck, which found it already
        }
        bool found = false;
        for (const Loaded& l : loaded) {
            if (l.name == s.theme) {
                s.theme_colors = l.colors;
                found = true;
                break;
            }
        }
        if (!found) {
            Loaded l;
            l.name = s.theme;
            std::string error;
            if (!load_theme(s.theme, base_dir, l.colors, files, deck.warnings, error)) {
                deck.warnings.push_back(i == 0 ? std::format("deck header: theme: {}", error)
                                               : std::format("slide {}: theme: {}", i, error));
                l.colors = fallback;
            }
            s.theme_colors = l.colors;
            loaded.push_back(l);
        }
        s.theme_loaded = true;
    }
    for (const std::string& f : files) {
        bool known = false;
        for (const std::string& d : deck.dependencies) {
            known = known || d == f;
        }
        if (!known) {
            deck.dependencies.push_back(f);
        }
    }
}

namespace {

void make_settings_still(SlideSettings& s) {
    s.transition = "none";
    s.animation = "none";
    s.auto_step = 0.0;
    s.pulse_amount = 0.0;
    s.effect_speed = 0.0;
    s.fx_params[static_cast<std::size_t>(backdrop_slot(0))] = 0.0f;  // background speed
    s.fx_params[static_cast<std::size_t>(backdrop_slot(4))] = 0.0f;  // stars.clouds
}

}  // namespace

void make_still(Deck& deck) {
    deck.still = true;
    make_settings_still(deck.defaults);
    for (Slide& slide : deck.slides) {
        make_settings_still(slide.settings);
        for (EffectSection& section : slide.effect_sections) {
            section.speed = 0.0;
        }
        std::vector<Block> blocks;
        for (Block& b : slide.blocks) {
            if (b.kind == BlockKind::Crawl) {
                continue;  // the crawl's settings: its content stays, as ordinary blocks
            }
            b.crawl = false;
            if (b.kind == BlockKind::Marquee) {
                b.speed = 0.0;
            }
            blocks.push_back(std::move(b));
        }
        slide.blocks = std::move(blocks);
    }
}

void make_text(Deck& deck) {
    make_still(deck);
    deck.text = true;
    // No shader effects at all: no background effect, content effects, effect sections, pulses
    // or keys that change their properties. The theme's colours stay.
    std::vector<SlideSettings*> all;
    all.push_back(&deck.defaults);
    for (Slide& slide : deck.slides) {
        all.push_back(&slide.settings);
    }
    for (SlideSettings* s : all) {
        s->backdrop.clear();
        s->effects = 0;
        s->bindings.clear();
    }
    for (Slide& slide : deck.slides) {
        slide.effect_sections.clear();
        std::vector<Block> blocks;
        int steps = 0;
        for (Block& b : slide.blocks) {
            if (b.kind == BlockKind::Image || b.kind == BlockKind::Animation || b.kind == BlockKind::Scene) {
                continue;
            }
            b.fx = 0;
            b.pulse = 0;
            steps = std::max(steps, b.step);
            blocks.push_back(std::move(b));
        }
        slide.blocks = std::move(blocks);
        slide.steps = steps;
    }
}

void load_deck_images(Deck& deck, const std::string& base_dir) {
    ImageMap loaded;
    for (Slide& slide : deck.slides) {
        for (Block& b : slide.blocks) {
            if (b.kind == BlockKind::Image && !b.src.empty()) {
                b.image = load_image_once(deck, loaded, base_dir, b.src, b.source_line);
            } else if (b.kind == BlockKind::Scene && b.scene) {
                for (SceneElement& e : b.scene->elements) {
                    if (e.kind == ShapeKind::Image) {
                        e.image = load_image_once(deck, loaded, base_dir, e.src, e.source_line);
                    }
                }
                finish_scene_images(*b.scene);
            }
        }
    }
}

}  // namespace mds
