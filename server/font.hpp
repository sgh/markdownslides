#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace mds {

inline constexpr int kBigFontHeight = 5;

// Renders `text` into kBigFontHeight rows; filled pixels are U'█'. Returns false if unsupported.
bool render_big_text(std::u32string_view text, std::vector<std::u32string>& rows);

}  // namespace mds
