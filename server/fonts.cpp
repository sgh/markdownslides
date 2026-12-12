#include "fonts.hpp"

#include <algorithm>

#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H

namespace mds {

namespace {

// Emoji and pictographs: prefer a colour emoji font over whatever symbol font matches first.
bool emoji_like(char32_t cp) {
    return (cp >= 0x1F000 && cp <= 0x1FAFF) || (cp >= 0x2600 && cp <= 0x27BF) || (cp >= 0x2B00 && cp <= 0x2BFF);
}

std::string pattern_file(FcPattern* p, int& index) {
    FcChar8* file = nullptr;
    if (FcPatternGetString(p, FC_FILE, 0, &file) != FcResultMatch || file == nullptr) {
        return {};
    }
    index = 0;
    FcPatternGetInteger(p, FC_INDEX, 0, &index);
    return reinterpret_cast<const char*>(file);
}

std::string pattern_family(FcPattern* p) {
    FcChar8* family = nullptr;
    if (FcPatternGetString(p, FC_FAMILY, 0, &family) != FcResultMatch || family == nullptr) {
        return {};
    }
    return reinterpret_cast<const char*>(family);
}

}  // namespace

FontSet::FontSet() {
    FT_Init_FreeType(&library_);
    FcInit();
}

FontSet::~FontSet() {
    for (const Face& f : faces_) {
        if (f.face != nullptr) {
            FT_Done_Face(f.face);
        }
    }
    if (library_ != nullptr) {
        FT_Done_FreeType(library_);
    }
}

bool FontSet::open_face(const std::string& file, int index, Face& out) {
    FT_Face face = nullptr;
    if (library_ == nullptr || FT_New_Face(library_, file.c_str(), index, &face) != 0) {
        return false;
    }
    out.face = face;
    out.info.file = file;
    out.info.index = index;
    out.units_per_em = face->units_per_EM > 0 ? face->units_per_EM : 1000.0;
    if (!FT_IS_SCALABLE(face) && face->num_fixed_sizes > 0) {
        // Bitmap (colour emoji) fonts: measure at the largest strike.
        int best = 0;
        for (int i = 1; i < face->num_fixed_sizes; ++i) {
            if (face->available_sizes[i].y_ppem > face->available_sizes[best].y_ppem) {
                best = i;
            }
        }
        FT_Select_Size(face, best);
        out.bitmap_ppem = static_cast<double>(face->available_sizes[best].y_ppem) / 64.0;
    }
    return true;
}

bool FontSet::init(const std::string& sans, const std::string& mono, std::string& error) {
    sans_ = sans.empty() ? "sans-serif" : sans;
    mono_ = mono.empty() ? "monospace" : mono;
    for (int v = 0; v < 8; ++v) {
        const std::string& family = v < 4 ? sans_ : mono_;
        const bool bold = (v & 1) != 0;
        const bool italic = (v & 2) != 0;
        FcPattern* pat = FcNameParse(reinterpret_cast<const FcChar8*>(family.c_str()));
        FcPatternAddInteger(pat, FC_WEIGHT, bold ? FC_WEIGHT_BOLD : FC_WEIGHT_REGULAR);
        FcPatternAddInteger(pat, FC_SLANT, italic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
        FcConfigSubstitute(nullptr, pat, FcMatchPattern);
        FcDefaultSubstitute(pat);
        FcResult result = FcResultNoMatch;
        FcPattern* match = FcFontMatch(nullptr, pat, &result);
        FcPatternDestroy(pat);
        Face f;
        bool ok = false;
        if (match != nullptr) {
            int index = 0;
            const std::string file = pattern_file(match, index);
            f.info.family = pattern_family(match);
            FcPatternDestroy(match);
            ok = !file.empty() && open_face(file, index, f);
        }
        if (!ok) {
            if ((v & 3) == 0) {
                error = "no usable font for '" + family + "'";
                return false;
            }
            // Use the regular face of the role and synthesise the style.
            const Face& regular = faces_[static_cast<std::size_t>(v & 4)];
            if (!open_face(regular.info.file, regular.info.index, f)) {
                error = "cannot reopen '" + regular.info.file + "'";
                return false;
            }
            f.info.family = regular.info.family;
        }
        const FT_Long flags = f.face->style_flags;
        f.info.bold = bold;
        f.info.italic = italic;
        f.info.synthetic_bold = bold && (flags & FT_STYLE_FLAG_BOLD) == 0;
        f.info.synthetic_italic = italic && (flags & FT_STYLE_FLAG_ITALIC) == 0;
        faces_.push_back(std::move(f));
    }
    return true;
}

int FontSet::find_fallback(char32_t cp) {
    const auto hit = fallback_by_char_.find(cp);
    if (hit != fallback_by_char_.end()) {
        return hit->second;
    }
    int found = -1;
    const std::string families[2] = {emoji_like(cp) ? std::string("emoji") : sans_, sans_};
    for (const std::string& fam : families) {
        FcPattern* pat = FcNameParse(reinterpret_cast<const FcChar8*>(fam.c_str()));
        FcCharSet* cs = FcCharSetCreate();
        FcCharSetAddChar(cs, cp);
        FcPatternAddCharSet(pat, FC_CHARSET, cs);
        FcConfigSubstitute(nullptr, pat, FcMatchPattern);
        FcDefaultSubstitute(pat);
        FcResult result = FcResultNoMatch;
        FcFontSet* set = FcFontSort(nullptr, pat, FcTrue, nullptr, &result);
        FcCharSetDestroy(cs);
        FcPatternDestroy(pat);
        if (set == nullptr) {
            continue;
        }
        for (int i = 0; i < set->nfont && found < 0; ++i) {
            FcCharSet* fcs = nullptr;
            if (FcPatternGetCharSet(set->fonts[i], FC_CHARSET, 0, &fcs) != FcResultMatch || !FcCharSetHasChar(fcs, cp)) {
                continue;
            }
            int index = 0;
            const std::string file = pattern_file(set->fonts[i], index);
            if (file.empty()) {
                continue;
            }
            const std::string key = file + "#" + std::to_string(index);
            const auto known = fallback_by_file_.find(key);
            if (known != fallback_by_file_.end()) {
                found = known->second;
                break;
            }
            if (faces_.size() >= 250) {
                break;  // font ids are one byte
            }
            Face f;
            if (open_face(file, index, f)) {
                if (FT_Get_Char_Index(f.face, cp) == 0) {
                    FT_Done_Face(f.face);
                    continue;
                }
                f.info.family = pattern_family(set->fonts[i]);
                faces_.push_back(std::move(f));
                found = static_cast<int>(faces_.size()) - 1;
                fallback_by_file_[key] = found;
            }
        }
        FcFontSetDestroy(set);
        if (found >= 0) {
            break;
        }
    }
    fallback_by_char_[cp] = found;
    return found;
}

int FontSet::resolve(int id, char32_t ch) {
    if (id < 0 || id >= count()) {
        id = 0;
    }
    if (ch < 0x20 || FT_Get_Char_Index(faces_[static_cast<std::size_t>(id)].face, ch) != 0) {
        return id;
    }
    // The other main faces of the same role first (a symbol may exist only in the regular face).
    const int base = id & ~3;
    if (id != base && FT_Get_Char_Index(faces_[static_cast<std::size_t>(base)].face, ch) != 0) {
        return base;
    }
    const int fb = find_fallback(ch);
    return fb >= 0 ? fb : id;
}

double FontSet::advance(int id, char32_t ch) {
    if (id < 0 || id >= count()) {
        return 0.5;
    }
    Face& f = faces_[static_cast<std::size_t>(id)];
    const auto it = f.advances.find(ch);
    if (it != f.advances.end()) {
        return it->second;
    }
    double em = 0.5;
    const FT_UInt glyph = FT_Get_Char_Index(f.face, ch);
    if (f.bitmap_ppem > 0.0) {
        if (FT_Load_Glyph(f.face, glyph, FT_LOAD_DEFAULT | FT_LOAD_COLOR) == 0) {
            em = static_cast<double>(f.face->glyph->advance.x) / 64.0 / f.bitmap_ppem;
        }
    } else if (FT_Load_Glyph(f.face, glyph, FT_LOAD_NO_SCALE | FT_LOAD_NO_HINTING) == 0) {
        em = static_cast<double>(f.face->glyph->advance.x) / f.units_per_em;
    }
    if (f.info.synthetic_bold) {
        em += 0.02;  // the viewer's emboldening widens glyphs slightly
    }
    f.advances[ch] = em;
    return em;
}

double FontSet::kerning(int id, char32_t left, char32_t right) {
    if (id < 0 || id >= count()) {
        return 0.0;
    }
    const Face& f = faces_[static_cast<std::size_t>(id)];
    if (!FT_HAS_KERNING(f.face) || f.bitmap_ppem > 0.0) {
        return 0.0;
    }
    FT_Vector k{};
    if (FT_Get_Kerning(f.face, FT_Get_Char_Index(f.face, left), FT_Get_Char_Index(f.face, right), FT_KERNING_UNSCALED,
                       &k) != 0) {
        return 0.0;
    }
    return static_cast<double>(k.x) / f.units_per_em;
}

double FontSet::ascender(int id) const {
    if (id < 0 || id >= count()) {
        return 0.8;
    }
    const Face& f = faces_[static_cast<std::size_t>(id)];
    return f.face->ascender > 0 ? static_cast<double>(f.face->ascender) / f.units_per_em : 0.8;
}

double FontSet::descender(int id) const {
    if (id < 0 || id >= count()) {
        return 0.2;
    }
    const Face& f = faces_[static_cast<std::size_t>(id)];
    return f.face->descender < 0 ? static_cast<double>(-f.face->descender) / f.units_per_em : 0.2;
}

}  // namespace mds
