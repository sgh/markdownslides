#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace ts {

enum class KeyCode {
    Char,
    Enter,
    Escape,
    Backspace,
    Up,
    Down,
    Left,
    Right,
    Home,
    End,
    PageUp,
    PageDown,
    Interrupt,
    SizeReport,  // cursor position report: a = rows, b = columns
};

struct KeyEvent {
    KeyCode code = KeyCode::Char;
    char32_t ch = 0;
    int a = 0;
    int b = 0;
};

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
