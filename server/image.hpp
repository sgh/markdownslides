#pragma once

#include "cells.hpp"

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace mds {

// A decoded picture (straight, non-premultiplied RGBA, 8 bits per channel), or an SVG rendered at
// the size it is shown at; sent to the viewer as a bitmap.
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

private:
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
    mutable std::vector<RasterEntry> rasters_;
};

}  // namespace mds
