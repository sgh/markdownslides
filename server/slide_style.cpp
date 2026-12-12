#include "slide_style.hpp"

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

Theme build_theme(const ThemeColors& s) {
    Theme t;
    const Color bg = s.background;
    t.base = mk(s.text, bg);
    t.text = t.base;
    t.h1 = mk(s.h1, bg, kAttrBold);
    t.h2 = mk(s.h2, bg, kAttrBold);
    t.h3 = mk(s.h3, bg, kAttrBold);
    t.bullet = mk(s.bullet, bg, kAttrBold);
    t.code = mk(s.code, s.code_bg);
    t.code_border = mk(s.dim, bg);
    t.code_keyword = mk(s.h2, s.code_bg, kAttrBold);
    t.code_string = mk(s.bullet, s.code_bg);
    t.code_comment = mk(s.dim, s.code_bg, kAttrItalic);
    t.code_number = mk(s.h3, s.code_bg);
    t.inline_code = mk(s.code, s.code_bg);
    t.quote = mk(s.text, bg, kAttrItalic);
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
}  // namespace

Theme theme_for(const SlideSettings& settings) {
    ThemeColors colors;
    if (settings.theme_loaded) {
        colors = settings.theme_colors;
    } else if (!builtin_theme_colors(settings.theme, colors)) {
        builtin_theme_colors("default", colors);
    }
    Theme t = build_theme(colors);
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

}  // namespace ts
