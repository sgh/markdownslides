#include "image.hpp"

#include <stb/stb_image.h>

#if TS_HAVE_SVG
#include <cairo.h>
#include <librsvg/rsvg.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <fstream>
#include <iterator>
#include <memory>

namespace ts {

namespace {

// Bitmaps are shrunk to at most this many pixels per side on load: GPU viewers show them at
// full resolution, so keep enough for a 4K screen.
constexpr int kMaxStoredSide = 4096;
// Raster made for layout and terminal viewers from an SVG's intrinsic size.
constexpr int kMaxSvgBaseSide = 1024;
constexpr int kMaxSvgRenderSide = 8192;
constexpr std::size_t kMaxCacheEntries = 8;
constexpr int kAlphaThreshold = 128;

struct StbFree {
    void operator()(stbi_uc* p) const noexcept { stbi_image_free(p); }
};

// Box-filter resample. Colour is averaged weighted by alpha so transparent pixels don't bleed
// dark fringes into the result. Upscaling degenerates to nearest neighbour (crisp pixel art).
std::vector<std::uint8_t> resample(const std::vector<std::uint8_t>& src, int sw, int sh, int dw, int dh) {
    std::vector<std::uint8_t> out(static_cast<std::size_t>(dw) * static_cast<std::size_t>(dh) * 4);
    std::vector<int> x0(static_cast<std::size_t>(dw));
    std::vector<int> x1(static_cast<std::size_t>(dw));
    for (int x = 0; x < dw; ++x) {
        const std::size_t i = static_cast<std::size_t>(x);
        x0[i] = static_cast<int>(static_cast<long long>(x) * sw / dw);
        x1[i] = std::max(x0[i] + 1, static_cast<int>(static_cast<long long>(x + 1) * sw / dw));
    }
    for (int y = 0; y < dh; ++y) {
        const int y0 = static_cast<int>(static_cast<long long>(y) * sh / dh);
        const int y1 = std::max(y0 + 1, static_cast<int>(static_cast<long long>(y + 1) * sh / dh));
        for (int x = 0; x < dw; ++x) {
            const std::size_t xi = static_cast<std::size_t>(x);
            std::uint64_t r = 0;
            std::uint64_t g = 0;
            std::uint64_t b = 0;
            std::uint64_t a = 0;
            for (int sy = y0; sy < y1; ++sy) {
                const std::uint8_t* row = src.data() + static_cast<std::size_t>(sy) * static_cast<std::size_t>(sw) * 4;
                for (int sx = x0[xi]; sx < x1[xi]; ++sx) {
                    const std::uint8_t* p = row + static_cast<std::size_t>(sx) * 4;
                    r += static_cast<std::uint64_t>(p[0]) * p[3];
                    g += static_cast<std::uint64_t>(p[1]) * p[3];
                    b += static_cast<std::uint64_t>(p[2]) * p[3];
                    a += p[3];
                }
            }
            const std::uint64_t count = static_cast<std::uint64_t>(y1 - y0) * static_cast<std::uint64_t>(x1[xi] - x0[xi]);
            std::uint8_t* o = out.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(dw) + xi) * 4;
            if (a > 0) {
                o[0] = static_cast<std::uint8_t>(r / a);
                o[1] = static_cast<std::uint8_t>(g / a);
                o[2] = static_cast<std::uint8_t>(b / a);
            }
            o[3] = static_cast<std::uint8_t>(a / count);
        }
    }
    return out;
}

// One output pixel after alpha handling: either an opaque colour or transparent.
struct Pixel {
    Color color = kDefaultColor;
    bool opaque = false;
};

Pixel resolve_pixel(const std::uint8_t* p, bool have_bg, int br, int bgc, int bb) {
    Pixel px;
    const int a = p[3];
    if (have_bg) {
        px.opaque = true;
        px.color = rgb((p[0] * a + br * (255 - a)) / 255, (p[1] * a + bgc * (255 - a)) / 255,
                       (p[2] * a + bb * (255 - a)) / 255);
    } else if (a >= kAlphaThreshold) {
        px.opaque = true;
        px.color = rgb(p[0], p[1], p[2]);
    }
    return px;
}

}  // namespace

std::vector<std::vector<Cell>> pixels_to_cells(const std::vector<std::uint8_t>& px, int columns, int pixel_rows,
                                               Color background) {
    int br = 0;
    int bgc = 0;
    int bb = 0;
    const bool have_bg = color_to_rgb(background, br, bgc, bb);
    Style empty;
    empty.bg = background;

    const int rows = (pixel_rows + 1) / 2;
    std::vector<std::vector<Cell>> out(static_cast<std::size_t>(std::max(0, rows)));
    for (int row = 0; row < rows; ++row) {
        std::vector<Cell>& line = out[static_cast<std::size_t>(row)];
        line.reserve(static_cast<std::size_t>(columns));
        const int ty = row * 2;
        const int by = ty + 1;
        for (int x = 0; x < columns; ++x) {
            const std::size_t xi = static_cast<std::size_t>(x);
            const Pixel top = resolve_pixel(px.data() + (static_cast<std::size_t>(ty) * static_cast<std::size_t>(columns) + xi) * 4,
                                            have_bg, br, bgc, bb);
            Pixel bottom;  // transparent when the image has an odd number of pixel rows
            if (by < pixel_rows) {
                bottom = resolve_pixel(px.data() + (static_cast<std::size_t>(by) * static_cast<std::size_t>(columns) + xi) * 4,
                                       have_bg, br, bgc, bb);
            } else if (have_bg) {
                bottom.opaque = true;
                bottom.color = background;
            }
            Cell c{U' ', empty};
            if (top.opaque && bottom.opaque) {
                c = Cell{U'▀', Style{top.color, bottom.color, 0}};
            } else if (top.opaque) {
                c = Cell{U'▀', Style{top.color, background, 0}};
            } else if (bottom.opaque) {
                c = Cell{U'▄', Style{bottom.color, background, 0}};
            }
            line.push_back(c);
        }
    }
    return out;
}

namespace {

bool looks_like_svg(const std::string& path, const std::vector<char>& data) {
    if (path.ends_with(".svg") || path.ends_with(".SVG") || path.ends_with(".svgz")) {
        return true;
    }
    const std::string_view head(data.data(), std::min<std::size_t>(data.size(), 512));
    return head.find("<svg") != std::string_view::npos;
}

}  // namespace

#if TS_HAVE_SVG
namespace {

// Renders an SVG document into a w x h straight-RGBA buffer.
bool rasterize_svg(const std::string& svg, int w, int h, std::vector<std::uint8_t>& rgba, std::string& error) {
    GError* gerr = nullptr;
    RsvgHandle* handle =
        rsvg_handle_new_from_data(reinterpret_cast<const guint8*>(svg.data()), static_cast<gsize>(svg.size()), &gerr);
    if (handle == nullptr) {
        error = std::string("cannot parse SVG: ") + (gerr != nullptr ? gerr->message : "unknown error");
        if (gerr != nullptr) {
            g_error_free(gerr);
        }
        return false;
    }
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t* cr = cairo_create(surface);
    RsvgRectangle viewport{0.0, 0.0, static_cast<double>(w), static_cast<double>(h)};
    const gboolean ok = rsvg_handle_render_document(handle, cr, &viewport, &gerr);
    cairo_destroy(cr);
    cairo_surface_flush(surface);
    if (ok == FALSE) {
        error = std::string("cannot render SVG: ") + (gerr != nullptr ? gerr->message : "unknown error");
        if (gerr != nullptr) {
            g_error_free(gerr);
        }
        cairo_surface_destroy(surface);
        g_object_unref(handle);
        return false;
    }
    // Cairo ARGB32 is premultiplied, native-endian 0xAARRGGBB.
    const unsigned char* data = cairo_image_surface_get_data(surface);
    const int stride = cairo_image_surface_get_stride(surface);
    rgba.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4, 0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            std::uint32_t px = 0;
            std::memcpy(&px, data + static_cast<std::ptrdiff_t>(y) * stride + x * 4, 4);
            const std::uint32_t a = px >> 24;
            std::uint8_t* o = &rgba[(static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4];
            if (a == 0) {
                continue;
            }
            o[0] = static_cast<std::uint8_t>(std::min<std::uint32_t>(255, ((px >> 16) & 0xFF) * 255 / a));
            o[1] = static_cast<std::uint8_t>(std::min<std::uint32_t>(255, ((px >> 8) & 0xFF) * 255 / a));
            o[2] = static_cast<std::uint8_t>(std::min<std::uint32_t>(255, (px & 0xFF) * 255 / a));
            o[3] = static_cast<std::uint8_t>(a);
        }
    }
    cairo_surface_destroy(surface);
    g_object_unref(handle);
    return true;
}

}  // namespace
#endif

bool Image::load_svg(const std::string& data, std::string& error) {
#if TS_HAVE_SVG
    GError* gerr = nullptr;
    RsvgHandle* handle =
        rsvg_handle_new_from_data(reinterpret_cast<const guint8*>(data.data()), static_cast<gsize>(data.size()), &gerr);
    if (handle == nullptr) {
        error = std::string("cannot parse SVG: ") + (gerr != nullptr ? gerr->message : "unknown error");
        if (gerr != nullptr) {
            g_error_free(gerr);
        }
        return false;
    }
    double iw = 0.0;
    double ih = 0.0;
    if (rsvg_handle_get_intrinsic_size_in_pixels(handle, &iw, &ih) == FALSE || iw <= 0.0 || ih <= 0.0) {
        // Only a viewBox (or nothing): use its proportions at a moderate size.
        gboolean has_w = FALSE;
        gboolean has_h = FALSE;
        gboolean has_box = FALSE;
        RsvgLength lw{};
        RsvgLength lh{};
        RsvgRectangle box{};
        rsvg_handle_get_intrinsic_dimensions(handle, &has_w, &lw, &has_h, &lh, &has_box, &box);
        const double aspect = has_box && box.height > 0.0 ? box.width / box.height : 1.0;
        iw = aspect >= 1.0 ? 512.0 : 512.0 * aspect;
        ih = aspect >= 1.0 ? 512.0 / aspect : 512.0;
    }
    g_object_unref(handle);
    const double scale = std::min(1.0, std::min(kMaxSvgBaseSide / iw, kMaxSvgBaseSide / ih));
    const int w = std::max(1, static_cast<int>(std::lround(iw * scale)));
    const int h = std::max(1, static_cast<int>(std::lround(ih * scale)));
    std::vector<std::uint8_t> rgba;
    if (!rasterize_svg(data, w, h, rgba, error)) {
        return false;
    }
    svg_ = data;
    width_ = w;
    height_ = h;
    rgba_ = std::move(rgba);
    const std::lock_guard lock(cache_mutex_);
    cache_.clear();
    rasters_.clear();
    return true;
#else
    (void)data;
    error = "SVG support was not built in (needs librsvg)";
    return false;
#endif
}

bool Image::render_vector(int w, int h, std::vector<std::uint8_t>& rgba) const {
#if TS_HAVE_SVG
    if (svg_.empty() || w < 1 || h < 1 || w > kMaxSvgRenderSide || h > kMaxSvgRenderSide) {
        return false;
    }
    {
        const std::lock_guard lock(cache_mutex_);
        for (const RasterEntry& e : rasters_) {
            if (e.w == w && e.h == h) {
                rgba = e.rgba;
                return true;
            }
        }
    }
    std::string error;
    if (!rasterize_svg(svg_, w, h, rgba, error)) {
        return false;
    }
    const std::lock_guard lock(cache_mutex_);
    if (rasters_.size() >= kMaxCacheEntries) {
        rasters_.erase(rasters_.begin());
    }
    rasters_.push_back(RasterEntry{w, h, rgba});
    return true;
#else
    (void)w;
    (void)h;
    (void)rgba;
    return false;
#endif
}

bool Image::load(const std::string& path, std::string& error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "cannot open file";
        return false;
    }
    const std::vector<char> data{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    if (in.bad() || data.empty()) {
        error = data.empty() ? "file is empty" : "read error";
        return false;
    }
    if (looks_like_svg(path, data)) {
        return load_svg(std::string(data.begin(), data.end()), error);
    }
    svg_.clear();
    int w = 0;
    int h = 0;
    int channels = 0;
    const std::unique_ptr<stbi_uc, StbFree> pixels(
        stbi_load_from_memory(reinterpret_cast<const stbi_uc*>(data.data()), static_cast<int>(data.size()), &w, &h,
                              &channels, 4));
    if (!pixels || w <= 0 || h <= 0) {
        const char* reason = stbi_failure_reason();
        error = std::format("cannot decode image ({})", reason != nullptr ? reason : "unknown format");
        return false;
    }
    std::vector<std::uint8_t> rgba(pixels.get(), pixels.get() + static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4);
    if (w > kMaxStoredSide || h > kMaxStoredSide) {
        const double scale = std::min(static_cast<double>(kMaxStoredSide) / w, static_cast<double>(kMaxStoredSide) / h);
        const int nw = std::max(1, static_cast<int>(w * scale));
        const int nh = std::max(1, static_cast<int>(h * scale));
        rgba = resample(rgba, w, h, nw, nh);
        w = nw;
        h = nh;
    }
    width_ = w;
    height_ = h;
    rgba_ = std::move(rgba);
    const std::lock_guard lock(cache_mutex_);
    cache_.clear();
    return true;
}

std::vector<std::vector<Cell>> Image::cells(int columns, int pixel_rows, Color background) const {
    if (columns <= 0 || pixel_rows <= 0 || width_ <= 0 || height_ <= 0) {
        return {};
    }
    {
        const std::lock_guard lock(cache_mutex_);
        for (const CacheEntry& e : cache_) {
            if (e.columns == columns && e.pixel_rows == pixel_rows && e.background == background) {
                return e.rows;
            }
        }
    }

    std::vector<std::vector<Cell>> out = pixels_to_cells(resample(rgba_, width_, height_, columns, pixel_rows), columns, pixel_rows, background);

    const std::lock_guard lock(cache_mutex_);
    if (cache_.size() >= kMaxCacheEntries) {
        cache_.erase(cache_.begin());
    }
    CacheEntry entry;
    entry.columns = columns;
    entry.pixel_rows = pixel_rows;
    entry.background = background;
    entry.rows = out;
    cache_.push_back(std::move(entry));
    return out;
}

}  // namespace ts
