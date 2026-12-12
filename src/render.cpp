#include "render.hpp"

#include "font.hpp"

#include <algorithm>
#include <cmath>
#include <format>

namespace ts {

namespace {

Style mk(Color fg, Color bg, std::uint8_t attr = 0) {
    Style s;
    s.fg = fg;
    s.bg = bg;
    s.attr = attr;
    return s;
}

struct ThemeSpec {
    std::string_view name;
    Color fg, bg, h1, h2, h3, bullet, accent, dim, code_fg, code_bg, art;
};

// clang-format off
constexpr ThemeSpec kThemes[] = {
    {"default", -1,  -1,  45,  81,  117, 214, 213, 242, 252, 236, 222},
    {"matrix",  40,  16,  46,  82,  120, 46,  118, 22,  46,  233, 34},
    {"amber",   214, 16,  220, 215, 223, 208, 226, 94,  214, 234, 178},
    {"ocean",   195, 17,  51,  87,  123, 215, 219, 61,  230, 18,  159},
    {"paper",   236, 230, 24,  30,  66,  166, 125, 248, 236, 254, 94},
    {"night",   253, 235, 141, 212, 117, 84,  228, 60,  253, 237, 215},
    {"sunset",  rgb(255, 236, 214), rgb(43, 16, 51), rgb(255, 154, 0), rgb(255, 94, 98), rgb(255, 196, 120),
                rgb(255, 214, 0), rgb(255, 64, 160), rgb(120, 70, 120), rgb(255, 236, 214), rgb(70, 28, 80),
                rgb(255, 180, 120)},
    {"mono",    -1,  -1,  -1,  -1,  -1,  -1,  -1,  -1,  -1,  -1,  -1},
};
// clang-format on

Theme build_theme(const ThemeSpec& s) {
    Theme t;
    const Color bg = s.bg;
    t.base = mk(s.fg, bg);
    t.text = t.base;
    t.h1 = mk(s.h1, bg, kAttrBold);
    t.h2 = mk(s.h2, bg, kAttrBold);
    t.h3 = mk(s.h3, bg, kAttrBold);
    t.bullet = mk(s.bullet, bg, kAttrBold);
    t.code = mk(s.code_fg, s.code_bg);
    t.code_border = mk(s.dim, bg);
    t.code_keyword = mk(s.h2, s.code_bg, kAttrBold);
    t.code_string = mk(s.bullet, s.code_bg);
    t.code_comment = mk(s.dim, s.code_bg, kAttrItalic);
    t.code_number = mk(s.h3, s.code_bg);
    t.inline_code = mk(s.code_fg, s.code_bg);
    t.quote = mk(s.fg, bg, kAttrItalic);
    t.quote_bar = mk(s.accent, bg);
    t.accent = mk(s.accent, bg, kAttrBold);
    t.rule = mk(s.dim, bg);
    t.table_border = mk(s.dim, bg);
    t.table_header = mk(s.h2, bg, kAttrBold);
    t.footer = mk(s.dim, bg);
    t.progress_on = mk(s.h1, bg);
    t.progress_off = mk(s.dim, bg);
    t.art = mk(s.art, bg);
    t.box_border = mk(s.accent, bg);
    t.box_title = mk(s.accent, bg, kAttrBold);
    if (s.dim == kDefaultColor) {  // monochrome: lean on attributes instead of colour
        t.code_border.attr |= kAttrDim;
        t.code_comment.attr |= kAttrDim;
        t.rule.attr |= kAttrDim;
        t.table_border.attr |= kAttrDim;
        t.footer.attr |= kAttrDim;
        t.progress_off.attr |= kAttrDim;
        t.code.attr |= kAttrReverse;
        t.inline_code.attr |= kAttrReverse;
        t.code_keyword.attr |= kAttrReverse;
        t.code_string.attr |= kAttrReverse;
        t.code_comment.attr |= kAttrReverse;
        t.code_number.attr |= kAttrReverse;
    }
    return t;
}

const ThemeSpec& find_theme(std::string_view name) {
    for (const ThemeSpec& s : kThemes) {
        if (s.name == name) {
            return s;
        }
    }
    return kThemes[0];
}

void set_bg_if(Style& s, Color old_bg, Color new_bg) {
    if (s.bg == old_bg) {
        s.bg = new_bg;
    }
}

void apply_overrides(Theme& t, const SlideSettings& st) {
    if (st.background != kUnsetColor) {
        const Color old_bg = t.base.bg;
        Style* all[] = {&t.base,        &t.text,        &t.h1,           &t.h2,        &t.h3,
                        &t.bullet,      &t.code_border, &t.quote,        &t.quote_bar, &t.accent,
                        &t.rule,        &t.table_border, &t.table_header, &t.footer,    &t.progress_on,
                        &t.progress_off, &t.art,        &t.box_border,   &t.box_title};
        for (Style* s : all) {
            set_bg_if(*s, old_bg, st.background);
        }
    }
    if (st.foreground != kUnsetColor) {
        t.base.fg = st.foreground;
        t.text.fg = st.foreground;
        t.quote.fg = st.foreground;
    }
    if (st.accent != kUnsetColor) {
        t.h1.fg = st.accent;
        t.progress_on.fg = st.accent;
        t.accent.fg = st.accent;
        t.quote_bar.fg = st.accent;
        t.box_border.fg = st.accent;
        t.box_title.fg = st.accent;
    }
}

// ---------------------------------------------------------------------------------------------
// Layout

enum class LineAlign { Left, Center, Full };

struct Line {
    std::vector<Cell> cells;
    LineAlign align = LineAlign::Left;
    int group = 0;  // lines in the same group are centred as one unit
    int step = 0;
    int graphic = -1;  // first line of a native graphic: index into Layout::graphics()
};

std::vector<Cell> spans_to_cells(const std::vector<Span>& spans, Style base, const Theme& th) {
    std::vector<Cell> out;
    for (const Span& span : spans) {
        Style s = span.code ? th.inline_code : base;
        s.attr = static_cast<std::uint8_t>(s.attr | span.attr);
        if (span.fg != kDefaultColor) {
            s.fg = span.fg;
        }
        for (char32_t ch : span.text) {
            if (ch == U'\n') {
                out.push_back(Cell{U'\n', s});
            } else {
                append_char_cells(out, ch, s);
            }
        }
    }
    return out;
}

std::vector<Cell> repeat_cell(char32_t ch, int n, Style s) {
    return std::vector<Cell>(static_cast<std::size_t>(std::max(0, n)), Cell{ch, s});
}

void trim_trailing_spaces(std::vector<Cell>& v) {
    while (!v.empty() && v.back().ch == U' ') {
        v.pop_back();
    }
}

int cells_width(const std::vector<Cell>& v) {
    return static_cast<int>(v.size());
}

void pad_to(std::vector<Cell>& v, int width, Style s) {
    while (cells_width(v) < width) {
        v.push_back(Cell{U' ', s});
    }
}

void clip_to(std::vector<Cell>& v, int width) {
    if (cells_width(v) > width) {
        v.resize(static_cast<std::size_t>(std::max(0, width)));
        if (!v.empty() && char_width(v.back().ch) == 2) {
            v.back().ch = U'…';
        }
    }
}

// Greedy word wrap that never splits a double-width character.
std::vector<std::vector<Cell>> wrap_cells(const std::vector<Cell>& cells, int width) {
    width = std::max(1, width);
    std::vector<std::vector<Cell>> lines;
    std::vector<Cell> line;
    std::size_t i = 0;
    while (i < cells.size()) {
        if (cells[i].ch == U'\n') {
            trim_trailing_spaces(line);
            lines.push_back(line);
            line.clear();
            ++i;
            continue;
        }
        if (cells[i].ch == U' ') {
            if (!line.empty() && cells_width(line) < width) {
                line.push_back(cells[i]);
            }
            ++i;
            continue;
        }
        std::size_t j = i;
        while (j < cells.size() && cells[j].ch != U' ' && cells[j].ch != U'\n') {
            ++j;
        }
        const int wlen = static_cast<int>(j - i);
        if (!line.empty() && cells_width(line) + wlen > width) {
            trim_trailing_spaces(line);
            lines.push_back(line);
            line.clear();
        }
        for (std::size_t k = i; k < j; ++k) {
            if (cells_width(line) >= width && cells[k].ch != kWideTail) {
                lines.push_back(line);
                line.clear();
            }
            line.push_back(cells[k]);
        }
        i = j;
    }
    trim_trailing_spaces(line);
    if (!line.empty() || lines.empty()) {
        lines.push_back(line);
    }
    return lines;
}

int max_width(const std::vector<std::vector<Cell>>& rows) {
    int w = 0;
    for (const std::vector<Cell>& r : rows) {
        w = std::max(w, cells_width(r));
    }
    return w;
}

bool is_ident_start(char32_t c) {
    return (c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z') || c == U'_';
}

bool is_ident_char(char32_t c) {
    return is_ident_start(c) || (c >= U'0' && c <= U'9');
}

constexpr std::u32string_view kKeywords[] = {
    U"auto",     U"break",   U"case",    U"catch",  U"class",    U"const",     U"constexpr", U"continue",
    U"def",      U"default", U"delete",  U"do",     U"else",     U"enum",      U"export",    U"extern",
    U"false",    U"fn",      U"for",     U"from",   U"func",     U"function",  U"if",        U"impl",
    U"import",   U"in",      U"include", U"let",    U"match",    U"mut",       U"namespace", U"new",
    U"None",     U"nullptr", U"package", U"private", U"pub",     U"public",    U"return",    U"self",
    U"static",   U"struct",  U"switch",  U"template", U"this",   U"throw",     U"true",      U"try",
    U"typename", U"use",     U"using",   U"var",    U"virtual",  U"void",      U"while",     U"yield",
    U"async",    U"await",   U"int",     U"char",   U"bool",     U"double",    U"float",     U"lambda",
    U"echo",     U"then",    U"fi",      U"elif",   U"with",     U"as",        U"not",       U"and",
    U"or",       U"define",  U"interface", U"type", U"go",       U"defer",     U"select",    U"where",
};

bool is_keyword(std::u32string_view word) {
    for (std::u32string_view k : kKeywords) {
        if (k == word) {
            return true;
        }
    }
    return false;
}

bool hash_comments(std::string_view lang) {
    constexpr std::string_view kLangs[] = {"python", "py", "sh", "bash", "zsh", "shell", "yaml", "yml",
                                           "toml",   "ruby", "rb", "perl", "cmake", "make", "makefile", "r"};
    for (std::string_view l : kLangs) {
        if (l == lang) {
            return true;
        }
    }
    return false;
}

std::vector<Cell> highlight_code(std::u32string_view line, std::string_view lang, const Theme& th) {
    std::vector<Cell> out;
    if (lang.empty() || lang == "text" || lang == "txt" || lang == "plain") {
        return text_to_cells(line, th.code);
    }
    const bool hash = hash_comments(lang);
    const bool dashdash = lang == "sql" || lang == "lua" || lang == "haskell" || lang == "hs";
    std::size_t i = 0;
    while (i < line.size()) {
        const char32_t c = line[i];
        const char32_t next = i + 1 < line.size() ? line[i + 1] : U'\0';
        if ((c == U'/' && next == U'/') || (hash && c == U'#') || (dashdash && c == U'-' && next == U'-')) {
            for (; i < line.size(); ++i) {
                append_char_cells(out, line[i], th.code_comment);
            }
            break;
        }
        if (c == U'"' || c == U'\'') {
            append_char_cells(out, c, th.code_string);
            ++i;
            while (i < line.size()) {
                const char32_t d = line[i];
                append_char_cells(out, d, th.code_string);
                ++i;
                if (d == U'\\' && i < line.size()) {
                    append_char_cells(out, line[i], th.code_string);
                    ++i;
                } else if (d == c) {
                    break;
                }
            }
            continue;
        }
        if (c >= U'0' && c <= U'9') {
            while (i < line.size() && (is_ident_char(line[i]) || line[i] == U'.')) {
                append_char_cells(out, line[i], th.code_number);
                ++i;
            }
            continue;
        }
        if (is_ident_start(c)) {
            std::size_t j = i;
            while (j < line.size() && is_ident_char(line[j])) {
                ++j;
            }
            const std::u32string_view word = line.substr(i, j - i);
            const Style s = is_keyword(word) ? th.code_keyword : th.code;
            for (char32_t ch : word) {
                append_char_cells(out, ch, s);
            }
            i = j;
            continue;
        }
        append_char_cells(out, c, th.code);
        ++i;
    }
    return out;
}

std::vector<std::u32string> split_words(std::u32string_view s) {
    std::vector<std::u32string> words;
    std::u32string cur;
    for (char32_t c : s) {
        if (c == U' ') {
            if (!cur.empty()) {
                words.push_back(cur);
                cur.clear();
            }
        } else {
            cur.push_back(c);
        }
    }
    if (!cur.empty()) {
        words.push_back(cur);
    }
    return words;
}

std::vector<std::u32string> split_table_row(std::u32string_view row) {
    std::vector<std::u32string> cells;
    if (!row.empty() && row.front() == U'|') {
        row.remove_prefix(1);
    }
    if (!row.empty() && row.back() == U'|') {
        row.remove_suffix(1);
    }
    std::u32string cur;
    for (std::size_t i = 0; i < row.size(); ++i) {
        if (row[i] == U'\\' && i + 1 < row.size() && row[i + 1] == U'|') {
            cur.push_back(U'|');
            ++i;
        } else if (row[i] == U'|') {
            cells.push_back(cur);
            cur.clear();
        } else {
            cur.push_back(row[i]);
        }
    }
    cells.push_back(cur);
    for (std::u32string& c : cells) {
        while (!c.empty() && c.front() == U' ') {
            c.erase(0, 1);
        }
        while (!c.empty() && c.back() == U' ') {
            c.pop_back();
        }
    }
    return cells;
}

bool is_table_separator(std::u32string_view row) {
    bool dash = false;
    for (char32_t c : row) {
        if (c == U'-') {
            dash = true;
        } else if (c != U'|' && c != U':' && c != U' ') {
            return false;
        }
    }
    return dash;
}

class Layout {
public:
    // `image_rows` is the height available to each automatically sized image; 0 means "measuring":
    // images take no space so the rest of the slide can be measured first.
    Layout(const Theme& theme, const SlideSettings& settings, int full_width, int content_width, int area_height,
           double t, int image_rows, bool native)
        : th_(theme), st_(settings), full_w_(full_width), content_w_(content_width), area_h_(area_height), t_(t),
          image_rows_(image_rows), native_(native) {}

    void add(const Block& b);
    [[nodiscard]] const std::vector<Line>& lines() const { return lines_; }
    [[nodiscard]] bool live() const { return live_; }
    [[nodiscard]] const std::vector<Graphic>& graphics() const { return graphics_; }

private:
    // Native graphics: reserve blank rows and remember the picture for the GPU viewer.
    void push_graphic(Graphic::Kind kind, const Block& b, int cols, int rows, LineAlign align, int group) {
        Graphic g;
        g.kind = kind;
        g.block = &b;
        g.w = cols;
        g.h = rows;
        g.ink = th_.text.fg;
        g.t = t_;
        graphics_.push_back(g);
        for (int i = 0; i < rows; ++i) {
            push(repeat_cell(U' ', cols, th_.base), align, group);
            if (i == 0) {
                lines_.back().graphic = static_cast<int>(graphics_.size()) - 1;
            }
        }
    }

    void push(std::vector<Cell> cells, LineAlign align, int group) {
        Line l;
        l.cells = std::move(cells);
        l.align = align;
        l.group = group;
        l.step = step_;
        lines_.push_back(std::move(l));
    }
    int new_group() { return next_group_++; }
    [[nodiscard]] LineAlign text_align() const { return st_.align == Align::Center ? LineAlign::Center : LineAlign::Left; }
    [[nodiscard]] LineAlign heading_align() const { return st_.align == Align::Left ? LineAlign::Left : LineAlign::Center; }

    void add_heading(const Block& b);
    void add_paragraph(const Block& b);
    void add_list_item(const Block& b);
    void add_quote(const Block& b);
    void add_code(const Block& b);
    void add_rule();
    void add_table(const Block& b);
    void add_art(const Block& b);
    void add_animation(const Block& b);
    void add_marquee(const Block& b);
    void add_box(const Block& b);
    void add_image(const Block& b);
    void add_scene(const Block& b);

    const Theme& th_;
    const SlideSettings& st_;
    int full_w_;
    int content_w_;
    int area_h_;
    double t_;
    int image_rows_;
    bool native_;
    std::vector<Line> lines_;
    std::vector<Graphic> graphics_;
    bool live_ = false;
    int next_group_ = 0;
    int step_ = 0;
    bool has_prev_ = false;
    BlockKind prev_kind_ = BlockKind::Paragraph;
    int list_group_ = 0;
};

bool is_list(BlockKind k) {
    return k == BlockKind::Bullet || k == BlockKind::Numbered;
}

void Layout::add(const Block& b) {
    step_ = b.step;
    const bool prev_list = has_prev_ && is_list(prev_kind_);
    if (has_prev_ && !(is_list(b.kind) && prev_list)) {
        push({}, LineAlign::Left, new_group());
    }
    if (is_list(b.kind) && !prev_list) {
        list_group_ = new_group();
    }
    switch (b.kind) {
        case BlockKind::Heading: add_heading(b); break;
        case BlockKind::Paragraph: add_paragraph(b); break;
        case BlockKind::Bullet:
        case BlockKind::Numbered: add_list_item(b); break;
        case BlockKind::Quote: add_quote(b); break;
        case BlockKind::Code: add_code(b); break;
        case BlockKind::Rule: add_rule(); break;
        case BlockKind::Table: add_table(b); break;
        case BlockKind::Art: add_art(b); break;
        case BlockKind::Animation: add_animation(b); break;
        case BlockKind::Marquee: add_marquee(b); break;
        case BlockKind::Box: add_box(b); break;
        case BlockKind::Crawl: {
            // No perspective in a terminal: the crawl's paragraphs in a box, titles first.
            Block box = b;
            box.kind = BlockKind::Box;
            box.text.clear();
            for (std::u32string& l : box.lines) {
                std::size_t k = 0;
                while (k < l.size() && (l[k] == U'#' || l[k] == U' ')) {
                    ++k;
                }
                l.erase(0, k);
            }
            add_box(box);
            break;
        }
        case BlockKind::Image: add_image(b); break;
        case BlockKind::Scene: add_scene(b); break;
    }
    prev_kind_ = b.kind;
    has_prev_ = true;
}

void Layout::add_heading(const Block& b) {
    const std::u32string plain = plain_text(b.text);
    if (b.level == 1 && area_h_ >= 14 && big_text_supported(plain)) {
        // Pack words into lines of big text that fit the content width.
        std::vector<std::u32string> big_lines;
        std::u32string cur;
        bool ok = true;
        for (const std::u32string& word : split_words(plain)) {
            const std::u32string candidate = cur.empty() ? word : cur + U" " + word;
            if (big_text_width(candidate) <= content_w_) {
                cur = candidate;
                continue;
            }
            if (cur.empty() || big_text_width(word) > content_w_) {
                ok = false;
                break;
            }
            big_lines.push_back(cur);
            cur = word;
        }
        if (!cur.empty()) {
            big_lines.push_back(cur);
        }
        const int needed = static_cast<int>(big_lines.size()) * (kBigFontHeight + 1);
        if (ok && !big_lines.empty() && big_lines.size() <= 2 && needed <= area_h_ / 2 + 2) {
            for (std::size_t n = 0; n < big_lines.size(); ++n) {
                if (n > 0) {
                    push({}, LineAlign::Left, new_group());
                }
                std::vector<std::u32string> rows;
                render_big_text(big_lines[n], rows);
                const int g = new_group();
                for (std::size_t r = 0; r < rows.size(); ++r) {
                    std::vector<Cell> cells;
                    // Vertical gradient: brighter on top for a little depth.
                    Style s = th_.h1;
                    if (r >= 3 && !is_rgb(s.fg) && s.fg >= 0) {
                        s.attr = static_cast<std::uint8_t>(s.attr & ~kAttrBold);
                    }
                    for (char32_t ch : rows[r]) {
                        cells.push_back(Cell{ch, ch == U' ' ? th_.base : s});
                    }
                    push(std::move(cells), heading_align(), g);
                }
            }
            return;
        }
    }
    const Style style = b.level == 1 ? th_.h1 : b.level == 2 ? th_.h2 : th_.h3;
    const std::vector<std::vector<Cell>> rows = wrap_cells(spans_to_cells(parse_inline(b.text), style, th_), content_w_);
    for (const std::vector<Cell>& row : rows) {
        push(row, heading_align(), new_group());
    }
    if (b.level <= 2) {
        push(repeat_cell(b.level == 1 ? U'═' : U'─', max_width(rows), th_.rule), heading_align(), new_group());
    }
}

void Layout::add_paragraph(const Block& b) {
    const std::vector<std::vector<Cell>> rows = wrap_cells(spans_to_cells(parse_inline(b.text), th_.text, th_), content_w_);
    const int g = new_group();
    for (const std::vector<Cell>& row : rows) {
        push(row, text_align(), st_.align == Align::Center ? new_group() : g);
    }
}

void Layout::add_list_item(const Block& b) {
    static constexpr char32_t kBullets[] = {U'•', U'◦', U'▸', U'▪'};
    std::vector<Cell> prefix = repeat_cell(U' ', b.level * 3, th_.base);
    if (b.kind == BlockKind::Bullet) {
        prefix.push_back(Cell{kBullets[b.level % 4], th_.bullet});
    } else {
        for (char32_t c : utf8_decode(std::format("{}.", b.number))) {
            prefix.push_back(Cell{c, th_.bullet});
        }
    }
    prefix.push_back(Cell{U' ', th_.base});
    const int pw = cells_width(prefix);
    const std::vector<std::vector<Cell>> rows =
        wrap_cells(spans_to_cells(parse_inline(b.text), th_.text, th_), std::max(8, content_w_ - pw));
    for (std::size_t k = 0; k < rows.size(); ++k) {
        std::vector<Cell> line = k == 0 ? prefix : repeat_cell(U' ', pw, th_.base);
        line.insert(line.end(), rows[k].begin(), rows[k].end());
        push(std::move(line), text_align(), list_group_);
    }
}

void Layout::add_quote(const Block& b) {
    const int g = new_group();
    for (std::size_t p = 0; p < b.lines.size(); ++p) {
        if (p > 0) {
            push({Cell{U'▌', th_.quote_bar}}, text_align(), g);
        }
        const std::vector<std::vector<Cell>> rows =
            wrap_cells(spans_to_cells(parse_inline(b.lines[p]), th_.quote, th_), std::max(8, content_w_ - 2));
        for (const std::vector<Cell>& row : rows) {
            std::vector<Cell> line{Cell{U'▌', th_.quote_bar}, Cell{U' ', th_.base}};
            line.insert(line.end(), row.begin(), row.end());
            push(std::move(line), text_align(), g);
        }
    }
}

void Layout::add_code(const Block& b) {
    std::vector<std::vector<Cell>> rows;
    for (const std::u32string& l : b.lines) {
        rows.push_back(highlight_code(l, b.lang, th_));
    }
    const std::u32string label = b.lang.empty() ? std::u32string{} : utf8_decode(b.lang);
    int iw = std::max(max_width(rows), static_cast<int>(label.size()) + 4);
    iw = std::min(iw, std::max(4, content_w_ - 4));
    const int g = new_group();

    std::vector<Cell> top{Cell{U'╭', th_.code_border}};
    std::vector<Cell> bar = repeat_cell(U'─', iw + 2, th_.code_border);
    if (!label.empty()) {
        bar[1] = Cell{U' ', th_.code_border};
        for (std::size_t k = 0; k < label.size() && k + 3 < bar.size(); ++k) {
            bar[k + 2] = Cell{label[k], th_.accent};
        }
        if (label.size() + 3 < bar.size()) {
            bar[label.size() + 2] = Cell{U' ', th_.code_border};
        }
    }
    top.insert(top.end(), bar.begin(), bar.end());
    top.push_back(Cell{U'╮', th_.code_border});
    push(std::move(top), text_align(), g);

    for (std::vector<Cell>& row : rows) {
        clip_to(row, iw);
        pad_to(row, iw, th_.code);
        std::vector<Cell> line{Cell{U'│', th_.code_border}, Cell{U' ', th_.code}};
        line.insert(line.end(), row.begin(), row.end());
        line.push_back(Cell{U' ', th_.code});
        line.push_back(Cell{U'│', th_.code_border});
        push(std::move(line), text_align(), g);
    }
    std::vector<Cell> bottom{Cell{U'╰', th_.code_border}};
    const std::vector<Cell> bbar = repeat_cell(U'─', iw + 2, th_.code_border);
    bottom.insert(bottom.end(), bbar.begin(), bbar.end());
    bottom.push_back(Cell{U'╯', th_.code_border});
    push(std::move(bottom), text_align(), g);
}

void Layout::add_rule() {
    push(repeat_cell(U'─', std::max(3, content_w_ * 2 / 3), th_.rule), heading_align(), new_group());
}

void Layout::add_table(const Block& b) {
    std::vector<std::vector<std::vector<Cell>>> rows;
    bool has_header = false;
    for (std::size_t i = 0; i < b.lines.size(); ++i) {
        if (is_table_separator(b.lines[i])) {
            if (rows.size() == 1) {
                has_header = true;
            }
            continue;
        }
        std::vector<std::vector<Cell>> cells;
        for (const std::u32string& c : split_table_row(b.lines[i])) {
            cells.push_back(spans_to_cells(parse_inline(c), th_.text, th_));
        }
        rows.push_back(std::move(cells));
    }
    std::size_t ncols = 0;
    for (const auto& r : rows) {
        ncols = std::max(ncols, r.size());
    }
    if (ncols == 0) {
        return;
    }
    std::vector<int> widths(ncols, 1);
    for (const auto& r : rows) {
        for (std::size_t c = 0; c < r.size(); ++c) {
            widths[c] = std::max(widths[c], cells_width(r[c]));
        }
    }
    const int overhead = static_cast<int>(ncols) * 3 + 1;
    for (;;) {
        int total = overhead;
        std::size_t widest = 0;
        for (std::size_t c = 0; c < ncols; ++c) {
            total += widths[c];
            if (widths[c] > widths[widest]) {
                widest = c;
            }
        }
        if (total <= content_w_ || widths[widest] <= 3) {
            break;
        }
        --widths[widest];
    }

    const Style border = th_.table_border;
    const int g = new_group();
    // Horizontal border rows: 0 = top, 1 = below header, 2 = bottom.
    static constexpr char32_t kJoints[3][3] = {{U'┌', U'┬', U'┐'}, {U'├', U'┼', U'┤'}, {U'└', U'┴', U'┘'}};
    std::vector<Cell> borders[3];
    for (int k = 0; k < 3; ++k) {
        borders[k].push_back(Cell{kJoints[k][0], border});
        for (std::size_t c = 0; c < ncols; ++c) {
            const std::vector<Cell> seg = repeat_cell(U'─', widths[c] + 2, border);
            borders[k].insert(borders[k].end(), seg.begin(), seg.end());
            borders[k].push_back(Cell{c + 1 < ncols ? kJoints[k][1] : kJoints[k][2], border});
        }
    }
    push(borders[0], text_align(), g);
    for (std::size_t r = 0; r < rows.size(); ++r) {
        std::vector<Cell> line{Cell{U'│', border}};
        for (std::size_t c = 0; c < ncols; ++c) {
            std::vector<Cell> cell = c < rows[r].size() ? rows[r][c] : std::vector<Cell>{};
            if (r == 0 && has_header) {
                for (Cell& x : cell) {
                    x.style.fg = x.style.fg == th_.text.fg ? th_.table_header.fg : x.style.fg;
                    x.style.attr = static_cast<std::uint8_t>(x.style.attr | kAttrBold);
                }
            }
            clip_to(cell, widths[c]);
            pad_to(cell, widths[c], th_.base);
            line.push_back(Cell{U' ', th_.base});
            line.insert(line.end(), cell.begin(), cell.end());
            line.push_back(Cell{U' ', th_.base});
            line.push_back(Cell{U'│', border});
        }
        push(std::move(line), text_align(), g);
        if (r == 0 && has_header && rows.size() > 1) {
            push(borders[1], text_align(), g);
        }
    }
    push(borders[2], text_align(), g);
}

void Layout::add_art(const Block& b) {
    Style s = th_.art;
    if (b.color != kDefaultColor) {
        s.fg = b.color;
    }
    const int g = new_group();
    const LineAlign align = st_.align == Align::Left ? LineAlign::Left : LineAlign::Center;
    for (const std::u32string& l : b.lines) {
        push(spans_to_cells(parse_inline(l), s, th_), align, g);
    }
}

void Layout::add_animation(const Block& b) {
    if (b.frames.empty()) {
        return;
    }
    Style s = th_.art;
    if (b.color != kDefaultColor) {
        s.fg = b.color;
    }
    // Pre-render all frames so the block has a stable size while it animates.
    std::vector<std::vector<std::vector<Cell>>> frames;
    int width = 0;
    std::size_t height = 0;
    for (const std::vector<std::u32string>& f : b.frames) {
        std::vector<std::vector<Cell>> rows;
        for (const std::u32string& l : f) {
            rows.push_back(spans_to_cells(parse_inline(l), s, th_));
        }
        width = std::max(width, max_width(rows));
        height = std::max(height, rows.size());
        frames.push_back(std::move(rows));
    }
    const long n = static_cast<long>(frames.size());
    const long f = static_cast<long>(t_ * b.fps);
    const long idx = b.loop ? f % n : std::min(f, n - 1);
    live_ = live_ || (n > 1 && (b.loop || f < n - 1));
    const int g = new_group();
    const LineAlign align = st_.align == Align::Left ? LineAlign::Left : LineAlign::Center;
    const std::vector<std::vector<Cell>>& frame = frames[static_cast<std::size_t>(idx)];
    for (std::size_t r = 0; r < height; ++r) {
        std::vector<Cell> row = r < frame.size() ? frame[r] : std::vector<Cell>{};
        pad_to(row, width, th_.base);
        push(std::move(row), align, g);
    }
}

void Layout::add_marquee(const Block& b) {
    Style s = th_.accent;
    if (b.color != kDefaultColor) {
        s.fg = b.color;
    }
    std::vector<Cell> text = spans_to_cells(parse_inline(b.text), s, th_);
    if (text.empty()) {
        return;
    }
    const int gap = std::max(8, full_w_ / 3);
    const long period = static_cast<long>(text.size()) + gap;
    const long offset = static_cast<long>(t_ * b.speed) % period;
    std::vector<Cell> line;
    for (int x = 0; x < full_w_; ++x) {
        const long k = (x + offset) % period;
        line.push_back(k < static_cast<long>(text.size()) ? text[static_cast<std::size_t>(k)] : Cell{U' ', th_.base});
    }
    live_ = true;
    push(std::move(line), LineAlign::Full, new_group());
}

void Layout::add_box(const Block& b) {
    const std::vector<Cell> title = spans_to_cells(parse_inline(b.text), th_.box_title, th_);
    std::vector<std::vector<Cell>> paras;
    int natural = cells_width(title) + 2;
    for (const std::u32string& p : b.lines) {
        paras.push_back(spans_to_cells(parse_inline(p), th_.text, th_));
        natural = std::max(natural, cells_width(paras.back()));
    }
    const int iw = std::max(4, std::min(natural, content_w_ - 4));
    const int g = new_group();

    std::vector<Cell> top{Cell{U'╭', th_.box_border}};
    std::vector<Cell> bar = repeat_cell(U'─', iw + 2, th_.box_border);
    if (!title.empty()) {
        bar[1] = Cell{U' ', th_.box_border};
        std::size_t k = 0;
        for (; k < title.size() && k + 3 < bar.size(); ++k) {
            bar[k + 2] = title[k];
        }
        if (k + 2 < bar.size()) {
            bar[k + 2] = Cell{U' ', th_.box_border};
        }
    }
    top.insert(top.end(), bar.begin(), bar.end());
    top.push_back(Cell{U'╮', th_.box_border});
    push(std::move(top), text_align(), g);

    for (std::size_t p = 0; p < paras.size(); ++p) {
        std::vector<std::vector<Cell>> rows = wrap_cells(paras[p], iw);
        if (p > 0) {
            rows.insert(rows.begin(), std::vector<Cell>{});
        }
        for (std::vector<Cell>& row : rows) {
            pad_to(row, iw, th_.base);
            std::vector<Cell> line{Cell{U'│', th_.box_border}, Cell{U' ', th_.base}};
            line.insert(line.end(), row.begin(), row.end());
            line.push_back(Cell{U' ', th_.base});
            line.push_back(Cell{U'│', th_.box_border});
            push(std::move(line), text_align(), g);
        }
    }
    std::vector<Cell> bottom{Cell{U'╰', th_.box_border}};
    const std::vector<Cell> bbar = repeat_cell(U'─', iw + 2, th_.box_border);
    bottom.insert(bottom.end(), bbar.begin(), bbar.end());
    bottom.push_back(Cell{U'╯', th_.box_border});
    push(std::move(bottom), text_align(), g);
}

int resolve_dimension(const Dimension& d, int whole) {
    return d.percent ? std::max(1, whole * d.value / 100) : d.value;
}

void Layout::add_image(const Block& b) {
    const LineAlign align = st_.align == Align::Left ? LineAlign::Left : LineAlign::Center;
    const int g = new_group();
    if (!b.image) {
        const std::u32string msg = U"[image not found: " + utf8_decode(b.src) + U"]";
        push(wrap_cells(text_to_cells(msg, th_.footer), content_w_).front(), align, g);
        return;
    }
    if (image_rows_ > 0) {
        const Image& img = *b.image;
        const bool sized = b.width.value > 0 || b.height.value > 0;
        // Limits in cells. One cell column = one pixel wide, one cell row = two pixels tall,
        // which keeps the picture's aspect ratio on terminals with roughly 1:2 cells.
        int max_cols = content_w_;
        int max_rows = sized ? area_h_ : image_rows_;
        if (b.width.value > 0) {
            max_cols = std::min(full_w_, resolve_dimension(b.width, content_w_));
        }
        if (b.height.value > 0) {
            max_rows = std::min(area_h_, resolve_dimension(b.height, area_h_));
        }
        double scale = std::min(static_cast<double>(max_cols) / img.width(), 2.0 * max_rows / img.height());
        if (!sized && !img.is_vector()) {
            scale = std::min(scale, 1.0);  // automatic size never enlarges a small bitmap
        }
        const int cols = std::clamp(static_cast<int>(img.width() * scale + 0.5), 1, std::max(1, max_cols));
        const int pixel_rows = std::clamp(static_cast<int>(img.height() * scale + 0.5), 1, std::max(1, max_rows * 2));
        if (native_) {
            push_graphic(Graphic::Kind::Image, b, cols, (pixel_rows + 1) / 2, align, g);
        } else {
            for (std::vector<Cell>& row : img.cells(cols, pixel_rows, th_.base.bg)) {
                push(std::move(row), align, g);
            }
        }
    }
    if (!b.text.empty()) {
        Style caption = th_.footer;
        caption.attr = static_cast<std::uint8_t>(caption.attr | kAttrItalic);
        for (std::vector<Cell>& row : wrap_cells(spans_to_cells(parse_inline(b.text), caption, th_), content_w_)) {
            push(std::move(row), align, new_group());
        }
    }
}

void Layout::add_scene(const Block& b) {
    if (!b.scene || image_rows_ <= 0) {
        return;  // measuring pass: scenes take whatever height is left
    }
    const Scene& scene = *b.scene;
    const LineAlign align = st_.align == Align::Left ? LineAlign::Left : LineAlign::Center;
    int max_cols = content_w_;
    int max_rows = image_rows_;
    if (b.width.value > 0) {
        max_cols = std::min(full_w_, resolve_dimension(b.width, content_w_));
        max_rows = b.height.value > 0 ? max_rows : area_h_;
    }
    if (b.height.value > 0) {
        max_rows = std::min(area_h_, resolve_dimension(b.height, area_h_));
    }
    // Scenes are vector drawings: scale them up or down to fill the space, keeping proportions.
    const double scale = std::min(static_cast<double>(max_cols) / scene.width, 2.0 * max_rows / scene.height);
    const int cols = std::clamp(static_cast<int>(scene.width * scale + 0.5), 1, std::max(1, max_cols));
    const int pixel_rows = std::clamp(static_cast<int>(scene.height * scale + 0.5), 1, std::max(1, max_rows * 2));

    live_ = live_ || scene_is_live(scene, t_);
    if (native_) {
        push_graphic(Graphic::Kind::Scene, b, cols, (pixel_rows + 1) / 2, align, new_group());
        return;
    }
    Rgba ink{220, 220, 220, 255};
    int r = 0;
    int g = 0;
    int bl = 0;
    if (color_to_rgb(th_.text.fg, r, g, bl)) {
        ink = Rgba{static_cast<std::uint8_t>(r), static_cast<std::uint8_t>(g), static_cast<std::uint8_t>(bl), 255};
    }
    const std::vector<std::uint8_t> pixels = render_scene(scene, cols, pixel_rows, t_, ink);
    const int g_id = new_group();
    for (std::vector<Cell>& row : pixels_to_cells(pixels, cols, pixel_rows, th_.base.bg)) {
        push(std::move(row), align, g_id);
    }
}

void draw_chrome(Canvas& c, const Deck& deck, int index, const Theme& th) {
    const int w = c.width();
    const int h = c.height();
    const int n = static_cast<int>(deck.slides.size());
    const int filled = n > 0 ? (w * (index + 1) + n - 1) / n : 0;
    for (int x = 0; x < w; ++x) {
        c.put(x, h - 2, x < filled ? U'━' : U'─', x < filled ? th.progress_on : th.progress_off);
    }
    std::u32string left = U" " + plain_text(deck.title);
    if (!deck.author.empty()) {
        left += (deck.title.empty() ? U"" : U"  ·  ") + plain_text(deck.author);
    }
    const std::u32string right = utf8_decode(std::format("{} / {} ", index + 1, n));
    const int rw = text_width(right);
    c.write(w - rw, h - 1, right, th.footer);
    // Truncate the left part so it never overlaps the page counter.
    std::u32string clipped;
    int used = 0;
    for (char32_t ch : left) {
        const int cw = char_width(ch);
        if (used + cw > w - rw - 2) {
            break;
        }
        clipped.push_back(ch);
        used += cw;
    }
    c.write(0, h - 1, clipped, th.footer);
}

}  // namespace

bool is_theme_name(std::string_view name) {
    for (const ThemeSpec& s : kThemes) {
        if (s.name == name) {
            return true;
        }
    }
    return false;
}

std::string theme_names() {
    std::string out;
    for (const ThemeSpec& s : kThemes) {
        if (!out.empty()) {
            out += ", ";
        }
        out += s.name;
    }
    return out;
}

Theme theme_for(const SlideSettings& settings) {
    Theme t = build_theme(find_theme(settings.theme));
    apply_overrides(t, settings);
    return t;
}

namespace {

std::array<int, 3> resolve_rgb(Color c, std::array<int, 3> fallback) {
    std::array<int, 3> out{};
    if (c == kUnsetColor || !color_to_rgb(c, out[0], out[1], out[2])) {
        return fallback;
    }
    return out;
}

// Terminals: a still version of the backdrop, a gentle diagonal gradient from the base colour
// towards the accent colours, painted into every cell that shows the slide background.
void paint_backdrop(Canvas& canvas, const Backdrop& b) {
    const int w = canvas.width();
    const int h = canvas.height();
    const double k = 0.28 * std::min(1.0, b.intensity);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            Cell& cell = canvas.at(x, y);
            if (cell.style.bg != b.key) {
                continue;
            }
            const double u = (static_cast<double>(x) / std::max(1, w - 1) + static_cast<double>(y) / std::max(1, h - 1)) * 0.5;
            const std::array<int, 3>& tint = u < 0.5 ? b.colors[1] : b.colors[2];
            const double a = k * (u < 0.5 ? 1.0 - u * 2.0 : u * 2.0 - 1.0);
            int rgbv[3];
            for (std::size_t i = 0; i < 3; ++i) {
                rgbv[i] = static_cast<int>(std::lround(b.colors[0][i] * (1.0 - a) + tint[i] * a));
            }
            cell.style.bg = rgb(rgbv[0], rgbv[1], rgbv[2]);
        }
    }
}

}  // namespace

std::vector<Cell> highlight_code_line(std::u32string_view line, std::string_view lang, const Theme& theme) {
    return highlight_code(line, lang, theme);
}

std::vector<std::u32string> table_row_cells(std::u32string_view row) {
    return split_table_row(row);
}

bool table_row_is_separator(std::u32string_view row) {
    return is_table_separator(row);
}

bool backdrop_for(const SlideSettings& settings, Backdrop& out) {
    const int effect = settings.backdrop.empty() ? 0 : backdrop_index(settings.backdrop);
    if (effect == 0) {
        return false;
    }
    const Theme th = theme_for(settings);
    out.effect = effect;
    out.key = th.base.bg;
    // Unset colours: the theme's background (a dark grey for the terminal default) and its two
    // heading colours.
    const std::array<int, 3> base = resolve_rgb(th.base.bg, {19, 20, 26});
    out.colors[0] = resolve_rgb(settings.backdrop_colors[0], base);
    out.colors[1] = resolve_rgb(settings.backdrop_colors[1], resolve_rgb(th.h1.fg, {122, 162, 255}));
    out.colors[2] = resolve_rgb(settings.backdrop_colors[2], resolve_rgb(th.h2.fg, {198, 120, 221}));
    out.speed = settings.fx_params[backdrop_slot(0)];
    out.scale = settings.fx_params[backdrop_slot(1)];
    out.intensity = settings.fx_params[backdrop_slot(2)];
    return true;
}

RenderOutput render_slide(const Deck& deck, int index, int width, int height, int step, double t,
                          bool native_graphics) {
    RenderOutput out;
    if (deck.slides.empty() || index < 0 || index >= static_cast<int>(deck.slides.size())) {
        const Theme th = theme_for(deck.defaults);
        out.background = Canvas(width, height, th.base);
        out.frame = out.background;
        const std::u32string msg = U"(this deck has no slides)";
        out.frame.write((width - text_width(msg)) / 2, height / 2, msg, th.footer);
        return out;
    }
    const Slide& slide = deck.slides[static_cast<std::size_t>(index)];
    const Theme th = theme_for(slide.settings);
    const bool footer = slide.settings.footer && height >= 10;

    Canvas bg(width, height, th.base);
    if (footer) {
        draw_chrome(bg, deck, index, th);
    }

    const int margin = std::max(2, width / 12);
    const int content_w = std::max(10, width - 2 * margin);
    const int top = 1;
    const int bottom = footer ? height - 3 : height - 1;  // exclusive
    const int area = std::max(1, bottom - top);

    // Automatically sized images share whatever height the rest of the slide leaves free, so
    // lay the slide out once without them to measure that.
    int images = 0;
    for (const Block& b : slide.blocks) {
        if ((b.kind == BlockKind::Image && b.image) || (b.kind == BlockKind::Scene && b.scene)) {
            ++images;
        }
    }
    int image_rows = area;
    if (images > 0) {
        Layout probe(th, slide.settings, width, content_w, area, t, 0, native_graphics);
        for (const Block& b : slide.blocks) {
            probe.add(b);
        }
        image_rows = std::max(3, (area - static_cast<int>(probe.lines().size())) / images);
    }

    Layout layout(th, slide.settings, width, content_w, area, t, image_rows, native_graphics);
    for (const Block& b : slide.blocks) {
        layout.add(b);
    }
    out.live = layout.live();
    const std::vector<Line>& lines = layout.lines();

    int max_group = 0;
    for (const Line& l : lines) {
        max_group = std::max(max_group, l.group);
    }
    std::vector<int> group_width(static_cast<std::size_t>(max_group) + 1, 0);
    int left_w = 0;
    for (const Line& l : lines) {
        const std::size_t g = static_cast<std::size_t>(l.group);
        group_width[g] = std::max(group_width[g], cells_width(l.cells));
        if (l.align == LineAlign::Left) {
            left_w = std::max(left_w, cells_width(l.cells));
        }
    }
    const int left_x = slide.settings.align == Align::Left ? margin : margin + std::max(0, (content_w - left_w) / 2);

    const int total = static_cast<int>(lines.size());
    int y0 = top;
    if (total < area) {
        y0 = slide.settings.valign == VAlign::Middle ? top + (area - total) / 2 : top + std::min(1, area - total);
    }

    Canvas frame = bg;
    for (int i = 0; i < total; ++i) {
        const Line& l = lines[static_cast<std::size_t>(i)];
        const int y = y0 + i;
        if (y >= bottom) {
            break;
        }
        if (l.step > step) {
            continue;
        }
        int x = left_x;
        if (l.align == LineAlign::Full) {
            x = 0;
        } else if (l.align == LineAlign::Center) {
            x = std::max(0, (width - group_width[static_cast<std::size_t>(l.group)]) / 2);
        }
        frame.put_cells(x, y, l.cells);
        if (l.graphic >= 0) {
            Graphic g = layout.graphics()[static_cast<std::size_t>(l.graphic)];
            g.x = x;
            g.y = y;
            g.h = std::min(g.h, static_cast<double>(bottom - y));  // rows below the slide area are cut
            out.graphics.push_back(g);
        }
    }
    Backdrop backdrop;
    if (!native_graphics && backdrop_for(slide.settings, backdrop)) {
        paint_backdrop(frame, backdrop);
        paint_backdrop(bg, backdrop);
    }
    out.frame = std::move(frame);
    out.background = std::move(bg);
    out.chrome_rows = footer ? 2 : 0;
    return out;
}

}  // namespace ts
