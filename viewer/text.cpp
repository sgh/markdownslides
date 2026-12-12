#include "text.hpp"

#include "protocol.hpp"

#define GL_GLEXT_PROTOTYPES 1
#include <GL/glcorearb.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include <fontconfig/fontconfig.h>
#include FT_OUTLINE_H

namespace mdsv {

FontStore::FontStore() {
    FT_Init_FreeType(&library_);
    FcInit();
}

FontStore::~FontStore() {
    clear();
    if (library_ != nullptr) {
        FT_Done_FreeType(library_);
    }
}

void FontStore::clear() {
    for (auto& entry : fonts_) {
        if (entry.second.face != nullptr) {
            FT_Done_Face(entry.second.face);
        }
    }
    fonts_.clear();
    ++generation_;
}

bool FontStore::add(int id, std::uint8_t flags, const std::string& family, int index, std::string bytes) {
    const auto old = fonts_.find(id);
    if (old != fonts_.end()) {
        if (old->second.face != nullptr) {
            FT_Done_Face(old->second.face);
        }
        fonts_.erase(old);
    }
    Font f;
    f.bytes = std::move(bytes);
    FT_Face face = nullptr;
    if (!f.bytes.empty()) {
        if (FT_New_Memory_Face(library_, reinterpret_cast<const FT_Byte*>(f.bytes.data()),
                               static_cast<FT_Long>(f.bytes.size()), index, &face) != 0) {
            face = nullptr;
        }
    }
    if (face == nullptr) {
        // Not sent (or unusable): find the family here.
        FcPattern* pat = FcNameParse(reinterpret_cast<const FcChar8*>(family.empty() ? "sans-serif" : family.c_str()));
        FcPatternAddInteger(pat, FC_WEIGHT, (flags & mds::proto::kFontBold) != 0 ? FC_WEIGHT_BOLD : FC_WEIGHT_REGULAR);
        FcPatternAddInteger(pat, FC_SLANT, (flags & mds::proto::kFontItalic) != 0 ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
        FcConfigSubstitute(nullptr, pat, FcMatchPattern);
        FcDefaultSubstitute(pat);
        FcResult result = FcResultNoMatch;
        FcPattern* match = FcFontMatch(nullptr, pat, &result);
        FcPatternDestroy(pat);
        if (match != nullptr) {
            FcChar8* file = nullptr;
            int idx = 0;
            FcPatternGetInteger(match, FC_INDEX, 0, &idx);
            if (FcPatternGetString(match, FC_FILE, 0, &file) == FcResultMatch && file != nullptr &&
                FT_New_Face(library_, reinterpret_cast<const char*>(file), idx, &face) != 0) {
                face = nullptr;
            }
            FcPatternDestroy(match);
        }
    }
    if (face == nullptr) {
        return false;
    }
    f.face = face;
    f.synthetic_bold = (flags & mds::proto::kFontSyntheticBold) != 0;
    f.synthetic_italic = (flags & mds::proto::kFontSyntheticItalic) != 0;
    if (!FT_IS_SCALABLE(face) && face->num_fixed_sizes > 0) {
        int best = 0;
        for (int i = 1; i < face->num_fixed_sizes; ++i) {
            if (face->available_sizes[i].y_ppem > face->available_sizes[best].y_ppem) {
                best = i;
            }
        }
        FT_Select_Size(face, best);
        f.color_bitmap = true;
        f.strike_ppem = static_cast<double>(face->available_sizes[best].y_ppem) / 64.0;
    }
    fonts_[id] = std::move(f);
    ++generation_;
    return true;
}

FontStore::Font* FontStore::get(int id) {
    const auto it = fonts_.find(id);
    return it == fonts_.end() ? nullptr : &it->second;
}

TextAtlas::~TextAtlas() {
    release();
}

void TextAtlas::release() {
    if (tex_ != 0) {
        glDeleteTextures(1, &tex_);
        tex_ = 0;
    }
    reset();
}

void TextAtlas::ensure_texture() {
    if (tex_ != 0) {
        return;
    }
    glGenTextures(1, &tex_);
    glBindTexture(GL_TEXTURE_2D, tex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kSize, kSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

void TextAtlas::reset() {
    cache_.clear();
    shelf_y_ = 0;
    shelf_h_ = 0;
    cursor_x_ = 0;
}

bool TextAtlas::place(int w, int h, int& x, int& y) {
    if (cursor_x_ + w + 1 > kSize) {
        shelf_y_ += shelf_h_ + 1;
        shelf_h_ = 0;
        cursor_x_ = 0;
    }
    if (shelf_y_ + h + 1 > kSize || w + 1 > kSize) {
        return false;
    }
    x = cursor_x_;
    y = shelf_y_;
    cursor_x_ += w + 1;
    shelf_h_ = std::max(shelf_h_, h);
    return true;
}

bool TextAtlas::glyph(FontStore& fonts, int font, char32_t ch, int px, Glyph& out) {
    if (fonts.generation() != fonts_generation_) {
        reset();
        fonts_generation_ = fonts.generation();
    }
    px = std::clamp(px, 2, 1000);
    const std::uint64_t key = (static_cast<std::uint64_t>(font & 0xFF) << 48) |
                              (static_cast<std::uint64_t>(px) << 32) | static_cast<std::uint64_t>(ch);
    const auto it = cache_.find(key);
    if (it != cache_.end()) {
        out = it->second;
        return true;
    }
    Glyph g;
    FontStore::Font* f = fonts.get(font);
    if (f == nullptr) {
        f = fonts.get(0);
    }
    if (f == nullptr || ch == U' ' || ch < 0x20) {
        cache_[key] = g;
        out = g;
        return true;
    }
    FT_Face face = f->face;
    const FT_UInt index = FT_Get_Char_Index(face, ch);
    std::vector<std::uint8_t> rgba;
    int w = 0;
    int h = 0;
    if (f->color_bitmap) {
        if (FT_Load_Glyph(face, index, FT_LOAD_COLOR) == 0 && face->glyph->bitmap.pixel_mode == FT_PIXEL_MODE_BGRA) {
            const FT_Bitmap& bm = face->glyph->bitmap;
            const double scale = px / std::max(1.0, f->strike_ppem);
            w = std::max(1, static_cast<int>(std::lround(bm.width * scale)));
            h = std::max(1, static_cast<int>(std::lround(bm.rows * scale)));
            rgba.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4, 0);
            // Box filter from the strike down to the requested size (premultiplied BGRA in).
            for (int y = 0; y < h; ++y) {
                const int sy0 = static_cast<int>(y / scale);
                const int sy1 = std::max(sy0 + 1, std::min(static_cast<int>(bm.rows), static_cast<int>((y + 1) / scale)));
                for (int x = 0; x < w; ++x) {
                    const int sx0 = static_cast<int>(x / scale);
                    const int sx1 = std::max(sx0 + 1, std::min(static_cast<int>(bm.width), static_cast<int>((x + 1) / scale)));
                    double acc[4] = {0, 0, 0, 0};
                    int n = 0;
                    for (int sy = sy0; sy < sy1 && sy < static_cast<int>(bm.rows); ++sy) {
                        const std::uint8_t* row = bm.buffer + static_cast<std::ptrdiff_t>(sy) * bm.pitch;
                        for (int sx = sx0; sx < sx1 && sx < static_cast<int>(bm.width); ++sx) {
                            const std::uint8_t* p = row + sx * 4;
                            acc[0] += p[2];
                            acc[1] += p[1];
                            acc[2] += p[0];
                            acc[3] += p[3];
                            ++n;
                        }
                    }
                    std::uint8_t* d = &rgba[(static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4];
                    for (int k = 0; k < 4; ++k) {
                        d[k] = static_cast<std::uint8_t>(n > 0 ? acc[k] / n : 0);
                    }
                }
            }
            g.left = static_cast<float>(face->glyph->bitmap_left * scale);
            g.top = static_cast<float>(face->glyph->bitmap_top * scale);
            g.color = true;
        }
    } else {
        if (f->pixel_size != px) {
            FT_Set_Pixel_Sizes(face, 0, static_cast<FT_UInt>(px));
            f->pixel_size = px;
        }
        if (FT_Load_Glyph(face, index, FT_LOAD_TARGET_LIGHT | FT_LOAD_NO_BITMAP) == 0 &&
            face->glyph->format == FT_GLYPH_FORMAT_OUTLINE) {
            if (f->synthetic_italic) {
                FT_Matrix shear{0x10000, 0x0366A, 0, 0x10000};  // ~12 degrees
                FT_Outline_Transform(&face->glyph->outline, &shear);
            }
            if (f->synthetic_bold) {
                FT_Outline_Embolden(&face->glyph->outline, std::max<FT_Pos>(32, px * 64 / 26));
            }
            if (FT_Render_Glyph(face->glyph, FT_RENDER_MODE_NORMAL) == 0) {
                const FT_Bitmap& bm = face->glyph->bitmap;
                w = static_cast<int>(bm.width);
                h = static_cast<int>(bm.rows);
                rgba.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4, 255);
                for (int y = 0; y < h; ++y) {
                    const std::uint8_t* row = bm.buffer + static_cast<std::ptrdiff_t>(y) * bm.pitch;
                    for (int x = 0; x < w; ++x) {
                        rgba[(static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4 + 3] = row[x];
                    }
                }
                g.left = static_cast<float>(face->glyph->bitmap_left);
                g.top = static_cast<float>(face->glyph->bitmap_top);
            }
        }
    }
    if (w > 0 && h > 0 && !rgba.empty()) {
        // Stored with a transparent border of kGlyphBorder pixels, written along with the glyph:
        // a glyph drawn scaled or at a sub-pixel position filters into it, never into whatever
        // was there before (the texture is not cleared when the atlas is reset).
        const int b = kGlyphBorder;
        const int bw = w + 2 * b;
        const int bh = h + 2 * b;
        int bx = 0;
        int by = 0;
        if (!place(bw, bh, bx, by)) {
            return false;
        }
        std::vector<std::uint8_t> padded(static_cast<std::size_t>(bw) * static_cast<std::size_t>(bh) * 4, 0);
        for (int y = 0; y < h; ++y) {
            std::copy_n(rgba.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w) * 4,
                        static_cast<std::size_t>(w) * 4,
                        padded.data() + (static_cast<std::size_t>(y + b) * static_cast<std::size_t>(bw) +
                                         static_cast<std::size_t>(b)) * 4);
        }
        ensure_texture();
        glBindTexture(GL_TEXTURE_2D, tex_);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexSubImage2D(GL_TEXTURE_2D, 0, bx, by, bw, bh, GL_RGBA, GL_UNSIGNED_BYTE, padded.data());
        g.x = bx + b;
        g.y = by + b;
        g.w = w;
        g.h = h;
    }
    cache_[key] = g;
    out = g;
    return true;
}

}  // namespace mdsv
