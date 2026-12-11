#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

struct FT_LibraryRec_;
struct FT_FaceRec_;

namespace ts {

enum class FontRole { Sans = 0, Mono = 1 };

// The fonts a GPU viewer's slides are laid out with. Text is measured here with FreeType, and the
// same font files are sent to the viewer, so what it draws matches the layout exactly.
//
// Ids 0..7 are the main faces: role * 4 + (bold ? 1 : 0) + (italic ? 2 : 0). Fallback faces for
// characters the main faces lack (emoji, CJK, symbols) get the following ids as they are needed.
class FontSet {
public:
    struct Info {
        std::string family;
        std::string file;
        int index = 0;  // face index inside the file (font collections)
        bool bold = false;
        bool italic = false;
        bool synthetic_bold = false;    // no real bold face: the viewer emboldens the outlines
        bool synthetic_italic = false;  // no real italic face: the viewer slants the outlines
    };

    FontSet();
    FontSet(const FontSet&) = delete;
    FontSet& operator=(const FontSet&) = delete;
    ~FontSet();

    // Loads the main faces for the two families. Returns false if not even a regular face loads.
    bool init(const std::string& sans, const std::string& mono, std::string& error);
    [[nodiscard]] const std::string& sans_family() const noexcept { return sans_; }
    [[nodiscard]] const std::string& mono_family() const noexcept { return mono_; }

    static int base_id(FontRole role, bool bold, bool italic) {
        return static_cast<int>(role) * 4 + (bold ? 1 : 0) + (italic ? 2 : 0);
    }
    // The face that draws `ch`: `id` itself, or a fallback that has the character.
    int resolve(int id, char32_t ch);
    // Metrics in em (multiply by the font size in pixels).
    double advance(int id, char32_t ch);
    double kerning(int id, char32_t left, char32_t right);
    [[nodiscard]] double ascender(int id) const;
    [[nodiscard]] double descender(int id) const;  // positive, below the baseline

    [[nodiscard]] int count() const noexcept { return static_cast<int>(faces_.size()); }
    [[nodiscard]] const Info& info(int id) const { return faces_[static_cast<std::size_t>(id)].info; }

private:
    struct Face {
        FT_FaceRec_* face = nullptr;
        Info info;
        double units_per_em = 1000.0;
        double bitmap_ppem = 0.0;  // colour bitmap fonts: the selected strike's size
        std::unordered_map<char32_t, double> advances;
    };

    bool open_face(const std::string& file, int index, Face& out);
    int find_fallback(char32_t ch);

    FT_LibraryRec_* library_ = nullptr;
    std::string sans_;
    std::string mono_;
    std::vector<Face> faces_;
    std::map<std::string, int> fallback_by_file_;
    std::unordered_map<char32_t, int> fallback_by_char_;
};

}  // namespace ts
