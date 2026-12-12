#pragma once

#include "canvas.hpp"

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace ts {

// A decoded bitmap (straight, non-premultiplied RGBA, 8 bits per channel) that is rendered as
// half-block characters: every cell shows two vertically stacked pixels via '▀' with the top
// pixel as foreground and the bottom pixel as background colour.
class Image {
public:
    Image() = default;
    Image(const Image&) = delete;
    Image& operator=(const Image&) = delete;

    [[nodiscard]] int width() const noexcept { return width_; }
    [[nodiscard]] int height() const noexcept { return height_; }
    // Straight RGBA, width() * height() * 4 bytes.
    [[nodiscard]] const std::vector<std::uint8_t>& rgba() const noexcept { return rgba_; }

    // Decodes PNG, JPEG, GIF (first frame), BMP or SVG. Very large bitmaps are shrunk on load.
    // An SVG keeps its source: width()/height()/rgba() describe a raster at its intrinsic size,
    // and render_vector() draws it afresh at any size.
    bool load(const std::string& path, std::string& error);
    bool load_svg(const std::string& data, std::string& error);

    // True for SVG images (resolution independent).
    [[nodiscard]] bool is_vector() const noexcept { return !svg_.empty(); }
    // Renders an SVG at exactly `w` x `h` pixels (straight RGBA). Results are cached; safe to call
    // from several threads. Returns false for bitmaps or on failure.
    bool render_vector(int w, int h, std::vector<std::uint8_t>& rgba) const;

    // Cell rows for the image scaled to `columns` x `pixel_rows` pixels (one pixel per column,
    // two pixels per row). Transparent pixels are blended onto `background`, or left showing the
    // terminal's own background when that colour is the terminal default. Results are cached,
    // so rendering the same size every frame is cheap; safe to call from several threads.
    std::vector<std::vector<Cell>> cells(int columns, int pixel_rows, Color background) const;

private:
    struct CacheEntry {
        int columns = 0;
        int pixel_rows = 0;
        Color background = kDefaultColor;
        std::vector<std::vector<Cell>> rows;
    };

    int width_ = 0;
    int height_ = 0;
    std::vector<std::uint8_t> rgba_;
    struct RasterEntry {
        int w = 0;
        int h = 0;
        std::vector<std::uint8_t> rgba;
    };

    std::string svg_;
    mutable std::mutex cache_mutex_;
    mutable std::vector<CacheEntry> cache_;
    mutable std::vector<RasterEntry> rasters_;
};

// Converts straight RGBA pixels (columns x pixel_rows) into rows of half-block cells. Transparent
// pixels are blended onto `background`, or left empty when it is the terminal default colour.
std::vector<std::vector<Cell>> pixels_to_cells(const std::vector<std::uint8_t>& rgba, int columns, int pixel_rows,
                                               Color background);

}  // namespace ts
