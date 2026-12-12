#pragma once

#include "keys.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace ts {

// Turns terminal input bytes (after telnet decoding) into key events, buffering partial sequences.
class KeyDecoder {
public:
    void feed(std::string_view bytes, std::vector<KeyEvent>& out);
    [[nodiscard]] bool has_pending() const noexcept { return !pending_.empty(); }
    // Called after an input pause: a lone ESC becomes an Escape key, other partial data is dropped.
    void flush(std::vector<KeyEvent>& out);

private:
    std::string pending_;
    bool skip_lf_ = false;
};

}  // namespace ts
