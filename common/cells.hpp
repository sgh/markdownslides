#pragma once

// Colours, styled character cells (what the theme and the code highlighter describe text with)
// and UTF-8 conversion.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace mds {

enum Attr : std::uint8_t {
    kAttrBold = 1u << 0,
    kAttrDim = 1u << 1,
    kAttrItalic = 1u << 2,
    kAttrUnderline = 1u << 3,
    kAttrBlink = 1u << 4,
    kAttrReverse = 1u << 5,
    kAttrStrike = 1u << 6,
};

// Colour encoding: -1 = default (the theme decides), 0..255 = xterm palette index,
// kRgbFlag | 0xRRGGBB = 24-bit truecolour.
using Color = std::int32_t;
inline constexpr Color kDefaultColor = -1;
inline constexpr Color kRgbFlag = 0x1000000;

constexpr Color rgb(int r, int g, int b) noexcept {
    return kRgbFlag | ((r & 0xFF) << 16) | ((g & 0xFF) << 8) | (b & 0xFF);
}
constexpr bool is_rgb(Color c) noexcept {
    return c >= 0 && (c & kRgbFlag) != 0;
}

// The right half of a double-width character (emoji, CJK) is stored as a cell holding kWideTail.
inline constexpr char32_t kWideTail = U'\0';

// Column width of a code point: 0 (combining / zero-width), 1, or 2 (wide / emoji). Code panels
// and ASCII art are laid out in such columns.
int char_width(char32_t cp) noexcept;

// A cell style: colours (see Color) plus attributes.
struct Style {
    Color fg = kDefaultColor;
    Color bg = kDefaultColor;
    std::uint8_t attr = 0;
    friend bool operator==(const Style&, const Style&) = default;
};

struct Cell {
    char32_t ch = U' ';
    Style style{};
    friend bool operator==(const Cell&, const Cell&) = default;
};

// Converts any Color (palette index or truecolour) to RGB. Returns false for kDefaultColor.
bool color_to_rgb(Color c, int& r, int& g, int& b);

std::u32string utf8_decode(std::string_view in);
void utf8_append(std::string& out, char32_t cp);
std::string utf8_encode(std::u32string_view in);

// Converts text into cells (wide characters become lead + kWideTail, zero-width ones are dropped).
std::vector<Cell> text_to_cells(std::u32string_view text, Style style);
void append_char_cells(std::vector<Cell>& out, char32_t ch, Style style);

}  // namespace mds
