#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace ts {

inline constexpr int kBigFontHeight = 5;

// True if every character of `text` has a glyph in the big block font.
bool big_text_supported(std::u32string_view text);
// Width in columns of `text` rendered with the big block font.
int big_text_width(std::u32string_view text);
// Renders `text` into kBigFontHeight rows; filled pixels are U'█'. Returns false if unsupported.
bool render_big_text(std::u32string_view text, std::vector<std::u32string>& rows);

}  // namespace ts
