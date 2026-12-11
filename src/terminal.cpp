#include "terminal.hpp"

#include <format>
#include <iterator>

namespace ts {

namespace {

void append_color(std::string& out, Color c, bool foreground) {
    if (c < 0) {
        return;
    }
    if (is_rgb(c)) {
        std::format_to(std::back_inserter(out), ";{};2;{};{};{}", foreground ? 38 : 48, (c >> 16) & 0xFF,
                       (c >> 8) & 0xFF, c & 0xFF);
    } else {
        std::format_to(std::back_inserter(out), ";{};5;{}", foreground ? 38 : 48, c & 0xFF);
    }
}

// Never let control characters from content reach the client terminal.
char32_t printable(char32_t ch) {
    if (ch < 0x20 || (ch >= 0x7F && ch < 0xA0)) {
        return U'?';
    }
    return ch;
}

// Shortest SGR that turns style `from` into `to`. Attribute changes need a reset (there is no
// portable "bold off" that leaves dim alone), but pure colour changes only send the colour(s)
// that differ, which matters for images and scenes where neighbouring cells differ only in colour.
void append_sgr_delta(std::string& out, const Style& from, const Style& to) {
    if (from.attr != to.attr) {
        append_sgr(out, to);
        return;
    }
    std::string params;
    if (from.fg != to.fg) {
        if (to.fg < 0) {
            params += ";39";
        } else {
            append_color(params, to.fg, true);
        }
    }
    if (from.bg != to.bg) {
        if (to.bg < 0) {
            params += ";49";
        } else {
            append_color(params, to.bg, false);
        }
    }
    if (!params.empty()) {
        out += "\x1b[";
        out.append(params, 1, std::string::npos);  // drop the leading ';'
        out += 'm';
    }
}

}  // namespace

void append_sgr(std::string& out, const Style& s) {
    out += "\x1b[0";
    if ((s.attr & kAttrBold) != 0) {
        out += ";1";
    }
    if ((s.attr & kAttrDim) != 0) {
        out += ";2";
    }
    if ((s.attr & kAttrItalic) != 0) {
        out += ";3";
    }
    if ((s.attr & kAttrUnderline) != 0) {
        out += ";4";
    }
    if ((s.attr & kAttrBlink) != 0) {
        out += ";5";
    }
    if ((s.attr & kAttrReverse) != 0) {
        out += ";7";
    }
    if ((s.attr & kAttrStrike) != 0) {
        out += ";9";
    }
    append_color(out, s.fg, true);
    append_color(out, s.bg, false);
    out += 'm';
}

std::string ScreenEncoder::encode(const Canvas& input) {
    Canvas frame = input;
    frame.normalize_wide();

    std::string out;
    const bool full = !valid_ || !prev_.same_size(frame);
    if (full) {
        out += "\x1b[0m\x1b[H\x1b[2J";
    }
    int cx = -1;
    int cy = -1;
    bool have_style = false;
    Style cur;
    for (int y = 0; y < frame.height(); ++y) {
        int x = 0;
        while (x < frame.width()) {
            const Cell& c = frame.at(x, y);
            const bool wide = char_width(c.ch) == 2;  // normalized: a kWideTail always follows
            const int span = wide ? 2 : 1;
            bool changed = full || prev_.at(x, y) != c;
            if (!changed && wide) {
                changed = prev_.at(x + 1, y) != frame.at(x + 1, y);
            }
            if (changed) {
                if (cy == y && cx >= 0 && x > cx) {
                    std::format_to(std::back_inserter(out), "\x1b[{}C", x - cx);  // forward on the same row
                } else if (cx != x || cy != y) {
                    std::format_to(std::back_inserter(out), "\x1b[{};{}H", y + 1, x + 1);
                }
                if (!have_style) {
                    append_sgr(out, c.style);
                    cur = c.style;
                    have_style = true;
                } else if (cur != c.style) {
                    append_sgr_delta(out, cur, c.style);
                    cur = c.style;
                }
                utf8_append(out, printable(c.ch == kWideTail ? U' ' : c.ch));
                cx = x + span;
                cy = y;
            }
            x += span;
        }
    }
    prev_ = std::move(frame);
    valid_ = true;
    return out;
}

std::string terminal_init(std::u32string_view title) {
    std::string out;
    out += "\x1b[?1049h";  // alternate screen
    out += "\x1b[?25l";    // hide cursor
    out += "\x1b[?7l";     // no auto-wrap (lets us write the bottom-right cell)
    out += "\x1b[0m\x1b[H\x1b[2J";
    if (!title.empty()) {
        out += "\x1b]0;";
        for (char32_t c : title) {
            utf8_append(out, printable(c));
        }
        out += '\x07';
    }
    return out;
}

std::string terminal_restore() {
    return "\x1b[0m\x1b[H\x1b[2J\x1b[?7h\x1b[?25h\x1b[?1049l";
}

std::string canvas_to_text(const Canvas& input, bool ansi) {
    Canvas canvas = input;
    canvas.normalize_wide();
    std::string out;
    for (int y = 0; y < canvas.height(); ++y) {
        std::string line;
        bool have_style = false;
        Style cur;
        for (int x = 0; x < canvas.width(); ++x) {
            const Cell& c = canvas.at(x, y);
            if (c.ch == kWideTail) {
                continue;
            }
            if (ansi && (!have_style || cur != c.style)) {
                append_sgr(line, c.style);
                cur = c.style;
                have_style = true;
            }
            utf8_append(line, printable(c.ch));
        }
        if (ansi) {
            line += "\x1b[0m";
        } else {
            while (!line.empty() && line.back() == ' ') {
                line.pop_back();
            }
        }
        out += line;
        out += '\n';
    }
    return out;
}

}  // namespace ts
