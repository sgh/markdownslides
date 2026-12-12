#pragma once

#include "gpu.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>

#include <ft2build.h>
#include FT_FREETYPE_H

namespace mdsv {

// Fonts the server laid the slides out with, by id. Faces arrive as file data (so metrics match
// the server's exactly); a face sent without data is looked up locally by family name.
class FontStore {
public:
    FontStore();
    FontStore(const FontStore&) = delete;
    FontStore& operator=(const FontStore&) = delete;
    ~FontStore();

    void clear();
    bool add(int id, std::uint8_t flags, const std::string& family, int index, std::string bytes);

    struct Font {
        FT_Face face = nullptr;
        std::string bytes;  // must outlive the face
        bool synthetic_bold = false;
        bool synthetic_italic = false;
        bool color_bitmap = false;
        double strike_ppem = 0.0;
        int pixel_size = 0;  // size currently set on the face
    };
    Font* get(int id);
    [[nodiscard]] std::uint32_t generation() const noexcept { return generation_; }

private:
    FT_Library library_ = nullptr;
    std::map<int, Font> fonts_;
    std::uint32_t generation_ = 1;  // changes whenever fonts change (glyph caches are stale)
};

// One texture of glyph images, packed in shelves. Outline glyphs are stored as white with
// coverage in alpha; colour glyphs (emoji) as premultiplied RGBA.
class TextAtlas {
public:
    static constexpr int kSize = 4096;
    // Transparent pixels kept around every glyph (Glyph::x/y/w/h are the glyph's own). Quads
    // include kQuadBorder of them, one less: a glyph drawn scaled or between pixels filters up to
    // half a texel past its quad, and that must still be this border, not what lies beyond it (the
    // texture is not cleared when the atlas is reset, so it may be part of an old glyph).
    static constexpr int kGlyphBorder = 2;
    static constexpr int kQuadBorder = 1;

    struct Glyph {
        int x = 0;  // position in the atlas
        int y = 0;
        int w = 0;  // 0 for glyphs without pixels (spaces)
        int h = 0;
        float left = 0.0f;  // offset of the image from the pen position, y up
        float top = 0.0f;
        bool color = false;
    };

    TextAtlas() = default;
    TextAtlas(const TextAtlas&) = delete;
    TextAtlas& operator=(const TextAtlas&) = delete;
    ~TextAtlas();

    // Finds or rasterises a glyph at `px` pixels. Returns false if the atlas is full: reset() it
    // and redraw everything.
    bool glyph(FontStore& fonts, int font, char32_t ch, int px, Glyph& out);
    void reset();
    // The device its texture lives on; set before the first glyph().
    void attach(GpuDevice& device) noexcept { device_ = &device; }
    void release();  // deletes the texture (while the device is alive)
    [[nodiscard]] TextureId texture() const noexcept { return tex_; }

private:
    bool place(int w, int h, int& x, int& y);
    void ensure_texture();

    GpuDevice* device_ = nullptr;
    TextureId tex_ = 0;
    int shelf_y_ = 0;
    int shelf_h_ = 0;
    int cursor_x_ = 0;
    std::uint32_t fonts_generation_ = 0;
    std::unordered_map<std::uint64_t, Glyph> cache_;
};

}  // namespace mdsv
