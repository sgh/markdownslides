#include "rich.hpp"

#include "pause.hpp"

#include "hash.hpp"
#include "scene.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace mds {

namespace {

// ---------------------------------------------------------------------------------------------
// Colours

struct Rgb {
    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
};

constexpr Rgb kFallbackFg{224.0, 226.0, 232.0};
constexpr Rgb kFallbackBg{19.0, 20.0, 26.0};

Rgb to_rgb(Color c, Rgb fallback) {
    int r = 0;
    int g = 0;
    int b = 0;
    if (c == kUnsetColor || !color_to_rgb(c, r, g, b)) {
        return fallback;
    }
    return Rgb{static_cast<double>(r), static_cast<double>(g), static_cast<double>(b)};
}

Rgb mix(Rgb a, Rgb b, double k) {
    return Rgb{a.r + (b.r - a.r) * k, a.g + (b.g - a.g) * k, a.b + (b.b - a.b) * k};
}

std::uint32_t pack(Rgb c, double alpha = 1.0) {
    const std::uint32_t r = static_cast<std::uint32_t>(std::clamp(std::lround(c.r), 0L, 255L));
    const std::uint32_t g = static_cast<std::uint32_t>(std::clamp(std::lround(c.g), 0L, 255L));
    const std::uint32_t b = static_cast<std::uint32_t>(std::clamp(std::lround(c.b), 0L, 255L));
    const std::uint32_t a = static_cast<std::uint32_t>(std::clamp(std::lround(alpha * 255.0), 0L, 255L));
    return r | (g << 8) | (b << 16) | (a << 24);
}

struct Palette {
    Rgb bg, text, h1, h2, h3, bullet, accent, quote, quote_bar, rule, dim, code_fg, code_bg, code_border,
        table_border, table_header, box_border, box_title, art, progress_on, progress_off, inline_code_fg,
        inline_code_bg;
};

Palette palette_for(const Theme& th) {
    Palette p;
    p.bg = to_rgb(th.base.bg, kFallbackBg);
    p.text = to_rgb(th.text.fg, kFallbackFg);
    const Rgb soft = mix(p.bg, p.text, 0.55);
    p.h1 = to_rgb(th.h1.fg, p.text);
    p.h2 = to_rgb(th.h2.fg, p.text);
    p.h3 = to_rgb(th.h3.fg, p.text);
    p.bullet = to_rgb(th.bullet.fg, p.h1);
    p.accent = to_rgb(th.accent.fg, p.h1);
    p.quote = to_rgb(th.quote.fg, p.text);
    p.quote_bar = to_rgb(th.quote_bar.fg, p.accent);
    p.rule = to_rgb(th.rule.fg, soft);
    p.dim = to_rgb(th.footer.fg, soft);
    p.code_fg = to_rgb(th.code.fg, p.text);
    // A code background equal to the slide's (or the default) would vanish: tint it.
    const Color code_bg = th.code.bg;
    p.code_bg = (code_bg == th.base.bg || code_bg == kDefaultColor) ? mix(p.bg, p.text, 0.08)
                                                                    : to_rgb(code_bg, mix(p.bg, p.text, 0.08));
    p.code_border = to_rgb(th.code_border.fg, soft);
    p.table_border = to_rgb(th.table_border.fg, soft);
    p.table_header = to_rgb(th.table_header.fg, p.h2);
    p.box_border = to_rgb(th.box_border.fg, p.accent);
    p.box_title = to_rgb(th.box_title.fg, p.accent);
    p.art = to_rgb(th.art.fg, p.text);
    p.progress_on = to_rgb(th.progress_on.fg, p.h1);
    p.progress_off = to_rgb(th.progress_off.fg, soft);
    p.inline_code_fg = to_rgb(th.inline_code.fg, p.code_fg);
    const Color icb = th.inline_code.bg;
    p.inline_code_bg = (icb == th.base.bg || icb == kDefaultColor) ? mix(p.bg, p.text, 0.12)
                                                                  : to_rgb(icb, mix(p.bg, p.text, 0.12));
    return p;
}

// ---------------------------------------------------------------------------------------------
// Sizes: everything scales with the slide height, so a slide looks the same at any resolution.

struct Sizes {
    double u = 8.0;  // 1 % of the slide height, times the zoom and the slide's font-size
    double title_u = 8.0;  // u for the slide's title (# and ##), which keeps its size on a slide shrunk to fit
    double body = 32.0;
    double h1 = 60.0;
    double h2 = 44.0;
    double h3 = 36.0;
    double code = 25.0;
    double table = 26.0;
    double small = 19.0;
    double gap = 24.0;  // between blocks
};

Sizes make_sizes(double height, double scale, bool title_slide) {
    Sizes s;
    s.u = height / 100.0 * scale;
    s.title_u = s.u;
    s.body = 4.0 * s.u;
    s.h1 = (title_slide ? 10.0 : 7.4) * s.u;
    s.h2 = 5.6 * s.u;
    s.h3 = 4.6 * s.u;
    s.code = 3.1 * s.u;
    s.table = 3.3 * s.u;
    s.small = 2.5 * s.u;
    s.gap = 3.0 * s.u;
    return s;
}

// ---------------------------------------------------------------------------------------------
// Text: shaping (font choice and advances), wrapping and emitting.

struct G {
    char32_t ch = U' ';
    int font = 0;
    double size = 0.0;
    Rgb color;
    double alpha = 1.0;
    std::uint8_t deco = 0;
    bool hl = false;  // drawn on a highlight pill (inline code, reverse video)
    Rgb hl_color;
    double adv = 0.0;
    double x = 0.0;   // pen position within the line
    std::uint8_t pulse = 0;  // {pulse} span number within its text
    std::uint16_t fx = 0;    // {flame} ... span: its content effects (Span::fx)
};

struct BaseStyle {
    FontRole role = FontRole::Sans;
    bool bold = false;
    bool italic = false;
    Rgb color;
    double alpha = 1.0;
};

struct TLine {
    std::vector<G> glyphs;
    double width = 0.0;
    double size = 0.0;  // largest glyph size
};

constexpr double kCodeScale = 0.92;  // monospace fonts look larger than the text around them

void shape_char(FontSet& fonts, std::vector<G>& out, char32_t ch, int base_font, double size, Rgb color, double alpha,
                std::uint8_t deco, bool hl, Rgb hl_color) {
    if (ch == kWideTail || ch == 0xFE0F || ch == 0x200D) {
        return;
    }
    G g;
    g.ch = ch;
    g.font = ch == U'\n' ? base_font : fonts.resolve(base_font, ch);
    g.size = size;
    g.color = color;
    g.alpha = alpha;
    g.deco = deco;
    g.hl = hl;
    g.hl_color = hl_color;
    g.adv = ch == U'\n' ? 0.0 : fonts.advance(g.font, ch) * size;
    if (!out.empty() && out.back().font == g.font && out.back().size == size) {
        out.back().adv += fonts.kerning(g.font, out.back().ch, ch) * size;
    }
    out.push_back(g);
}

std::vector<G> shape_spans(FontSet& fonts, const std::vector<Span>& spans, const BaseStyle& base, double size,
                           const Palette& pal) {
    std::vector<G> out;
    for (const Span& span : spans) {
        const bool bold = base.bold || (span.attr & kAttrBold) != 0;
        const bool italic = base.italic || (span.attr & kAttrItalic) != 0;
        const FontRole role = span.code ? FontRole::Mono : base.role;
        Rgb color = span.code ? pal.inline_code_fg : base.color;
        if (span.fg != kDefaultColor) {
            color = to_rgb(span.fg, color);
        }
        double alpha = base.alpha;
        if ((span.attr & kAttrDim) != 0) {
            alpha *= 0.6;
        }
        std::uint8_t deco = 0;
        if ((span.attr & kAttrUnderline) != 0) {
            deco |= proto::kDecoUnderline;
        }
        if ((span.attr & kAttrStrike) != 0) {
            deco |= proto::kDecoStrike;
        }
        bool hl = span.code;
        Rgb hl_color = pal.inline_code_bg;
        if ((span.attr & kAttrReverse) != 0) {
            hl = true;
            hl_color = color;
            color = pal.bg;
        }
        const double sz = span.code ? size * kCodeScale : size;
        const int font = FontSet::base_id(role, bold, italic);
        for (char32_t ch : span.text) {
            const std::size_t before = out.size();
            shape_char(fonts, out, ch, font, sz, color, alpha, deco, hl, hl_color);
            if (out.size() > before) {
                out.back().pulse = span.pulse;
                out.back().fx = span.fx;
            }
        }
    }
    return out;
}

// Greedy word wrapping. Highlighted runs get a little padding on either side.
std::vector<TLine> wrap(const std::vector<G>& glyphs, double max_w) {
    std::vector<TLine> lines;
    TLine cur;
    double x = 0.0;
    int last_space = -1;  // index in cur.glyphs
    for (std::size_t i = 0; i < glyphs.size(); ++i) {
        G g = glyphs[i];
        if (g.ch == U'\n') {
            lines.push_back(std::move(cur));
            cur = TLine{};
            x = 0.0;
            last_space = -1;
            continue;
        }
        if (cur.glyphs.empty() && g.ch == U' ' && !lines.empty()) {
            continue;  // no leading spaces on wrapped lines
        }
        const bool prev_hl = !cur.glyphs.empty() && cur.glyphs.back().hl;
        double pad = 0.0;
        if (g.hl && !prev_hl) {
            pad = 0.22 * g.size;
        } else if (!g.hl && prev_hl) {
            pad = 0.22 * cur.glyphs.back().size;
        }
        if (x + pad + g.adv > max_w && !cur.glyphs.empty() && g.ch != U' ') {
            TLine rest;
            if (last_space >= 0) {
                rest.glyphs.assign(cur.glyphs.begin() + last_space + 1, cur.glyphs.end());
                cur.glyphs.resize(static_cast<std::size_t>(last_space));
            }
            lines.push_back(std::move(cur));
            cur = TLine{};
            x = 0.0;
            if (!rest.glyphs.empty()) {
                const double shift = rest.glyphs.front().x;
                for (G& r : rest.glyphs) {
                    r.x -= shift;
                }
                cur.glyphs = std::move(rest.glyphs);
                x = cur.glyphs.back().x + cur.glyphs.back().adv;
            }
            last_space = -1;
            const bool now_prev_hl = !cur.glyphs.empty() && cur.glyphs.back().hl;
            pad = (g.hl && !now_prev_hl) || (!g.hl && now_prev_hl) ? 0.22 * g.size : 0.0;
            if (cur.glyphs.empty()) {
                pad = g.hl ? 0.22 * g.size : 0.0;
            }
        }
        x += pad;
        g.x = x;
        x += g.adv;
        if (g.ch == U' ') {
            last_space = static_cast<int>(cur.glyphs.size());
        }
        cur.glyphs.push_back(g);
    }
    if (!cur.glyphs.empty() || lines.empty()) {
        lines.push_back(std::move(cur));
    }
    for (TLine& l : lines) {
        while (!l.glyphs.empty() && l.glyphs.back().ch == U' ') {
            l.glyphs.pop_back();
        }
        l.width = 0.0;
        l.size = 0.0;
        for (const G& g : l.glyphs) {
            l.width = std::max(l.width, g.x + g.adv + (g.hl ? 0.22 * g.size : 0.0));
            l.size = std::max(l.size, g.size);
        }
    }
    return lines;
}

double lines_width(const std::vector<TLine>& lines) {
    double w = 0.0;
    for (const TLine& l : lines) {
        w = std::max(w, l.width);
    }
    return w;
}

// ---------------------------------------------------------------------------------------------
// Pieces: one block (or one list) laid out in its own coordinates: x from the piece's left edge,
// y from its top. They are stacked and aligned at the end.

struct POp {
    proto::DrawOp op;
    int step = 0;
    std::uint16_t fx = 0;  // from a {flame} ... span: content effects of its own (see RichLayout::add)
};

struct PPic {
    Graphic g;
    int step = 0;
};

struct Piece {
    double w = 0.0;
    double h = 0.0;
    std::vector<POp> ops;
    std::vector<PPic> pics;
    bool centred = false;     // always centred (headings, rules, pictures) unless align: left
    bool full_width = false;  // spans the whole slide (marquee)
    double fill = 0.0;        // ::: vfill: its weight (no content; takes a share of the spare height)
    bool list = false;
    int step = 0;             // build step of the piece's first block
};

proto::DrawOp rect_op(double x, double y, double w, double h, double radius, std::uint32_t fill,
                      std::uint32_t stroke = 0, double stroke_w = 0.0) {
    proto::DrawOp op;
    op.kind = proto::OpKind::Rect;
    op.x = static_cast<float>(x);
    op.y = static_cast<float>(y);
    op.w = static_cast<float>(w);
    op.h = static_cast<float>(h);
    op.radius = static_cast<float>(radius);
    op.fill = fill;
    op.stroke = stroke;
    op.stroke_w = static_cast<float>(stroke_w);
    return op;
}

bool same_run(const G& a, const G& b) {
    return a.font == b.font && a.size == b.size && a.color.r == b.color.r && a.color.g == b.color.g &&
           a.color.b == b.color.b && a.alpha == b.alpha && a.deco == b.deco && a.pulse == b.pulse && a.fx == b.fx;
}

// Emits one line: highlight pills first, then runs of glyphs that share font, size and colour.
void emit_line(std::vector<POp>& ops, const TLine& line, double x0, double baseline, int step) {
    const std::vector<G>& gs = line.glyphs;
    for (std::size_t i = 0; i < gs.size();) {
        if (!gs[i].hl) {
            ++i;
            continue;
        }
        std::size_t j = i;
        while (j < gs.size() && gs[j].hl) {
            ++j;
        }
        const double size = gs[i].size;
        const double left = gs[i].x - 0.18 * size;
        const double right = gs[j - 1].x + gs[j - 1].adv + 0.18 * size;
        ops.push_back(POp{rect_op(x0 + left, baseline - 0.92 * size, right - left, 1.22 * size, 0.24 * size,
                                  pack(gs[i].hl_color, gs[i].alpha)),
                          step});
        ops.back().op.pulse = gs[i].pulse;
        ops.back().fx = gs[i].fx;
        i = j;
    }
    for (std::size_t i = 0; i < gs.size();) {
        std::size_t j = i + 1;
        while (j < gs.size() && same_run(gs[i], gs[j])) {
            ++j;
        }
        proto::DrawOp op;
        op.kind = proto::OpKind::Text;
        op.font = static_cast<std::uint8_t>(gs[i].font);
        op.size = static_cast<float>(gs[i].size);
        op.color = pack(gs[i].color, gs[i].alpha);
        op.deco = gs[i].deco;
        op.pulse = gs[i].pulse;
        op.x = static_cast<float>(x0 + gs[i].x);
        op.y = static_cast<float>(baseline);
        op.w = static_cast<float>(gs[j - 1].x + gs[j - 1].adv - gs[i].x);
        bool visible = op.deco != 0;
        for (std::size_t k = i; k < j; ++k) {
            op.text.push_back(gs[k].ch);
            op.xs.push_back(static_cast<float>(gs[k].x - gs[i].x));
            visible = visible || gs[k].ch != U' ';
        }
        if (visible) {
            ops.push_back(POp{std::move(op), step, gs[i].fx});
        }
        i = j;
    }
}

constexpr double kLineHeight = 1.32;  // times the font size
constexpr double kAscent = 0.98;      // baseline below the line top, times the font size

// Emits lines from `y`; `centre_w` > 0 centres each line within that width. Returns the new y.
double emit_lines(std::vector<POp>& ops, const std::vector<TLine>& lines, double x0, double y, double centre_w,
                  int step, double line_height = kLineHeight) {
    for (const TLine& l : lines) {
        const double size = l.size > 0.0 ? l.size : 1.0;
        const double x = centre_w > 0.0 ? x0 + (centre_w - l.width) * 0.5 : x0;
        emit_line(ops, l, x, y + kAscent * size, step);
        y += line_height * size;
    }
    return y;
}

int resolve_dimension(const Dimension& d, double whole, double unit) {
    return static_cast<int>(d.percent ? whole * d.value / 100.0 : d.value * unit);
}

// ---------------------------------------------------------------------------------------------
bool is_digit(char32_t c) {
    return c >= U'0' && c <= U'9';
}

// A separator between groups of three digits: "2 133", "2,133".
bool is_digit_group_separator(char32_t c) {
    return c == U' ' || c == U',' || c == U'\u00A0' || c == U'\u202F' || c == U'\u2009';
}

// The numbers in `text` at `p` (0 to 1) of their value, written as they are: grouped the same,
// with as many decimals, and as wide (leading digits that are not there yet are figure spaces,
// so the text does not shift while it counts).
std::u32string counted_text(std::u32string_view text, double p) {
    std::u32string out;
    const std::size_t n = text.size();
    std::size_t i = 0;
    while (i < n) {
        if (!is_digit(text[i])) {
            out.push_back(text[i]);
            ++i;
            continue;
        }
        // The whole part: digits, and separators followed by exactly three digits.
        std::size_t j = i;
        while (j < n) {
            if (is_digit(text[j])) {
                ++j;
                continue;
            }
            if (is_digit_group_separator(text[j]) && j + 3 < n + 0 && is_digit(text[j + 1]) && is_digit(text[j + 2]) &&
                is_digit(text[j + 3]) && (j + 4 >= n || !is_digit(text[j + 4]))) {
                ++j;
                continue;
            }
            break;
        }
        std::size_t end = j;
        int decimals = 0;
        if (j + 1 < n && text[j] == U'.' && is_digit(text[j + 1])) {
            end = j + 1;
            while (end < n && is_digit(text[end])) {
                ++end;
                ++decimals;
            }
        }
        double value = 0.0;
        double scale = 1.0;
        for (std::size_t k = i; k < end; ++k) {
            if (k < j && is_digit(text[k])) {
                value = value * 10.0 + static_cast<double>(text[k] - U'0');
            } else if (k > j) {
                scale /= 10.0;
                value += static_cast<double>(text[k] - U'0') * scale;
            }
        }
        const std::string shown = std::format("{:.{}f}", value * p, decimals);
        const std::size_t dot = shown.find('.');
        const std::string whole = shown.substr(0, dot);
        // The whole part, from its last digit back: the count's digits, then figure spaces.
        std::u32string part;
        std::size_t left = whole.size();
        for (std::size_t k = j; k > i; --k) {
            const char32_t c = text[k - 1];
            if (is_digit(c)) {
                part.push_back(left > 0 ? static_cast<char32_t>(whole[--left]) : U'\u2007');
            } else {
                part.push_back(left > 0 ? c : (c == U',' ? U'\u2008' : c));
            }
        }
        std::reverse(part.begin(), part.end());
        out += part;
        if (decimals > 0) {
            out.push_back(U'.');
            for (std::size_t k = dot + 1; k < shown.size(); ++k) {
                out.push_back(static_cast<char32_t>(shown[k]));
            }
        }
        i = end;
    }
    return out;
}

// The layout of one slide's blocks.

class RichLayout {
public:
    RichLayout(FontSet& fonts, const Theme& theme, const Palette& pal, const SlideSettings& settings, const Sizes& sz,
               double content_w, double full_w, double area_h, double t, double auto_pic_h)
        : fonts_(fonts), th_(theme), pal_(pal), st_(settings), sz_(sz), cw_(content_w), full_w_(full_w),
          area_h_(area_h), t_(t), auto_pic_h_(auto_pic_h) {}

    void add(const Block& b);
    std::vector<Piece>& pieces() { return pieces_; }
    // Paused `since` seconds ago (see render_rich); live() then means still settling.
    void set_pause(double since) { pause_since_ = since; }
    [[nodiscard]] bool live() const { return pause_since_ >= 0.0 ? settling_ : live_; }
    // Seconds until a frame animation shows its next frame (0: it keeps changing; -1: none).
    [[nodiscard]] double next_change() const { return pause_since_ >= 0.0 ? (settling_ ? 0.0 : -1.0) : next_change_; }
    [[nodiscard]] int auto_pictures() const { return auto_pics_; }
    [[nodiscard]] double gap_before(std::size_t i) const { return gaps_[i]; }
    void set_count(const RichCount& count) { count_ = count; }
    // A {count} span has not reached its number yet.
    [[nodiscard]] bool counting() const { return counting_; }

private:
    Piece& new_piece(const Block& b, double gap) {
        // A fill replaces the gaps on both of its sides.
        const bool after_fill = !pieces_.empty() && pieces_.back().fill > 0.0;
        pieces_.push_back(Piece{});
        pieces_.back().step = b.step;
        block_step_ = b.step;
        gaps_.push_back(pieces_.size() == 1 || after_fill || b.kind == BlockKind::Fill ? 0.0 : gap);
        return pieces_.back();
    }
    [[nodiscard]] bool centre_lines() const { return st_.align == Align::Center; }
    BaseStyle text_style() const {
        BaseStyle s;
        s.color = pal_.text;
        return s;
    }
    std::vector<TLine> text_lines(std::u32string_view text, const BaseStyle& style, double size, double width) {
        std::vector<Span> spans = parse_inline(text);
        count_spans(spans);
        return wrap(shape_spans(fonts_, spans, style, size, pal_), width);
    }
    // {count} spans of a block that just appeared: their numbers as far as the count has got.
    void count_spans(std::vector<Span>& spans) {
        if (block_step_ < count_.from_step) {
            return;
        }
        const double x = std::clamp(count_.elapsed / kCountTime, 0.0, 1.0);
        const double p = 1.0 - (1.0 - x) * (1.0 - x) * (1.0 - x);  // fast, then settling on the number
        if (p >= 1.0) {
            return;
        }
        // One {count} may be several spans ({rainbow} gives every character a colour of its own):
        // its numbers are counted whole, then shared out again character by character.
        std::size_t i = 0;
        while (i < spans.size()) {
            if (spans[i].count == 0) {
                ++i;
                continue;
            }
            std::size_t end = i;
            std::u32string whole;
            while (end < spans.size() && spans[end].count == spans[i].count) {
                whole += spans[end].text;
                ++end;
            }
            const std::u32string counted = counted_text(whole, p);
            if (counted.size() == whole.size()) {
                std::size_t at = 0;
                for (std::size_t k = i; k < end; ++k) {
                    spans[k].text = counted.substr(at, spans[k].text.size());
                    at += spans[k].text.size();
                }
            } else {
                spans[i].text = counted;  // not as long: the first span's style for all of it
                for (std::size_t k = i + 1; k < end; ++k) {
                    spans[k].text.clear();
                }
            }
            counting_ = true;
            i = end;
        }
    }
    // Lays out text lines into a piece: centred lines take the full width.
    void put_lines(Piece& p, const std::vector<TLine>& lines, double x, int step) {
        const double centre_w = centre_lines() ? cw_ - x : 0.0;
        p.h = emit_lines(p.ops, lines, x, p.h, centre_w, step);
        p.w = std::max(p.w, centre_lines() ? cw_ : x + lines_width(lines));
    }

    void add_heading(const Block& b);
    void add_paragraph(const Block& b);
    void add_list_item(const Block& b);
    void add_quote(const Block& b);
    void add_code(const Block& b);
    void add_rule(const Block& b);
    void add_table(const Block& b);
    void add_mono_lines(const Block& b, const std::vector<std::u32string>& lines, Rgb color, double gap);
    void add_art(const Block& b);
    void add_animation(const Block& b);
    void add_marquee(const Block& b);
    void add_crawl(const Block& b);
    void add_fill(const Block& b);

public:
    // The slide's crawl, if it has one: layer pixels per second, tilt in degrees, loop.
    double crawl_speed = 0.0;
    double crawl_tilt = 60.0;
    bool crawl_loop = false;
    Color crawl_color = kDefaultColor;  // the crawl's text colour (default: the theme's)
    std::vector<proto::Marquee> marquees;  // the slide's marquees, in order (ops refer to them)
    // Inline effects ({flame}...{/}): text in such a span is drawn in an effect group of its own,
    // after the slide's ::: effect sections (section_count of them): the effects of the section it
    // is in (0: the slide's) plus the span's. One entry per such pair, in order.
    std::size_t section_count = 0;
    bool inline_fx = true;  // false: spans' effects are ignored (a text-only deck)
    std::vector<int> inline_bases;
    std::vector<std::uint16_t> inline_effects;

private:
    // The effect group for text of a {flame}... span (`effects`) in section `base`.
    std::uint8_t inline_group(int base, std::uint16_t effects) {
        for (std::size_t i = 0; i < inline_bases.size(); ++i) {
            if (inline_bases[i] == base && inline_effects[i] == effects) {
                return static_cast<std::uint8_t>(section_count + i + 1);
            }
        }
        if (section_count + inline_bases.size() >= 255) {
            return static_cast<std::uint8_t>(base);  // no more groups: the section's effects only
        }
        inline_bases.push_back(base);
        inline_effects.push_back(effects);
        return static_cast<std::uint8_t>(section_count + inline_bases.size());
    }
    void add_box(const Block& b);
    void add_picture(const Block& b, Graphic::Kind kind, double natural_w, double natural_h, bool enlarge);
    void add_image(const Block& b);
    void add_scene(const Block& b);

    FontSet& fonts_;
    const Theme& th_;
    const Palette& pal_;
    const SlideSettings& st_;
    const Sizes& sz_;
    double cw_;
    double full_w_;
    double area_h_;
    double t_;
    double pause_since_ = -1.0;
    bool settling_ = false;
    // The time an animated block shows: the slide's, or when paused, on its way back to the start
    // of its cycle (`period` seconds, 0 = none).
    double block_time(double period) {
        if (pause_since_ < 0.0) {
            return t_;
        }
        bool moving = false;
        const double v = paused_clock(t_, pause_since_, period, 1.0, moving);
        settling_ = settling_ || moving;
        return v;
    }
    double auto_pic_h_;  // height for automatically sized pictures; 0 while measuring
    RichCount count_;
    int block_step_ = 0;     // build step of the block being laid out
    bool counting_ = false;
    std::vector<Piece> pieces_;
    std::vector<double> gaps_;
    bool live_ = false;
    double next_change_ = -1.0;
    int auto_pics_ = 0;
    bool in_list_ = false;
    bool prev_heading_ = false;
    std::uint32_t blocks_ = 0;  // blocks laid out so far (makes {pulse} groups unique per block)
};

bool is_list_kind(BlockKind k) {
    return k == BlockKind::Bullet || k == BlockKind::Numbered;
}

void RichLayout::add(const Block& b) {
    const std::size_t first_piece = pieces_.empty() ? 0 : pieces_.size() - 1;
    const std::size_t first_op = pieces_.empty() ? 0 : pieces_.back().ops.size();
    if (!is_list_kind(b.kind)) {
        in_list_ = false;
    }
    switch (b.kind) {
        case BlockKind::Heading: add_heading(b); break;
        case BlockKind::Paragraph: add_paragraph(b); break;
        case BlockKind::Bullet:
        case BlockKind::Numbered: add_list_item(b); break;
        case BlockKind::Quote: add_quote(b); break;
        case BlockKind::Code: add_code(b); break;
        case BlockKind::Rule: add_rule(b); break;
        case BlockKind::Table: add_table(b); break;
        case BlockKind::Art: add_art(b); break;
        case BlockKind::Animation: add_animation(b); break;
        case BlockKind::Marquee: add_marquee(b); break;
        case BlockKind::Crawl: add_crawl(b); break;
        case BlockKind::Fill: add_fill(b); break;
        case BlockKind::Box: add_box(b); break;
        case BlockKind::Image: add_image(b); break;
        case BlockKind::Scene: add_scene(b); break;
    }
    prev_heading_ = b.kind == BlockKind::Heading;
    // Pulse groups of what this block added: a ::: pulse section pulses as a whole (text, bullets,
    // panels); otherwise each {pulse} span on its own. Ops hold the span's number until here.
    ++blocks_;
    for (std::size_t pi = first_piece; pi < pieces_.size(); ++pi) {
        std::vector<POp>& ops = pieces_[pi].ops;
        for (std::size_t k = pi == first_piece ? first_op : 0; k < ops.size(); ++k) {
            ops[k].op.fx_group = static_cast<std::uint8_t>(b.fx);  // its ::: effect section, if any
            if (ops[k].fx != 0 && inline_fx) {
                ops[k].op.fx_group = inline_group(b.fx, ops[k].fx);
            }
            std::uint32_t& g = ops[k].op.pulse;
            if (b.pulse != 0) {
                g = (1u << 24) | static_cast<std::uint32_t>(b.pulse);
            } else if (g != 0) {
                g = (blocks_ << 8) | g;
            }
        }
    }
}

void RichLayout::add_heading(const Block& b) {
    const double size = b.level == 1 ? sz_.h1 : b.level == 2 ? sz_.h2 : sz_.h3;
    Piece& p = new_piece(b, pieces_.empty() ? 0.0 : sz_.gap * 1.3);
    p.centred = st_.align != Align::Left;
    BaseStyle style;
    style.bold = true;
    style.color = b.level == 1 ? pal_.h1 : b.level == 2 ? pal_.h2 : pal_.h3;
    const std::vector<TLine> lines = text_lines(b.text, style, size, cw_);
    const double w = lines_width(lines);
    p.h = emit_lines(p.ops, lines, 0.0, 0.0, w, b.step, 1.15);
    p.w = w;
    if (b.level <= 2) {
        // A short accent bar under the heading.
        const double bar_w = std::min(w, (b.level == 1 ? 9.0 : 6.0) * sz_.title_u);
        const double bar_h = (b.level == 1 ? 0.55 : 0.4) * sz_.title_u;
        const double x = st_.align == Align::Left ? 0.0 : (w - bar_w) * 0.5;
        p.h += 0.9 * sz_.title_u;
        p.ops.push_back(POp{rect_op(x, p.h, bar_w, bar_h, bar_h * 0.5, pack(b.level == 1 ? pal_.accent : pal_.rule)),
                            b.step});
        p.h += bar_h;
    }
}

void RichLayout::add_paragraph(const Block& b) {
    Piece& p = new_piece(b, prev_heading_ ? sz_.gap * 1.2 : sz_.gap);
    put_lines(p, text_lines(b.text, text_style(), sz_.body, cw_), 0.0, b.step);
}

void RichLayout::add_list_item(const Block& b) {
    const double size = sz_.body;
    Piece* p = nullptr;
    if (in_list_ && !pieces_.empty() && pieces_.back().list) {
        p = &pieces_.back();
        p->h += 0.35 * size;
    } else {
        p = &new_piece(b, prev_heading_ ? sz_.gap * 1.2 : sz_.gap);
        p->list = true;
        in_list_ = true;
    }
    const double indent = b.level * 1.5 * size;
    const double marker_w = (b.kind == BlockKind::Numbered ? 1.6 : 1.15) * size;
    const double text_x = indent + marker_w;
    const std::vector<TLine> lines = text_lines(b.text, text_style(), size, std::max(8.0 * sz_.u, cw_ - text_x));
    const double top = p->h;
    const double baseline = top + kAscent * size;
    if (b.kind == BlockKind::Bullet) {
        const double cy = baseline - 0.33 * size;
        const std::uint32_t c = pack(pal_.bullet);
        switch (b.level % 4) {
            case 0: {
                const double d = 0.36 * size;
                p->ops.push_back(POp{rect_op(indent + 0.15 * size, cy - d * 0.5, d, d, d * 0.5, c), b.step});
                break;
            }
            case 1: {
                const double d = 0.34 * size;
                p->ops.push_back(POp{rect_op(indent + 0.15 * size, cy - d * 0.5, d, d, d * 0.5, 0, c, 0.07 * size), b.step});
                break;
            }
            case 2: {
                const double d = 0.28 * size;
                p->ops.push_back(POp{rect_op(indent + 0.18 * size, cy - d * 0.5, d, d, d * 0.2, c), b.step});
                break;
            }
            default: {
                p->ops.push_back(POp{rect_op(indent + 0.12 * size, cy - 0.04 * size, 0.42 * size, 0.08 * size, 0.04 * size, c), b.step});
                break;
            }
        }
    } else {
        BaseStyle s;
        s.bold = true;
        s.color = pal_.bullet;
        std::vector<TLine> num = wrap(shape_spans(fonts_, {Span{utf8_decode(std::format("{}.", b.number)), 0, kDefaultColor, false}}, s, size, pal_), 1e9);
        const double right = indent + marker_w - 0.4 * size;
        emit_line(p->ops, num.front(), right - num.front().width, baseline, b.step);
    }
    p->h = emit_lines(p->ops, lines, text_x, top, 0.0, b.step);
    p->w = std::max(p->w, text_x + lines_width(lines));
}

void RichLayout::add_quote(const Block& b) {
    Piece& p = new_piece(b, sz_.gap);
    BaseStyle s = text_style();
    s.italic = true;
    s.color = pal_.quote;
    const double size = sz_.body * 1.05;
    const double bar_w = 0.3 * sz_.u * 1.6;
    const double text_x = bar_w + 1.0 * size;
    double w = 0.0;
    for (std::size_t i = 0; i < b.lines.size(); ++i) {
        if (i > 0) {
            p.h += 0.5 * size;
        }
        const std::vector<TLine> lines = text_lines(b.lines[i], s, size, cw_ - text_x);
        p.h = emit_lines(p.ops, lines, text_x, p.h, 0.0, b.step);
        w = std::max(w, lines_width(lines));
    }
    p.ops.insert(p.ops.begin(), POp{rect_op(0.0, 0.1 * size, bar_w, p.h - 0.2 * size, bar_w * 0.5, pack(pal_.quote_bar)), b.step});
    p.w = text_x + w;
}

void RichLayout::add_code(const Block& b) {
    Piece& p = new_piece(b, sz_.gap);
    const double pad_x = 1.7 * sz_.u;
    const double pad_y = 1.4 * sz_.u;
    // Shape every line at the nominal size, then shrink the font if the widest line overflows.
    double size = sz_.code;
    std::vector<std::vector<G>> rows;
    double natural = 0.0;
    for (int attempt = 0; attempt < 2; ++attempt) {
        rows.clear();
        natural = 0.0;
        for (const std::u32string& line : b.lines) {
            std::vector<G> gs;
            for (const Cell& c : highlight_code_line(line, b.lang, th_)) {
                const int font = FontSet::base_id(FontRole::Mono, (c.style.attr & kAttrBold) != 0,
                                                  (c.style.attr & kAttrItalic) != 0);
                shape_char(fonts_, gs, c.ch, font, size, to_rgb(c.style.fg, pal_.code_fg), 1.0, 0, false, Rgb{});
            }
            double x = 0.0;
            for (G& g : gs) {
                g.x = x;
                x += g.adv;
            }
            natural = std::max(natural, x);
            rows.push_back(std::move(gs));
        }
        const double room = cw_ - 2.0 * pad_x;
        if (natural <= room || attempt == 1) {
            break;
        }
        size = std::max(sz_.code * 0.55, size * room / natural);
    }
    const double line_h = 1.4 * size;
    const double label_size = sz_.small * 0.8;
    const double inner_w = std::min(cw_ - 2.0 * pad_x, std::max(natural, 18.0 * sz_.u));
    const double panel_w = inner_w + 2.0 * pad_x;
    const double panel_h = static_cast<double>(rows.size()) * line_h + 2.0 * pad_y;
    p.ops.push_back(POp{rect_op(0.0, 0.0, panel_w, panel_h, 1.2 * sz_.u, pack(pal_.code_bg), pack(pal_.code_border, 0.35),
                                std::max(1.0, 0.12 * sz_.u)),
                        b.step});
    if (!b.lang.empty()) {
        BaseStyle s;
        s.bold = true;
        s.color = pal_.dim;
        std::u32string label;
        for (char ch : b.lang) {
            label.push_back(static_cast<char32_t>(ch >= 'a' && ch <= 'z' ? ch - 32 : ch));
        }
        const std::vector<TLine> l = wrap(shape_spans(fonts_, {Span{label, 0, kDefaultColor, false}}, s, label_size, pal_), 1e9);
        emit_line(p.ops, l.front(), panel_w - pad_x * 0.8 - l.front().width, pad_y * 0.55 + label_size * 0.8, b.step);
    }
    double y = pad_y;
    for (const std::vector<G>& gs : rows) {
        TLine l;
        for (const G& g : gs) {
            if (g.x + g.adv <= inner_w + 0.5) {
                l.glyphs.push_back(g);
            }
        }
        emit_line(p.ops, l, pad_x, y + 1.05 * size, b.step);
        y += line_h;
    }
    p.w = panel_w;
    p.h = panel_h;
}

void RichLayout::add_rule(const Block& b) {
    Piece& p = new_piece(b, sz_.gap);
    p.centred = true;
    const double w = cw_ * 0.6;
    const double h = std::max(1.0, 0.22 * sz_.u);
    p.ops.push_back(POp{rect_op(0.0, sz_.u, w, h, h * 0.5, pack(pal_.rule, 0.8)), b.step});
    p.w = w;
    p.h = h + 2.0 * sz_.u;
}

void RichLayout::add_table(const Block& b) {
    std::vector<std::vector<std::u32string>> rows;
    bool header = false;
    for (const std::u32string& line : b.lines) {
        if (table_row_is_separator(line)) {
            header = header || rows.size() == 1;
            continue;
        }
        rows.push_back(table_row_cells(line));
    }
    std::size_t ncols = 0;
    for (const auto& r : rows) {
        ncols = std::max(ncols, r.size());
    }
    if (ncols == 0) {
        return;
    }
    Piece& p = new_piece(b, sz_.gap);
    const double size = sz_.table;
    const double pad_x = 1.3 * sz_.u;
    const double pad_y = 0.75 * sz_.u;
    BaseStyle head = text_style();
    head.bold = true;
    head.color = pal_.table_header;
    // Natural column widths (single line), then shrink the widest columns to fit.
    std::vector<double> widths(ncols, 3.0 * sz_.u);
    for (std::size_t r = 0; r < rows.size(); ++r) {
        for (std::size_t c = 0; c < rows[r].size(); ++c) {
            const BaseStyle& s = (r == 0 && header) ? head : text_style();
            widths[c] = std::max(widths[c], lines_width(text_lines(rows[r][c], s, size, 1e9)));
        }
    }
    const double room = cw_ - static_cast<double>(ncols) * 2.0 * pad_x;
    for (int guard = 0; guard < 200; ++guard) {
        double total = 0.0;
        std::size_t widest = 0;
        for (std::size_t c = 0; c < ncols; ++c) {
            total += widths[c];
            widest = widths[c] > widths[widest] ? c : widest;
        }
        if (total <= room || widths[widest] <= 6.0 * sz_.u) {
            break;
        }
        widths[widest] = std::max(6.0 * sz_.u, widths[widest] - std::max(1.0, (total - room) * 0.5));
    }
    double table_w = 0.0;
    for (double w : widths) {
        table_w += w + 2.0 * pad_x;
    }
    const double radius = 1.0 * sz_.u;
    const double line_w = std::max(1.0, 0.12 * sz_.u);
    std::vector<POp> cells;
    std::vector<double> row_tops;
    double y = 0.0;
    double header_h = 0.0;
    for (std::size_t r = 0; r < rows.size(); ++r) {
        row_tops.push_back(y);
        double x = 0.0;
        double row_h = 0.0;
        std::vector<std::vector<TLine>> laid;
        for (std::size_t c = 0; c < ncols; ++c) {
            const std::u32string text = c < rows[r].size() ? rows[r][c] : std::u32string{};
            const BaseStyle& s = (r == 0 && header) ? head : text_style();
            laid.push_back(text_lines(text, s, size, widths[c]));
            row_h = std::max(row_h, static_cast<double>(laid.back().size()) * kLineHeight * size);
        }
        for (std::size_t c = 0; c < ncols; ++c) {
            emit_lines(cells, laid[c], x + pad_x, y + pad_y, 0.0, b.step);
            x += widths[c] + 2.0 * pad_x;
        }
        y += row_h + 2.0 * pad_y;
        if (r == 0 && header) {
            header_h = y;
        }
    }
    // Frame, header band and row separators, then the text.
    p.ops.push_back(POp{rect_op(0.0, 0.0, table_w, y, radius, pack(pal_.text, 0.035)), b.step});
    if (header_h > 0.0) {
        p.ops.push_back(POp{rect_op(0.0, 0.0, table_w, header_h, radius, pack(pal_.code_bg)), b.step});
        p.ops.push_back(POp{rect_op(0.0, header_h * 0.5, table_w, header_h * 0.5, 0.0, pack(pal_.code_bg)), b.step});
        p.ops.push_back(POp{rect_op(0.0, header_h - line_w, table_w, line_w * 1.5, 0.0, pack(pal_.accent, 0.8)), b.step});
    }
    for (std::size_t r = 1; r < row_tops.size(); ++r) {
        if (header && r == 1) {
            continue;
        }
        p.ops.push_back(POp{rect_op(pad_x * 0.5, row_tops[r] - line_w * 0.5, table_w - pad_x, line_w, 0.0, pack(pal_.table_border, 0.45)),
                            b.step});
    }
    p.ops.push_back(POp{rect_op(0.0, 0.0, table_w, y, radius, 0, pack(pal_.table_border, 0.6), line_w), b.step});
    for (POp& op : cells) {
        p.ops.push_back(std::move(op));
    }
    p.w = table_w;
    p.h = y;
}

// ASCII art and frame animations: monospaced, shrunk to fit, centred as a unit.
void RichLayout::add_mono_lines(const Block& b, const std::vector<std::u32string>& lines, Rgb color, double gap) {
    Piece& p = new_piece(b, gap);
    p.centred = st_.align != Align::Left;
    double size = sz_.code * 1.1;
    BaseStyle s;
    s.role = FontRole::Mono;
    s.color = color;
    std::vector<TLine> laid;
    for (int attempt = 0; attempt < 2; ++attempt) {
        laid.clear();
        for (const std::u32string& l : lines) {
            std::vector<TLine> one = wrap(shape_spans(fonts_, verbatim(l), s, size, pal_), 1e9);
            laid.push_back(one.empty() ? TLine{} : one.front());
        }
        const double w = lines_width(laid);
        if (w <= cw_ || attempt == 1) {
            break;
        }
        size *= cw_ / w;
    }
    p.h = emit_lines(p.ops, laid, 0.0, 0.0, 0.0, b.step, 1.18);
    p.w = lines_width(laid);
}

void RichLayout::add_art(const Block& b) {
    add_mono_lines(b, b.lines, b.color != kDefaultColor ? to_rgb(b.color, pal_.art) : pal_.art, sz_.gap);
}

void RichLayout::add_animation(const Block& b) {
    if (b.frames.empty()) {
        return;
    }
    const long n = static_cast<long>(b.frames.size());
    const double t = block_time(b.loop && b.fps > 0.0 ? static_cast<double>(n) / b.fps : 0.0);
    const long f = static_cast<long>(std::floor(t * b.fps + 1e-6));
    const long idx = b.loop ? f % n : std::min(f, n - 1);
    if (n > 1 && (b.loop || f < n - 1)) {
        live_ = true;
        // Its next frame: the slide need not be laid out again before then.
        const double flip = pause_since_ < 0.0 && b.fps > 0.0 ? (static_cast<double>(f + 1) / b.fps - t) : 0.0;
        next_change_ = next_change_ < 0.0 ? std::max(0.0, flip) : std::min(next_change_, std::max(0.0, flip));
    }
    // Pad to the tallest frame so the block keeps its size while it plays.
    std::vector<std::u32string> lines = b.frames[static_cast<std::size_t>(idx)];
    std::size_t height = 0;
    for (const auto& fr : b.frames) {
        height = std::max(height, fr.size());
    }
    lines.resize(height);
    add_mono_lines(b, lines, b.color != kDefaultColor ? to_rgb(b.color, pal_.art) : pal_.art, sz_.gap);
}

void RichLayout::add_marquee(const Block& b) {
    Piece& p = new_piece(b, sz_.gap);
    p.full_width = true;
    BaseStyle s;
    s.bold = true;
    s.color = b.color != kDefaultColor ? to_rgb(b.color, pal_.accent) : pal_.accent;
    const double size = sz_.body * 1.15 * b.size;
    const std::vector<TLine> one = wrap(shape_spans(fonts_, parse_inline(b.text), s, size, pal_), 1e9);
    if (one.empty() || one.front().glyphs.empty()) {
        return;
    }
    const TLine& line = one.front();
    const double gap = std::max(full_w_ * 0.25, 4.0 * size);
    const double period = line.width + gap;
    // Laid out once, with enough copies to cover the slide plus one period; the viewer scrolls
    // them at its own frame rate (re-rendering it here at the server's rate made it jerky).
    const std::size_t first = p.ops.size();
    for (double x = 0.0; x < full_w_ + period; x += period) {
        emit_line(p.ops, line, x, kAscent * size, b.step);
    }
    if (marquees.size() < 255) {
        proto::Marquee m;
        m.speed = static_cast<float>(b.speed * 0.55 * size);
        m.period = static_cast<float>(period);
        marquees.push_back(m);
        for (std::size_t k = first; k < p.ops.size(); ++k) {
            p.ops[k].op.marquee = static_cast<std::uint8_t>(marquees.size());
        }
    }
    p.w = full_w_;
    p.h = kLineHeight * size;
}

// ::: vfill: no content, only a share of the spare height (see render_rich).
void RichLayout::add_fill(const Block& b) {
    Piece& p = new_piece(b, 0.0);
    p.fill = std::max(1e-6, b.fill);  // weight 0 still counts as a fill (no gaps beside it)
    p.full_width = true;
}

// The start of a ::: crawl section: only its settings. Its content follows as ordinary blocks,
// which render_rich lays out in a column of their own.
void RichLayout::add_crawl(const Block& b) {
    crawl_speed = b.speed * kLineHeight * sz_.body;
    crawl_tilt = b.tilt;
    crawl_loop = b.loop;
    crawl_color = b.color;
}

void RichLayout::add_box(const Block& b) {
    Piece& p = new_piece(b, sz_.gap);
    const double pad = 2.0 * sz_.u;
    const double size = sz_.body * 0.95;
    BaseStyle title_style;
    title_style.bold = true;
    title_style.color = pal_.box_title;
    // Natural width: the longest paragraph on one line, capped to the content width.
    double natural = 0.0;
    if (!b.text.empty()) {
        natural = lines_width(text_lines(b.text, title_style, size, 1e9));
    }
    for (const std::u32string& para : b.lines) {
        natural = std::max(natural, lines_width(text_lines(para, text_style(), size, 1e9)));
    }
    const double inner = std::min(natural, cw_ - 2.0 * pad);
    std::vector<POp> text;
    double y = pad;
    if (!b.text.empty()) {
        y = emit_lines(text, text_lines(b.text, title_style, size, inner), pad, y, 0.0, b.step) + 0.3 * size;
    }
    for (std::size_t i = 0; i < b.lines.size(); ++i) {
        if (i > 0) {
            y += 0.5 * size;
        }
        y = emit_lines(text, text_lines(b.lines[i], text_style(), size, inner), pad, y, 0.0, b.step);
    }
    const double box_w = inner + 2.0 * pad;
    const double box_h = y + pad * 0.8;
    p.ops.push_back(POp{rect_op(0.0, 0.0, box_w, box_h, 1.4 * sz_.u, pack(pal_.box_border, 0.09), pack(pal_.box_border, 0.85),
                                std::max(1.0, 0.2 * sz_.u)),
                        b.step});
    for (POp& op : text) {
        p.ops.push_back(std::move(op));
    }
    p.w = box_w;
    p.h = box_h;
}

void RichLayout::add_picture(const Block& b, Graphic::Kind kind, double natural_w, double natural_h, bool enlarge) {
    const bool sized = b.width.value > 0 || b.height.value > 0;
    if (!sized && !b.full_width) {
        ++auto_pics_;  // shares the height left over (a full-width scene's comes from its width)
    }
    Piece& p = new_piece(b, sz_.gap);
    p.centred = st_.align != Align::Left;
    p.full_width = b.full_width;  // from the slide's left edge (and filling it, if tall enough)
    double max_w = b.full_width ? full_w_ : cw_;
    double max_h = sized || b.full_width ? area_h_ : auto_pic_h_;
    if (b.width.value > 0) {
        max_w = std::min(full_w_, static_cast<double>(resolve_dimension(b.width, cw_, 0.55 * sz_.body)));
        if (b.height.value == 0) {
            max_h = area_h_;
        }
    }
    if (b.height.value > 0) {
        max_h = std::min(area_h_, static_cast<double>(resolve_dimension(b.height, area_h_, 1.2 * sz_.body)));
    }
    double scale = std::min(max_w / std::max(1.0, natural_w), max_h / std::max(1.0, natural_h));
    if (!sized && !enlarge) {
        scale = std::min(scale, 3.0);
    }
    const double w = std::max(0.0, natural_w * scale);
    const double h = std::max(0.0, natural_h * scale);
    if (h >= 1.0 && w >= 1.0) {
        Graphic g;
        g.kind = kind;
        g.block = &b;
        g.x = 0.0;
        g.y = 0.0;
        g.w = w;
        g.h = h;
        g.ink = th_.text.fg;
        if (kind == Graphic::Kind::Scene && b.scene && inline_fx) {
            for (std::size_t i = 0; i < b.scene->elements.size(); ++i) {
                const std::uint16_t fx = b.scene->elements[i].fx;
                if (fx != 0) {
                    g.element_groups.resize(b.scene->elements.size(), 0);
                    g.element_groups[i] = inline_group(b.fx, fx);
                }
            }
        }
        p.pics.push_back(PPic{g, b.step});
    }
    p.w = w;
    p.h = h;
    if (!b.text.empty()) {
        BaseStyle s;
        s.italic = true;
        s.color = pal_.dim;
        const std::vector<TLine> lines = text_lines(b.text, s, sz_.small * 1.1, cw_);
        const double cap_w = lines_width(lines);
        p.h += 0.8 * sz_.u;
        const double x = std::min(0.0, (w - cap_w) * 0.5);
        p.h = emit_lines(p.ops, lines, x + (cap_w < w ? (w - cap_w) * 0.5 : 0.0), p.h, 0.0, b.step);
        if (cap_w > w) {
            // A caption wider than the picture: widen the piece and centre the picture over it.
            for (PPic& pic : p.pics) {
                pic.g.x = (cap_w - w) * 0.5;
            }
            p.w = cap_w;
        }
    }
}

void RichLayout::add_image(const Block& b) {
    if (!b.image) {
        Piece& p = new_piece(b, sz_.gap);
        p.centred = true;
        BaseStyle s;
        s.italic = true;
        s.color = pal_.dim;
        put_lines(p, text_lines(U"[image not found: " + utf8_decode(b.src) + U"]", s, sz_.small, cw_), 0.0, b.step);
        return;
    }
    add_picture(b, Graphic::Kind::Image, b.image->width(), b.image->height(), b.image->is_vector());
}

void RichLayout::add_scene(const Block& b) {
    if (!b.scene) {
        return;
    }
    // Its shapes move in the viewer, frame by frame: nothing to redo here while they do.
    add_picture(b, Graphic::Kind::Scene, b.scene->width, b.scene->height, true);
}

// ---------------------------------------------------------------------------------------------
// Content animations, applied to the finished display list. Animated text is split into
// single-glyph ops so every glyph can move, fade and change colour on its own.

struct FinalOp {
    proto::DrawOp op;
    bool animated = false;
};

double hash01(std::uint32_t a, std::uint32_t b, std::uint32_t c) {
    return static_cast<double>(hash32(a, b, c) & 0xFFFFFFu) / static_cast<double>(0x1000000);
}

// Gives every animated op its timeline (see proto::OpAnim); the viewer plays them at its own frame
// rate. Times are in seconds of real time (the slide's animation speed is applied here). Returns
// the time at which the last one has settled.
double animate(std::vector<FinalOp>& ops, const RichAnimation& a, double width, double height) {
    if (a.kind == AnimationKind::None) {
        return 0.0;
    }
    const double speed = std::max(0.05, a.speed);
    // Explode animated text runs into glyphs, keeping reading order.
    std::vector<FinalOp> out;
    std::vector<double> baselines;
    for (FinalOp& f : ops) {
        if (!f.animated || f.op.kind != proto::OpKind::Text) {
            out.push_back(std::move(f));
            continue;
        }
        baselines.push_back(std::round(f.op.y));
        for (std::size_t i = 0; i < f.op.text.size(); ++i) {
            if (f.op.text[i] == U' ' && f.op.deco == 0) {
                continue;
            }
            FinalOp g;
            g.animated = true;
            g.op = f.op;
            g.op.text = std::u32string(1, f.op.text[i]);
            g.op.xs = {0.0f};
            g.op.x = f.op.x + f.op.xs[i];
            const float next = i + 1 < f.op.xs.size() ? f.op.xs[i + 1] : f.op.w;
            g.op.w = next - f.op.xs[i];
            out.push_back(std::move(g));
        }
    }
    ops = std::move(out);
    std::sort(baselines.begin(), baselines.end());
    baselines.erase(std::unique(baselines.begin(), baselines.end()), baselines.end());

    int count = 0;
    for (const FinalOp& f : ops) {
        count += (f.animated && f.op.kind == proto::OpKind::Text) ? 1 : 0;
    }
    const double n = std::max(1, count);
    constexpr double kTypeRate = 55.0;  // typewriter glyphs per second
    constexpr double kGlowRate = 80.0;  // glow: glyphs its front passes per second
    constexpr double kGlowLongest = 3.0;  // ... taking at most this long
    double end = 0.0;
    int index = 0;
    for (FinalOp& f : ops) {
        if (!f.animated || f.op.kind != proto::OpKind::Text) {
            continue;
        }
        const double i = index++;
        const double line = static_cast<double>(std::lower_bound(baselines.begin(), baselines.end(), std::round(f.op.y) - 0.5) -
                                                baselines.begin());
        proto::OpAnim m;
        switch (a.kind) {
            case AnimationKind::Typewriter:
                m.delay = static_cast<float>(i / kTypeRate);
                m.duration = static_cast<float>(1.0 / kTypeRate);
                m.alpha_from = 0.0f;
                break;
            case AnimationKind::Lines:
                m.delay = static_cast<float>(line * 0.1);
                m.duration = 0.45f;
                m.dy = static_cast<float>(f.op.size * 0.7);
                m.ease = proto::Ease::Out;
                m.alpha_from = 0.0f;
                break;
            case AnimationKind::SlideIn:
                m.delay = static_cast<float>(line * 0.08);
                m.duration = 0.6f;
                m.dx = static_cast<float>(width * 0.35);
                m.ease = proto::Ease::Out;
                m.alpha_from = 0.0f;
                break;
            case AnimationKind::Scramble:
                m.noise_until = static_cast<float>(0.15 + 0.85 * (i / n));
                if (f.op.font >= 8) {
                    f.op.font = 0;  // noise glyphs come from the main face; the real glyph follows
                }
                break;
            case AnimationKind::Rain:
                m.delay = static_cast<float>(hash01(a.seed, static_cast<std::uint32_t>(i), 7) * 0.7);
                m.duration = 0.6f;
                m.dy = static_cast<float>(-(f.op.y + f.op.size + height * 0.1));
                m.ease = proto::Ease::Bounce;
                m.alpha_from = 0.0f;
                m.alpha_rate = 4.0f;
                break;
            case AnimationKind::Glow: {
                // A bright front sweeps through the text in reading order; text ahead of it is faint.
                // It starts at once: the first glyph lights up as the slide's transition ends. It
                // moves at a steady pace (a longer line takes longer), but never takes more than a
                // few seconds over a whole slide.
                const double k = std::min(n / kGlowRate, kGlowLongest);
                m.delay = static_cast<float>((i / n) * k);
                m.alpha_from = 0.12f;
                m.flash_at = static_cast<float>((i / n + 0.03) * k);
                m.flash_w = static_cast<float>(0.06 * k);
                break;
            }
            default: break;
        }
        f.op.animated = true;
        f.op.anim = m;
        end = std::max({end, static_cast<double>(m.delay + m.duration), static_cast<double>(m.noise_until),
                        m.flash_w > 0.0f ? static_cast<double>(m.flash_at + 2.5f * m.flash_w) : 0.0});
    }
    // Shapes (panels, bullets, rules) follow the text near them.
    for (FinalOp& f : ops) {
        if (!f.animated || f.op.kind != proto::OpKind::Rect) {
            continue;
        }
        const double line = static_cast<double>(std::lower_bound(baselines.begin(), baselines.end(), f.op.y) - baselines.begin());
        proto::OpAnim m;
        m.alpha_from = 0.0f;
        switch (a.kind) {
            case AnimationKind::Typewriter: {
                // Appears with the first glyph typed inside it (a code pill with its first letter,
                // a panel with its first line); a shape with no text in it (a bullet, a rule)
                // with the first glyph at or below its top edge.
                // A pill on one line grows with its text, its right edge following the typing.
                double inside = -1.0;
                double last = -1.0;
                double first_right = 0.0;
                double last_right = 0.0;
                bool one_line = true;
                double first_y = 0.0;
                double below = n / kTypeRate;
                int j = 0;
                for (const FinalOp& g : ops) {
                    if (g.animated && g.op.kind == proto::OpKind::Text) {
                        const double gx = g.op.x + (g.op.xs.empty() ? 0.0 : g.op.xs.front()) + 0.5;
                        if (gx >= f.op.x && gx <= f.op.x + f.op.w && g.op.y >= f.op.y && g.op.y <= f.op.y + f.op.h) {
                            if (inside < 0.0) {
                                inside = j / kTypeRate;
                                first_right = g.op.x + g.op.w;
                                first_y = g.op.y;
                            }
                            one_line = one_line && g.op.y == first_y;
                            last = j / kTypeRate;
                            last_right = g.op.x + g.op.w;
                        }
                        if (g.op.y >= f.op.y) {
                            below = std::min(below, j / kTypeRate);
                        }
                        ++j;
                    }
                }
                m.delay = static_cast<float>(inside >= 0.0 ? inside : below);
                if (inside >= 0.0 && one_line && last > inside) {
                    const double pad = f.op.x + f.op.w - last_right;  // room after the last letter
                    m.w_from = static_cast<float>(std::max(1.0, first_right + pad - f.op.x));
                    m.duration = static_cast<float>(last - inside);
                    m.alpha_rate = 1e6f;  // there at once; only the width moves
                }
                break;
            }
            case AnimationKind::Lines:
                m.delay = static_cast<float>(line * 0.1);
                m.duration = 0.45f;
                break;
            case AnimationKind::SlideIn:
                m.delay = static_cast<float>(line * 0.08);
                m.duration = 0.6f;
                m.dx = static_cast<float>(width * 0.35);
                m.ease = proto::Ease::Out;
                break;
            case AnimationKind::Rain: m.duration = 0.9f; break;
            case AnimationKind::Glow: m.duration = 0.6f; break;
            default: m.alpha_from = 1.0f; break;
        }
        f.op.animated = true;
        f.op.anim = m;
        end = std::max(end, static_cast<double>(m.delay + m.duration));
    }
    // Real time: the slide's animation speed stretches or squeezes every timeline.
    for (FinalOp& f : ops) {
        if (f.op.animated) {
            proto::OpAnim& m = f.op.anim;
            const float k = static_cast<float>(1.0 / speed);
            m.delay *= k;
            m.duration *= k;
            m.flash_at *= k;
            m.flash_w *= k;
            m.noise_until *= k;
        }
    }
    return end / speed;
}

// ---------------------------------------------------------------------------------------------

void footer_ops(std::vector<proto::DrawOp>& ops, FontSet& fonts, const Deck& deck, int index, const Palette& pal,
                const Sizes& sz, double width, double height) {
    const int n = static_cast<int>(deck.slides.size());
    const double bar_h = std::max(2.0, 0.45 * sz.u);
    // A shade of the slide's own colour behind the footer, fading in towards the bottom edge: on
    // a plain background it cannot be seen, over a bright animated background or a picture it
    // keeps the title, the page count and the bar readable. Stacked bands make the fade.
    const double size = sz.small * 0.85;
    const double baseline = height - bar_h - 1.4 * sz.u;
    const double shade_top = baseline - size - 2.5 * sz.u;
    constexpr int kBands = 20;
    for (int i = 0; i < kBands; ++i) {
        const double y = shade_top + (height - shade_top) * i / kBands;
        ops.push_back(rect_op(0.0, y, width, height - y, 0.0, pack(pal.bg, 0.085)));
    }
    ops.push_back(rect_op(0.0, height - bar_h, width, bar_h, 0.0, pack(pal.progress_off, 0.35)));
    if (n > 0) {
        ops.push_back(rect_op(0.0, height - bar_h, width * (index + 1) / n, bar_h, 0.0, pack(pal.progress_on)));
    }
    BaseStyle s;
    s.color = mix(pal.dim, pal.text, 0.35);  // some themes' footer colour is too faint to read
    const double margin = 2.2 * sz.u;
    std::u32string left = plain_text(deck.title);
    if (!deck.author.empty()) {
        left += (deck.title.empty() ? U"" : U"  ·  ") + plain_text(deck.author);
    }
    const std::u32string right = utf8_decode(std::format("{} / {}", index + 1, n));
    std::vector<POp> tmp;
    const std::vector<TLine> r = wrap(shape_spans(fonts, {Span{right, 0, kDefaultColor, false}}, s, size, pal), 1e9);
    emit_line(tmp, r.front(), width - margin - r.front().width, baseline, 0);
    if (!left.empty()) {
        std::vector<TLine> l = wrap(shape_spans(fonts, {Span{left, 0, kDefaultColor, false}}, s, size, pal), 1e9);
        TLine clipped;
        for (const G& g : l.front().glyphs) {
            if (g.x + g.adv < width - 2.0 * margin - r.front().width - 2.0 * sz.u) {
                clipped.glyphs.push_back(g);
            }
        }
        emit_line(tmp, clipped, margin, baseline, 0);
    }
    for (POp& op : tmp) {
        ops.push_back(std::move(op.op));
    }
}

// The slide's ::: crawl content, laid out by the usual layout in a column of its own (from y = 0,
// centred across the slide) and marked as crawl ops: the viewer carries every one of them onto
// the tilted plane and moves it. It takes no room among the slide's other blocks. Pictures are
// left out (the plane only carries draw ops).
void crawl_column(std::vector<FinalOp>& out, const Slide& slide, FontSet& fonts, const Theme& th, const Palette& pal,
                  const SlideSettings& st, const Sizes& sz, double W, double H, double t, int step, int base_step,
                  Color color) {
    bool any = false;
    for (const Block& b : slide.blocks) {
        any = any || b.crawl;
    }
    if (!any) {
        return;
    }
    Palette cp = pal;
    if (color != kDefaultColor) {
        cp.text = to_rgb(color, pal.text);
    }
    const double column = std::min(W * 0.64, 40.0 * sz.body);
    const double left = (W - column) * 0.5;
    RichLayout layout(fonts, th, cp, st, sz, column, column, H, t, 0.0);
    layout.inline_fx = false;  // (its groups would clash with the slide's: crawls do not have them)
    for (const Block& b : slide.blocks) {
        if (b.crawl) {
            layout.add(b);
        }
    }
    std::vector<Piece>& pieces = layout.pieces();
    double y = 0.0;
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        Piece& p = pieces[i];
        y += layout.gap_before(i);
        double x = left;
        if (!p.full_width && st.align != Align::Left && (p.centred || st.align == Align::Block || p.list)) {
            x = left + std::max(0.0, (column - p.w) * 0.5);
        }
        for (POp& op : p.ops) {
            if (op.step > step) {
                continue;
            }
            op.op.x += static_cast<float>(x);
            op.op.y += static_cast<float>(y);
            op.op.crawl = true;
            out.push_back(FinalOp{std::move(op.op), op.step > base_step});
        }
        y += p.h;
    }
}

bool is_title_slide(const Slide& slide) {
    if (slide.blocks.empty() || slide.blocks.front().kind != BlockKind::Heading || slide.blocks.front().level != 1) {
        return false;
    }
    std::size_t count = 0;
    for (const Block& b : slide.blocks) {
        if (b.kind == BlockKind::Fill) {
            continue;  // spacing: still a title slide
        }
        if (b.kind != BlockKind::Heading && b.kind != BlockKind::Paragraph) {
            return false;
        }
        ++count;
    }
    return count <= 3;
}

}  // namespace

RichOutput render_rich(const Deck& deck, int index, const RichView& view, int step, double t,
                       const RichAnimation& animation, FontSet& fonts, double pause_since, const RichCount& count) {
    RichOutput out;
    const double W = std::max(64.0, view.width);
    const double H = std::max(48.0, view.height);
    out.list.width = static_cast<float>(W);
    out.list.height = static_cast<float>(H);
    if (deck.slides.empty() || index < 0 || index >= static_cast<int>(deck.slides.size())) {
        const Palette pal = palette_for(theme_for(deck.defaults));
        out.list.clear = pack(pal.bg);
        BaseStyle s;
        s.color = pal.dim;
        const Sizes sz = make_sizes(H, view.text_scale, false);
        std::vector<POp> tmp;
        const std::vector<TLine> l = wrap(shape_spans(fonts, {Span{U"(this deck has no slides)", 0, kDefaultColor, false}}, s, sz.body, pal), 1e9);
        emit_line(tmp, l.front(), (W - l.front().width) * 0.5, H * 0.5, 0);
        for (POp& op : tmp) {
            out.list.ops.push_back(std::move(op.op));
        }
        return out;
    }
    const Slide& slide = deck.slides[static_cast<std::size_t>(index)];
    const SlideSettings& st = slide.settings;
    const Theme th = theme_for(st);
    const Palette pal = palette_for(th);
    out.list.clear = pack(pal.bg);
    const bool footer = st.footer;
    const bool title = is_title_slide(slide);

    double scale = view.text_scale * st.font_size;
    // The slide's title keeps this size when the rest shrinks to fit.
    const Sizes title_sz = make_sizes(H, scale, title);
    Color crawl_color = kDefaultColor;
    std::vector<int> inline_bases;  // the {flame}... spans' effect groups (RichLayout::inline_group)
    std::vector<std::uint16_t> inline_effects;
    std::vector<Piece> pieces;
    std::vector<double> gaps;
    double total = 0.0;
    Sizes sz;
    double margin_x = 0.0;
    double top = 0.0;
    double area_h = 0.0;
    // Too tall: shrink until it fits, then search for the largest size that still fits (smaller
    // text wraps onto fewer lines, so shrinking by the overflow alone goes too far).
    double fit_lo = 0.0;  // largest scale known to fit
    double fit_hi = 0.0;  // smallest scale known not to
    bool last = false;
    for (int attempt = 0; attempt < 12; ++attempt) {
        sz = make_sizes(H, scale, title);
        sz.h1 = title_sz.h1;
        sz.h2 = title_sz.h2;
        sz.title_u = title_sz.u;
        margin_x = std::max(W * 0.075, 3.0 * sz.u);
        top = H * 0.07;
        const double bottom = footer ? H - std::max(H * 0.08, 6.0 * sz.u) : H - H * 0.06;
        area_h = std::max(10.0, bottom - top);
        const double cw = std::max(10.0 * sz.u, W - 2.0 * margin_x);
        // Pass 1 measures without automatically sized pictures; pass 2 shares the rest among them.
        double auto_h = 0.0;
        for (int pass = 0; pass < 2; ++pass) {
            RichLayout layout(fonts, th, pal, st, sz, cw, W, area_h, t, auto_h);
            layout.set_pause(pause_since);
            layout.set_count(count);
            layout.section_count = slide.effect_sections.size();
            layout.inline_fx = !deck.text;
            for (const Block& b : slide.blocks) {
                if (!b.crawl) {
                    layout.add(b);  // the crawl's content is laid out on its own below
                }
            }
            crawl_color = layout.crawl_color;
            inline_bases = layout.inline_bases;
            inline_effects = layout.inline_effects;
            pieces = std::move(layout.pieces());
            gaps.clear();
            total = 0.0;
            for (std::size_t i = 0; i < pieces.size(); ++i) {
                gaps.push_back(layout.gap_before(i));
                total += gaps.back() + pieces[i].h;
            }
            out.live = layout.live();
            out.next_change = layout.next_change();
            out.counting = layout.counting();
            out.list.crawl_speed = static_cast<float>(layout.crawl_speed);
            out.list.crawl_tilt = static_cast<float>(layout.crawl_tilt);
            out.list.crawl_loop = layout.crawl_loop;
            out.list.marquees = layout.marquees;
            if (pass == 0) {
                if (layout.auto_pictures() == 0) {
                    break;
                }
                auto_h = std::max(area_h * 0.2, (area_h - total) / layout.auto_pictures());
            }
        }
        const bool fits = total <= area_h * 1.001;
        if (last || (fits && attempt == 0)) {
            break;
        }
        if (fits) {
            fit_lo = scale;
        } else {
            fit_hi = scale;
        }
        if (fit_lo <= 0.0) {
            if (attempt == 3) {
                break;  // still too tall at the smallest size: let it overflow
            }
            scale *= std::max(0.55, area_h / total * 0.98);
            continue;
        }
        if (fit_hi / fit_lo < 1.02 || attempt >= 10) {
            if (fits) {
                break;
            }
            scale = fit_lo;  // lay out once more at the size that fits
            last = true;
            continue;
        }
        scale = 0.5 * (fit_lo + fit_hi);
    }

    // Stack the pieces, centred vertically unless valign: top. ::: vfill pieces share the spare
    // height instead (by weight), and the content starts at the top.
    const double cw = W - 2.0 * margin_x;
    const double spare = std::max(0.0, area_h - total);
    double fills = 0.0;
    for (const Piece& p : pieces) {
        fills += p.fill;
    }
    double y = top + (fills <= 0.0 && st.valign == VAlign::Middle ? spare * 0.5 : 0.0);
    std::vector<FinalOp> final_ops;
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        Piece& p = pieces[i];
        y += gaps[i];
        if (p.fill > 0.0) {
            y += spare * p.fill / fills;
            continue;
        }
        double x = margin_x;
        if (p.full_width) {
            x = std::max(0.0, (W - p.w) * 0.5);  // a marquee fills it; a tall scene is centred
        } else if (st.align == Align::Left) {
            x = margin_x;
        } else if (p.centred || st.align == Align::Block || p.list) {
            x = margin_x + std::max(0.0, (cw - p.w) * 0.5);
        }
        for (POp& op : p.ops) {
            if (op.step > step) {
                continue;
            }
            op.op.x += static_cast<float>(x);
            op.op.y += static_cast<float>(y);
            final_ops.push_back(FinalOp{std::move(op.op), op.step > animation.base_step});
        }
        for (PPic& pic : p.pics) {
            if (pic.step > step) {
                continue;
            }
            pic.g.x += x;
            pic.g.y += y;
            out.graphics.push_back(pic.g);
        }
        y += p.h;
    }
    crawl_column(final_ops, slide, fonts, th, pal, st, sz, W, H, t, step, animation.base_step, crawl_color);
    const double settled = animate(final_ops, animation, W, H);
    out.animating = animation.kind != AnimationKind::None && animation.elapsed < settled;
    out.settled = settled;
    if (animation.kind != AnimationKind::None) {
        out.list.anim_time = static_cast<float>(animation.elapsed);
        out.list.anim_serial = animation.serial;
    }
    // Pulse groups are numbered 1, 2, ... on the wire.
    std::vector<std::uint32_t> groups;
    for (FinalOp& f : final_ops) {
        if (f.op.pulse != 0) {
            std::size_t gi = 0;
            while (gi < groups.size() && groups[gi] != f.op.pulse) {
                ++gi;
            }
            if (gi == groups.size()) {
                groups.push_back(f.op.pulse);
            }
            f.op.pulse = static_cast<std::uint32_t>(gi + 1);
        }
        out.list.ops.push_back(std::move(f.op));
    }
    for (const EffectSection& sec : slide.effect_sections) {
        proto::FxGroup g;
        g.effects = sec.effects;
        g.intensity = static_cast<float>(sec.intensity);
        g.speed = static_cast<float>(sec.speed);
        g.params = sec.params;
        out.list.fx_groups.push_back(g);
    }
    // Then one for each {flame}... span's effects within a section (or the slide): those of the
    // section plus the span's, so the span keeps what is around it.
    for (std::size_t i = 0; i < inline_bases.size(); ++i) {
        proto::FxGroup g;
        const int base = inline_bases[i];
        if (base > 0 && static_cast<std::size_t>(base) <= slide.effect_sections.size()) {
            const EffectSection& sec = slide.effect_sections[static_cast<std::size_t>(base - 1)];
            g.effects = sec.effects;
            g.intensity = static_cast<float>(sec.intensity);
            g.speed = static_cast<float>(sec.speed);
            g.params = sec.params;
        } else {
            g.effects = st.effects;
            g.intensity = static_cast<float>(st.effect_intensity);
            g.speed = static_cast<float>(st.effect_speed);
            g.params = st.fx_params;
        }
        g.effects = static_cast<std::uint16_t>(g.effects | inline_effects[i]);
        out.list.fx_groups.push_back(g);
    }
    out.list.pulse_period = static_cast<float>(st.pulse_period);
    out.list.pulse_amount = static_cast<float>(st.pulse_amount);
    out.list.chrome_from = static_cast<std::uint32_t>(out.list.ops.size());
    if (footer) {
        footer_ops(out.list.ops, fonts, deck, index, pal, make_sizes(H, view.text_scale, false), W, H);
    }
    return out;
}

proto::DrawList render_rich_overlay(const SlideSettings& settings, const RichView& view,
                                    const std::vector<std::u32string_view>& help, std::u32string_view prompt,
                                    FontSet& fonts) {
    proto::DrawList list;
    list.width = static_cast<float>(view.width);
    list.height = static_cast<float>(view.height);
    list.clear = 0;
    const Palette pal = palette_for(theme_for(settings));
    const Sizes sz = make_sizes(view.height, view.text_scale, false);
    std::vector<POp> tmp;
    if (!help.empty()) {
        BaseStyle s;
        s.role = FontRole::Mono;
        s.color = pal.text;
        const double size = sz.small * 1.05;
        std::vector<TLine> lines;
        for (std::u32string_view l : help) {
            lines.push_back(wrap(shape_spans(fonts, {Span{std::u32string(l), 0, kDefaultColor, false}}, s, size, pal), 1e9).front());
        }
        BaseStyle ts;
        ts.bold = true;
        ts.color = pal.accent;
        const TLine head = wrap(shape_spans(fonts, {Span{U"Keys", 0, kDefaultColor, false}}, ts, size * 1.3, pal), 1e9).front();
        const double pad = 2.4 * sz.u;
        const double w = std::max(lines_width(lines), head.width) + 2.0 * pad;
        const double h = static_cast<double>(lines.size()) * 1.45 * size + 1.8 * size + 2.0 * pad;
        const double x = (view.width - w) * 0.5;
        const double y = (view.height - h) * 0.5;
        tmp.push_back(POp{rect_op(x, y, w, h, 1.6 * sz.u, pack(pal.bg, 0.94), pack(pal.accent, 0.7), std::max(1.0, 0.2 * sz.u)), 0});
        emit_line(tmp, head, x + pad, y + pad + 1.1 * size, 0);
        double ly = y + pad + 1.8 * size;
        for (const TLine& l : lines) {
            emit_line(tmp, l, x + pad, ly + kAscent * size, 0);
            ly += 1.45 * size;
        }
    }
    if (!prompt.empty()) {
        BaseStyle s;
        s.bold = true;
        s.color = pal.bg;
        const double size = sz.small * 1.1;
        const TLine l = wrap(shape_spans(fonts, {Span{std::u32string(prompt), 0, kDefaultColor, false}}, s, size, pal), 1e9).front();
        const double pad = 1.2 * sz.u;
        const double h = size * 1.6;
        const double y = view.height - h - 3.0 * sz.u;
        tmp.push_back(POp{rect_op(2.5 * sz.u, y, l.width + 2.0 * pad, h, h * 0.5, pack(pal.accent)), 0});
        emit_line(tmp, l, 2.5 * sz.u + pad, y + h * 0.5 + 0.35 * size, 0);
    }
    for (POp& op : tmp) {
        list.ops.push_back(std::move(op.op));
    }
    return list;
}

namespace {

// Text ops split into words (morph matches word by word: a heading that keeps its first words
// keeps them in place). Underlined or struck-through runs stay whole: their line spans the gaps.
// `run[i]`: which op word i came from; `nth[i]`: its place in that op (0, 1, ...).
void split_words(const std::vector<proto::DrawOp>& in, std::size_t end, std::vector<proto::DrawOp>& out,
                 std::vector<std::uint32_t>& run, std::vector<std::uint32_t>& nth) {
    for (std::size_t k = 0; k < end; ++k) {
        const proto::DrawOp& op = in[k];
        if (op.kind != proto::OpKind::Text || op.deco != 0 || op.xs.size() != op.text.size()) {
            out.push_back(op);
            run.push_back(static_cast<std::uint32_t>(k));
            nth.push_back(0);
            continue;
        }
        std::uint32_t count = 0;
        std::size_t i = 0;
        while (i < op.text.size()) {
            while (i < op.text.size() && (op.text[i] == U' ' || op.text[i] == U'\u00a0')) {
                ++i;
            }
            std::size_t j = i;
            while (j < op.text.size() && op.text[j] != U' ' && op.text[j] != U'\u00a0') {
                ++j;
            }
            if (j > i) {
                proto::DrawOp word = op;
                word.text = op.text.substr(i, j - i);
                word.xs.assign(op.xs.begin() + static_cast<std::ptrdiff_t>(i), op.xs.begin() + static_cast<std::ptrdiff_t>(j));
                for (float& x : word.xs) {
                    x -= op.xs[i];
                }
                word.x = op.x + op.xs[i];
                word.w = (j < op.xs.size() ? op.xs[j] : op.w) - op.xs[i];
                out.push_back(word);
                run.push_back(static_cast<std::uint32_t>(k));
                nth.push_back(count++);
            }
            i = j;
        }
    }
}

// Whether new op `b` can grow out of old op `a`: the same word in the same font (any size), or
// a rect of the same colours and corners (any size).
bool morph_match(const proto::DrawOp& a, const proto::DrawOp& b) {
    if (a.kind != b.kind || a.crawl || b.crawl || a.marquee != 0 || b.marquee != 0 || b.animated) {
        return false;
    }
    if (a.kind == proto::OpKind::Text) {
        return a.text == b.text && a.font == b.font && a.deco == b.deco && b.size > 0.0f;
    }
    return a.fill == b.fill && a.stroke == b.stroke && std::abs(a.radius - b.radius) <= 1.0f && b.w > 0.0f &&
           b.h > 0.0f;
}

float op_cx(const proto::DrawOp& op) {
    return op.x + op.w * 0.5f;
}

float op_cy(const proto::DrawOp& op) {
    return op.kind == proto::OpKind::Text ? op.y - op.size * 0.35f : op.y + op.h * 0.5f;
}

struct MorphPair {
    float distance = 0.0f;
    std::uint32_t to = 0;
    std::uint32_t from = 0;
};

}  // namespace

void morph_lists(proto::DrawList& to, const proto::DrawList& from, double duration, std::uint32_t seed) {
    const float d = static_cast<float>(duration);
    std::vector<proto::DrawOp> b;
    std::vector<proto::DrawOp> a;
    std::vector<std::uint32_t> b_run;
    std::vector<std::uint32_t> b_nth;
    std::vector<std::uint32_t> a_run;
    std::vector<std::uint32_t> a_nth;
    split_words(to.ops, std::min<std::size_t>(to.chrome_from, to.ops.size()), b, b_run, b_nth);
    split_words(from.ops, std::min<std::size_t>(from.chrome_from, from.ops.size()), a, a_run, a_nth);
    // Every possible pairing of the same word (or like rects), nearest first: each takes the
    // closest one that is still free, so a word that is on both slides in several places does not
    // cross the slide when it need not.
    std::vector<MorphPair> pairs;
    for (std::size_t i = 0; i < b.size(); ++i) {
        for (std::size_t j = 0; j < a.size(); ++j) {
            if (morph_match(a[j], b[i])) {
                MorphPair p;
                p.distance = std::hypot(op_cx(a[j]) - op_cx(b[i]), op_cy(a[j]) - op_cy(b[i]));
                p.to = static_cast<std::uint32_t>(i);
                p.from = static_cast<std::uint32_t>(j);
                pairs.push_back(p);
            }
        }
    }
    for (std::size_t i = 1; i < pairs.size(); ++i) {
        for (std::size_t k = i; k > 0 && pairs[k].distance < pairs[k - 1].distance; --k) {
            std::swap(pairs[k], pairs[k - 1]);
        }
    }
    std::vector<int> match(b.size(), -1);
    std::vector<bool> used(a.size(), false);
    for (const MorphPair& p : pairs) {
        if (match[p.to] < 0 && !used[p.from]) {
            match[p.to] = static_cast<int>(p.from);
            used[p.from] = true;
        }
    }
    // Where the other words come from: the old slide's words that are not anyone's match, in a
    // random order (each once, before any is used again); then all its words; then its rects.
    std::vector<std::size_t> pool;
    for (int pass = 0; pass < 3 && pool.empty(); ++pass) {
        for (std::size_t j = 0; j < a.size(); ++j) {
            if (a[j].crawl || a[j].marquee != 0) {
                continue;  // they move on their own: where they are is not where they were laid out
            }
            const bool word = a[j].kind == proto::OpKind::Text;
            if ((pass == 0 && word && !used[j]) || (pass == 1 && word) || (pass == 2 && !word)) {
                pool.push_back(j);
            }
        }
    }
    for (std::size_t i = pool.size(); i > 1; --i) {
        std::swap(pool[i - 1], pool[hash32(seed, static_cast<std::uint32_t>(i)) % i]);
    }
    std::size_t next_source = 0;
    for (std::size_t i = 0; i < b.size(); ++i) {
        proto::DrawOp& op = b[i];
        if (op.animated || op.crawl || op.marquee != 0) {
            continue;  // it has a motion of its own
        }
        op.animated = true;
        op.anim = proto::OpAnim{};
        if (match[i] >= 0) {
            const proto::DrawOp& old = a[static_cast<std::size_t>(match[i])];
            op.anim.duration = d;
            op.anim.ease = proto::Ease::InOut;
            op.anim.dx = old.x - op.x;
            op.anim.dy = old.y - op.y;
            if (op.kind == proto::OpKind::Text) {
                op.anim.scale_from = old.size / op.size;
            } else {
                op.anim.w_from = old.w;  // stretched from the old rect's corner to the new one's
                op.anim.h_from = old.h;
            }
        } else if (op.kind == proto::OpKind::Text) {
            // A word of its own: it flies in from somewhere on the old slide, starting at that
            // word's size, and shows itself on the way.
            float sx = 0.0f;
            float sy = 0.0f;
            float size = op.size;
            if (!pool.empty()) {
                const proto::DrawOp& src = a[pool[next_source % pool.size()]];
                ++next_source;
                sx = src.x;
                sy = src.kind == proto::OpKind::Text ? src.y : src.y + src.h * 0.5f + op.size * 0.35f;
                size = src.kind == proto::OpKind::Text ? src.size : std::clamp(src.h, op.size * 0.4f, op.size * 2.5f);
            } else {
                sx = static_cast<float>(mds::hash01(seed, static_cast<std::uint32_t>(i), 1u)) * to.width * 0.9f;
                sy = static_cast<float>(mds::hash01(seed, static_cast<std::uint32_t>(i), 2u)) * to.height * 0.9f +
                     op.size;
            }
            op.anim.duration = d;
            op.anim.ease = proto::Ease::InOut;
            op.anim.dx = sx - op.x;
            op.anim.dy = sy - op.y;
            op.anim.scale_from = op.size > 0.0f ? size / op.size : 1.0f;
            op.anim.alpha_from = 0.0f;
            op.anim.alpha_rate = 2.5f;  // fully there 40 % of the way
        } else {
            // A rect of its own: comes in once the others are on their way.
            op.anim.delay = d * 0.35f;
            op.anim.duration = d * 0.65f;
            op.anim.alpha_from = 0.0f;
        }
    }
    // Gone: the old slide's other ops fade out where they were, beneath the new ones. A marquee
    // keeps scrolling while it fades.
    std::vector<proto::DrawOp> ops;
    const std::size_t own_marquees = to.marquees.size();
    for (const proto::Marquee& m : from.marquees) {
        to.marquees.push_back(m);
    }
    for (std::size_t j = 0; j < a.size(); ++j) {
        if (used[j] || a[j].crawl) {
            continue;
        }
        proto::DrawOp op = a[j];
        op.pulse = 0;
        op.fx_group = 0;
        if (op.marquee != 0) {
            op.marquee = static_cast<std::uint8_t>(std::min<std::size_t>(own_marquees + op.marquee, 255));
        }
        op.animated = true;
        op.anim = proto::OpAnim{};
        op.anim.duration = d * 0.5f;
        op.anim.alpha_from = 1.0f;
        op.anim.alpha_to = 0.0f;
        ops.push_back(op);
    }
    const std::size_t content = ops.size() + b.size();
    for (proto::DrawOp& op : b) {
        ops.push_back(op);
    }
    for (std::size_t k = std::min<std::size_t>(to.chrome_from, to.ops.size()); k < to.ops.size(); ++k) {
        ops.push_back(to.ops[k]);
    }
    const bool chrome = to.chrome_from < to.ops.size();
    to.ops = std::move(ops);
    to.chrome_from = chrome ? static_cast<std::uint32_t>(content) : 0xFFFFFFFFu;
}

}  // namespace mds
