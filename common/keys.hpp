#pragma once

// Keys as the viewer sends them to the server (protocol Key messages).

namespace mds {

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
};

struct KeyEvent {
    KeyCode code = KeyCode::Char;
    char32_t ch = 0;
};

}  // namespace mds
