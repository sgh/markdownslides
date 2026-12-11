#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ts {

enum Attr : std::uint8_t {
    kAttrBold = 1u << 0,
    kAttrDim = 1u << 1,
    kAttrItalic = 1u << 2,
    kAttrUnderline = 1u << 3,
    kAttrBlink = 1u << 4,
    kAttrReverse = 1u << 5,
    kAttrStrike = 1u << 6,
};

// Colour encoding: -1 = terminal default, 0..255 = xterm palette index,
// kRgbFlag | 0xRRGGBB = 24-bit truecolour.
using Color = std::int32_t;
inline constexpr Color kDefaultColor = -1;
inline constexpr Color kRgbFlag = 0x1000000;
// Only used by GPU overlay (HUD) layers: the cell's background lets the layers below show through.
inline constexpr Color kTransparentColor = -3;

constexpr Color rgb(int r, int g, int b) noexcept {
    return kRgbFlag | ((r & 0xFF) << 16) | ((g & 0xFF) << 8) | (b & 0xFF);
}
constexpr bool is_rgb(Color c) noexcept {
    return c >= 0 && (c & kRgbFlag) != 0;
}

// The right half of a double-width character (emoji, CJK) is stored as a cell holding kWideTail.
inline constexpr char32_t kWideTail = U'\0';

// Terminal column width of a code point: 0 (combining / zero-width), 1, or 2 (wide / emoji).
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

enum class BoxStyle { Light, Heavy, Rounded, Double };

// A fixed-size grid of styled character cells. Every cell is assumed to be one column wide.
class Canvas {
public:
    Canvas() = default;
    Canvas(int width, int height, Style fill = {});

    [[nodiscard]] int width() const noexcept { return width_; }
    [[nodiscard]] int height() const noexcept { return height_; }
    [[nodiscard]] bool empty() const noexcept { return cells_.empty(); }
    [[nodiscard]] bool contains(int x, int y) const noexcept {
        return x >= 0 && y >= 0 && x < width_ && y < height_;
    }
    [[nodiscard]] bool same_size(const Canvas& other) const noexcept {
        return width_ == other.width_ && height_ == other.height_;
    }

    Cell& at(int x, int y) { return cells_[index(x, y)]; }
    [[nodiscard]] const Cell& at(int x, int y) const { return cells_[index(x, y)]; }

    // Places a character, writing a kWideTail cell to the right of double-width characters.
    // Returns the number of columns used.
    int put(int x, int y, char32_t ch, Style style);
    void put(int x, int y, const Cell& cell);
    int write(int x, int y, std::u32string_view text, Style style);
    void put_cells(int x, int y, const std::vector<Cell>& cells);
    void fill(char32_t ch, Style style);
    void fill_rect(int x, int y, int w, int h, char32_t ch, Style style);
    // Repairs double-width pairs broken by effects that move or replace individual cells.
    void normalize_wide();
    void draw_box(int x, int y, int w, int h, Style style, BoxStyle kind);

    friend bool operator==(const Canvas&, const Canvas&) = default;

private:
    [[nodiscard]] std::size_t index(int x, int y) const noexcept {
        return static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) + static_cast<std::size_t>(x);
    }

    int width_ = 0;
    int height_ = 0;
    std::vector<Cell> cells_;
};

// Converts any Color (palette index or truecolour) to RGB. Returns false for kDefaultColor.
bool color_to_rgb(Color c, int& r, int& g, int& b);

std::u32string utf8_decode(std::string_view in);
void utf8_append(std::string& out, char32_t cp);
std::string utf8_encode(std::u32string_view in);

// Converts text into cells (wide characters become lead + kWideTail, zero-width ones are dropped).
std::vector<Cell> text_to_cells(std::u32string_view text, Style style);
void append_char_cells(std::vector<Cell>& out, char32_t ch, Style style);
int text_width(std::u32string_view text);

}  // namespace ts
