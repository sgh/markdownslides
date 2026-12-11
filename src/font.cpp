#include "font.hpp"

#include <cstring>

namespace ts {

namespace {

struct Glyph {
    char32_t ch;
    const char* rows[kBigFontHeight];
};

// clang-format off
constexpr Glyph kGlyphs[] = {
    {U'A', {" XXX ", "X   X", "XXXXX", "X   X", "X   X"}},
    {U'B', {"XXXX ", "X   X", "XXXX ", "X   X", "XXXX "}},
    {U'C', {" XXXX", "X    ", "X    ", "X    ", " XXXX"}},
    {U'D', {"XXXX ", "X   X", "X   X", "X   X", "XXXX "}},
    {U'E', {"XXXXX", "X    ", "XXXX ", "X    ", "XXXXX"}},
    {U'F', {"XXXXX", "X    ", "XXXX ", "X    ", "X    "}},
    {U'G', {" XXXX", "X    ", "X  XX", "X   X", " XXXX"}},
    {U'H', {"X   X", "X   X", "XXXXX", "X   X", "X   X"}},
    {U'I', {"XXX", " X ", " X ", " X ", "XXX"}},
    {U'J', {"    X", "    X", "    X", "X   X", " XXX "}},
    {U'K', {"X   X", "X  X ", "XXX  ", "X  X ", "X   X"}},
    {U'L', {"X    ", "X    ", "X    ", "X    ", "XXXXX"}},
    {U'M', {"X   X", "XX XX", "X X X", "X   X", "X   X"}},
    {U'N', {"X   X", "XX  X", "X X X", "X  XX", "X   X"}},
    {U'O', {" XXX ", "X   X", "X   X", "X   X", " XXX "}},
    {U'P', {"XXXX ", "X   X", "XXXX ", "X    ", "X    "}},
    {U'Q', {" XXX ", "X   X", "X X X", "X  X ", " XX X"}},
    {U'R', {"XXXX ", "X   X", "XXXX ", "X  X ", "X   X"}},
    {U'S', {" XXXX", "X    ", " XXX ", "    X", "XXXX "}},
    {U'T', {"XXXXX", "  X  ", "  X  ", "  X  ", "  X  "}},
    {U'U', {"X   X", "X   X", "X   X", "X   X", " XXX "}},
    {U'V', {"X   X", "X   X", "X   X", " X X ", "  X  "}},
    {U'W', {"X   X", "X   X", "X X X", "XX XX", "X   X"}},
    {U'X', {"X   X", " X X ", "  X  ", " X X ", "X   X"}},
    {U'Y', {"X   X", " X X ", "  X  ", "  X  ", "  X  "}},
    {U'Z', {"XXXXX", "   X ", "  X  ", " X   ", "XXXXX"}},
    {U'Æ', {" XXXXX", "X  X  ", "XXXXX ", "X  X  ", "X  XXX"}},
    {U'Ø', {" XXX ", "X  XX", "X X X", "XX  X", " XXX "}},
    {U'Å', {"  X  ", " X X ", " XXX ", "X   X", "X   X"}},
    {U'Ä', {"X   X", " XXX ", "X   X", "XXXXX", "X   X"}},
    {U'Ö', {"X   X", " XXX ", "X   X", "X   X", " XXX "}},
    {U'Ü', {"X   X", "     ", "X   X", "X   X", " XXX "}},
    {U'0', {" XXX ", "X  XX", "X X X", "XX  X", " XXX "}},
    {U'1', {" X ", "XX ", " X ", " X ", "XXX"}},
    {U'2', {"XXXX ", "    X", " XXX ", "X    ", "XXXXX"}},
    {U'3', {"XXXX ", "    X", " XXX ", "    X", "XXXX "}},
    {U'4', {"X   X", "X   X", "XXXXX", "    X", "    X"}},
    {U'5', {"XXXXX", "X    ", "XXXX ", "    X", "XXXX "}},
    {U'6', {" XXX ", "X    ", "XXXX ", "X   X", " XXX "}},
    {U'7', {"XXXXX", "    X", "   X ", "  X  ", "  X  "}},
    {U'8', {" XXX ", "X   X", " XXX ", "X   X", " XXX "}},
    {U'9', {" XXX ", "X   X", " XXXX", "    X", " XXX "}},
    {U' ', {"   ", "   ", "   ", "   ", "   "}},
    {U'!', {"X", "X", "X", " ", "X"}},
    {U'?', {"XXX ", "   X", " XX ", "    ", " X  "}},
    {U'.', {" ", " ", " ", " ", "X"}},
    {U',', {"  ", "  ", "  ", " X", "X "}},
    {U':', {" ", "X", " ", "X", " "}},
    {U';', {"  ", " X", "  ", " X", "X "}},
    {U'-', {"    ", "    ", "XXXX", "    ", "    "}},
    {U'+', {"     ", "  X  ", "XXXXX", "  X  ", "     "}},
    {U'=', {"    ", "XXXX", "    ", "XXXX", "    "}},
    {U'\'', {"X", "X", " ", " ", " "}},
    {U'"', {"X X", "X X", "   ", "   ", "   "}},
    {U'/', {"    X", "   X ", "  X  ", " X   ", "X    "}},
    {U'(', {" X", "X ", "X ", "X ", " X"}},
    {U')', {"X ", " X", " X", " X", "X "}},
    {U'_', {"    ", "    ", "    ", "    ", "XXXX"}},
    {U'#', {" X X ", "XXXXX", " X X ", "XXXXX", " X X "}},
    {U'&', {" XX  ", "X  X ", " XX X", "X  X ", " XX X"}},
    {U'*', {"     ", "X X X", " XXX ", "X X X", "     "}},
    {U'<', {"  X", " X ", "X  ", " X ", "  X"}},
    {U'>', {"X  ", " X ", "  X", " X ", "X  "}},
    {U'%', {"X   X", "   X ", "  X  ", " X   ", "X   X"}},
    {U'@', {" XXX ", "X X X", "X XXX", "X    ", " XXXX"}},
};
// clang-format on

char32_t to_upper(char32_t c) {
    if (c >= U'a' && c <= U'z') {
        return c - U'a' + U'A';
    }
    if (c >= 0xE0 && c <= 0xFE && c != 0xF7) {  // Latin-1 lower case (æ ø å ä ö ü ...)
        return c - 0x20;
    }
    return c;
}

const Glyph* find_glyph(char32_t c) {
    const char32_t u = to_upper(c);
    for (const Glyph& g : kGlyphs) {
        if (g.ch == u) {
            return &g;
        }
    }
    return nullptr;
}

int glyph_width(const Glyph& g) {
    return static_cast<int>(std::strlen(g.rows[0]));
}

}  // namespace

bool big_text_supported(std::u32string_view text) {
    for (char32_t c : text) {
        if (find_glyph(c) == nullptr) {
            return false;
        }
    }
    return !text.empty();
}

int big_text_width(std::u32string_view text) {
    int w = 0;
    for (char32_t c : text) {
        const Glyph* g = find_glyph(c);
        if (g != nullptr) {
            w += glyph_width(*g) + 1;
        }
    }
    return w > 0 ? w - 1 : 0;
}

bool render_big_text(std::u32string_view text, std::vector<std::u32string>& rows) {
    if (!big_text_supported(text)) {
        return false;
    }
    rows.assign(kBigFontHeight, std::u32string{});
    bool first = true;
    for (char32_t c : text) {
        const Glyph* g = find_glyph(c);
        for (int r = 0; r < kBigFontHeight; ++r) {
            if (!first) {
                rows[static_cast<std::size_t>(r)].push_back(U' ');
            }
            for (const char* p = g->rows[r]; *p != '\0'; ++p) {
                rows[static_cast<std::size_t>(r)].push_back(*p == 'X' ? U'█' : U' ');
            }
        }
        first = false;
    }
    return true;
}

}  // namespace ts
