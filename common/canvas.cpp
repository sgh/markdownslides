#include "canvas.hpp"

#include <algorithm>
#include <iterator>

namespace ts {

Canvas::Canvas(int width, int height, Style fill)
    : width_(std::max(0, width)),
      height_(std::max(0, height)),
      cells_(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_), Cell{U' ', fill}) {}

int Canvas::put(int x, int y, char32_t ch, Style style) {
    const int w = char_width(ch);
    if (w == 0) {
        return 0;
    }
    if (w == 2) {
        if (contains(x, y) && contains(x + 1, y)) {
            at(x, y) = Cell{ch, style};
            at(x + 1, y) = Cell{kWideTail, style};
        } else if (contains(x, y)) {
            at(x, y) = Cell{U' ', style};
        }
        return 2;
    }
    if (contains(x, y)) {
        at(x, y) = Cell{ch, style};
    }
    return 1;
}

void Canvas::put(int x, int y, const Cell& cell) {
    if (contains(x, y)) {
        at(x, y) = cell;
    }
}

int Canvas::write(int x, int y, std::u32string_view text, Style style) {
    int n = 0;
    for (char32_t ch : text) {
        n += put(x + n, y, ch, style);
    }
    return n;
}

void Canvas::put_cells(int x, int y, const std::vector<Cell>& cells) {
    for (std::size_t i = 0; i < cells.size(); ++i) {
        put(x + static_cast<int>(i), y, cells[i]);
    }
}

void Canvas::fill(char32_t ch, Style style) {
    std::fill(cells_.begin(), cells_.end(), Cell{ch, style});
}

void Canvas::fill_rect(int x, int y, int w, int h, char32_t ch, Style style) {
    for (int yy = y; yy < y + h; ++yy) {
        for (int xx = x; xx < x + w; ++xx) {
            put(xx, yy, ch, style);
        }
    }
}

void Canvas::normalize_wide() {
    for (int y = 0; y < height_; ++y) {
        int x = 0;
        while (x < width_) {
            Cell& c = at(x, y);
            if (c.ch == kWideTail) {
                c.ch = U' ';  // orphaned right half
                ++x;
            } else if (char_width(c.ch) == 2) {
                if (x + 1 < width_ && at(x + 1, y).ch == kWideTail) {
                    x += 2;
                } else {
                    c.ch = U' ';  // lost its right half
                    ++x;
                }
            } else {
                ++x;
            }
        }
    }
}

void Canvas::draw_box(int x, int y, int w, int h, Style style, BoxStyle kind) {
    if (w < 2 || h < 2) {
        return;
    }
    struct Glyphs {
        char32_t h, v, tl, tr, bl, br;
    };
    static constexpr Glyphs kTable[] = {
        {U'─', U'│', U'┌', U'┐', U'└', U'┘'},
        {U'━', U'┃', U'┏', U'┓', U'┗', U'┛'},
        {U'─', U'│', U'╭', U'╮', U'╰', U'╯'},
        {U'═', U'║', U'╔', U'╗', U'╚', U'╝'},
    };
    const Glyphs& g = kTable[static_cast<int>(kind)];
    for (int i = 1; i < w - 1; ++i) {
        put(x + i, y, g.h, style);
        put(x + i, y + h - 1, g.h, style);
    }
    for (int i = 1; i < h - 1; ++i) {
        put(x, y + i, g.v, style);
        put(x + w - 1, y + i, g.v, style);
    }
    put(x, y, g.tl, style);
    put(x + w - 1, y, g.tr, style);
    put(x, y + h - 1, g.bl, style);
    put(x + w - 1, y + h - 1, g.br, style);
}

std::u32string utf8_decode(std::string_view in) {
    std::u32string out;
    out.reserve(in.size());
    std::size_t i = 0;
    while (i < in.size()) {
        const auto c = static_cast<unsigned char>(in[i]);
        char32_t cp = 0;
        std::size_t extra = 0;
        if (c < 0x80) {
            cp = c;
        } else if ((c & 0xE0) == 0xC0) {
            cp = c & 0x1Fu;
            extra = 1;
        } else if ((c & 0xF0) == 0xE0) {
            cp = c & 0x0Fu;
            extra = 2;
        } else if ((c & 0xF8) == 0xF0) {
            cp = c & 0x07u;
            extra = 3;
        } else {
            out.push_back(U'�');
            ++i;
            continue;
        }
        bool ok = i + extra < in.size();
        for (std::size_t k = 1; ok && k <= extra; ++k) {
            const auto cc = static_cast<unsigned char>(in[i + k]);
            if ((cc & 0xC0) != 0x80) {
                ok = false;
            } else {
                cp = (cp << 6) | (cc & 0x3Fu);
            }
        }
        if (!ok) {
            out.push_back(U'�');
            ++i;
            continue;
        }
        out.push_back(cp);
        i += extra + 1;
    }
    return out;
}

void utf8_append(std::string& out, char32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x110000) {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        utf8_append(out, U'�');
    }
}

std::string utf8_encode(std::u32string_view in) {
    std::string out;
    out.reserve(in.size());
    for (char32_t c : in) {
        utf8_append(out, c);
    }
    return out;
}

namespace {

struct Range {
    char32_t first;
    char32_t last;
};

bool in_ranges(char32_t cp, const Range* ranges, std::size_t count) {
    std::size_t lo = 0;
    std::size_t hi = count;
    while (lo < hi) {
        const std::size_t mid = (lo + hi) / 2;
        if (cp < ranges[mid].first) {
            hi = mid;
        } else if (cp > ranges[mid].last) {
            lo = mid + 1;
        } else {
            return true;
        }
    }
    return false;
}

// Zero-width: combining marks, joiners, variation selectors, emoji skin-tone modifiers.
constexpr Range kZeroWidth[] = {
    {0x0300, 0x036F},   {0x0483, 0x0489},   {0x0591, 0x05BD},   {0x0610, 0x061A},   {0x064B, 0x065F},
    {0x200B, 0x200F},   {0x2028, 0x202E},   {0x2060, 0x2064},   {0x20D0, 0x20FF},   {0xFE00, 0xFE0F},
    {0xFE20, 0xFE2F},   {0xFEFF, 0xFEFF},   {0x1F3FB, 0x1F3FF}, {0xE0000, 0xE007F}, {0xE0100, 0xE01EF},
};

// East Asian Wide / Fullwidth and emoji with default emoji presentation (Unicode 15).
constexpr Range kWide[] = {
    {0x1100, 0x115F},   {0x231A, 0x231B},   {0x2329, 0x232A},   {0x23E9, 0x23EC},   {0x23F0, 0x23F0},
    {0x23F3, 0x23F3},   {0x25FD, 0x25FE},   {0x2614, 0x2615},   {0x2648, 0x2653},   {0x267F, 0x267F},
    {0x2693, 0x2693},   {0x26A1, 0x26A1},   {0x26AA, 0x26AB},   {0x26BD, 0x26BE},   {0x26C4, 0x26C5},
    {0x26CE, 0x26CE},   {0x26D4, 0x26D4},   {0x26EA, 0x26EA},   {0x26F2, 0x26F3},   {0x26F5, 0x26F5},
    {0x26FA, 0x26FA},   {0x26FD, 0x26FD},   {0x2705, 0x2705},   {0x270A, 0x270B},   {0x2728, 0x2728},
    {0x274C, 0x274C},   {0x274E, 0x274E},   {0x2753, 0x2755},   {0x2757, 0x2757},   {0x2795, 0x2797},
    {0x27B0, 0x27B0},   {0x27BF, 0x27BF},   {0x2B1B, 0x2B1C},   {0x2B50, 0x2B50},   {0x2B55, 0x2B55},
    {0x2E80, 0x303E},   {0x3041, 0x33FF},   {0x3400, 0x4DBF},   {0x4E00, 0x9FFF},   {0xA000, 0xA4CF},
    {0xA960, 0xA97F},   {0xAC00, 0xD7A3},   {0xF900, 0xFAFF},   {0xFE10, 0xFE19},   {0xFE30, 0xFE6F},
    {0xFF00, 0xFF60},   {0xFFE0, 0xFFE6},   {0x16FE0, 0x16FE4}, {0x17000, 0x18CFF}, {0x1B000, 0x1B2FF},
    {0x1F004, 0x1F004}, {0x1F0CF, 0x1F0CF}, {0x1F18E, 0x1F18E}, {0x1F191, 0x1F19A}, {0x1F200, 0x1F202},
    {0x1F210, 0x1F23B}, {0x1F240, 0x1F248}, {0x1F250, 0x1F251}, {0x1F260, 0x1F265}, {0x1F300, 0x1F320},
    {0x1F32D, 0x1F335}, {0x1F337, 0x1F37C}, {0x1F37E, 0x1F393}, {0x1F3A0, 0x1F3CA}, {0x1F3CF, 0x1F3D3},
    {0x1F3E0, 0x1F3F0}, {0x1F3F4, 0x1F3F4}, {0x1F3F8, 0x1F43E}, {0x1F440, 0x1F440}, {0x1F442, 0x1F4FC},
    {0x1F4FF, 0x1F53D}, {0x1F54B, 0x1F54E}, {0x1F550, 0x1F567}, {0x1F57A, 0x1F57A}, {0x1F595, 0x1F596},
    {0x1F5A4, 0x1F5A4}, {0x1F5FB, 0x1F64F}, {0x1F680, 0x1F6C5}, {0x1F6CC, 0x1F6CC}, {0x1F6D0, 0x1F6D2},
    {0x1F6D5, 0x1F6D7}, {0x1F6DC, 0x1F6DF}, {0x1F6EB, 0x1F6EC}, {0x1F6F4, 0x1F6FC}, {0x1F7E0, 0x1F7EB},
    {0x1F7F0, 0x1F7F0}, {0x1F90C, 0x1F93A}, {0x1F93C, 0x1F945}, {0x1F947, 0x1F9FF}, {0x1FA70, 0x1FA7C},
    {0x1FA80, 0x1FA88}, {0x1FA90, 0x1FABD}, {0x1FABF, 0x1FAC5}, {0x1FACE, 0x1FADB}, {0x1FAE0, 0x1FAE8},
    {0x1FAF0, 0x1FAF8}, {0x20000, 0x2FFFD}, {0x30000, 0x3FFFD},
};

}  // namespace

int char_width(char32_t cp) noexcept {
    if (cp == kWideTail) {
        return 1;
    }
    if (cp < 0x300) {
        return 1;
    }
    if (in_ranges(cp, kZeroWidth, std::size(kZeroWidth))) {
        return 0;
    }
    if (in_ranges(cp, kWide, std::size(kWide))) {
        return 2;
    }
    return 1;
}

void append_char_cells(std::vector<Cell>& out, char32_t ch, Style style) {
    const int w = char_width(ch);
    if (w == 0) {
        return;
    }
    out.push_back(Cell{ch, style});
    if (w == 2) {
        out.push_back(Cell{kWideTail, style});
    }
}

std::vector<Cell> text_to_cells(std::u32string_view text, Style style) {
    std::vector<Cell> out;
    out.reserve(text.size());
    for (char32_t ch : text) {
        append_char_cells(out, ch, style);
    }
    return out;
}

int text_width(std::u32string_view text) {
    int w = 0;
    for (char32_t ch : text) {
        w += char_width(ch);
    }
    return w;
}

bool color_to_rgb(Color c, int& r, int& g, int& b) {
    if (c < 0) {
        return false;
    }
    if (is_rgb(c)) {
        r = (c >> 16) & 0xFF;
        g = (c >> 8) & 0xFF;
        b = c & 0xFF;
        return true;
    }
    static constexpr int kBase16[16][3] = {
        {0, 0, 0},     {205, 0, 0},   {0, 205, 0},   {205, 205, 0},   {0, 0, 238},     {205, 0, 205},
        {0, 205, 205}, {229, 229, 229}, {127, 127, 127}, {255, 0, 0}, {0, 255, 0},     {255, 255, 0},
        {92, 92, 255}, {255, 0, 255}, {0, 255, 255}, {255, 255, 255},
    };
    const int i = c & 0xFF;
    if (i < 16) {
        r = kBase16[i][0];
        g = kBase16[i][1];
        b = kBase16[i][2];
    } else if (i < 232) {
        static constexpr int kLevels[6] = {0, 95, 135, 175, 215, 255};
        const int k = i - 16;
        r = kLevels[k / 36];
        g = kLevels[(k / 6) % 6];
        b = kLevels[k % 6];
    } else {
        r = g = b = 8 + 10 * (i - 232);
    }
    return true;
}

}  // namespace ts
