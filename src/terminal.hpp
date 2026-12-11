#pragma once

#include "canvas.hpp"

#include <string>
#include <string_view>

namespace ts {

// Produces minimal ANSI escape output that turns the previously sent frame into the new one.
class ScreenEncoder {
public:
    void invalidate() noexcept { valid_ = false; }
    std::string encode(const Canvas& frame);

private:
    Canvas prev_;
    bool valid_ = false;
};

void append_sgr(std::string& out, const Style& style);
std::string terminal_init(std::u32string_view title);
std::string terminal_restore();
// Renders a canvas as plain text (or with colour escapes), one line per row.
std::string canvas_to_text(const Canvas& canvas, bool ansi);

}  // namespace ts
