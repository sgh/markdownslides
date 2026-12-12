#pragma once

// Keys as the viewer sends them to the server (protocol Key messages) and the telnet input
// decoder produces them.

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

}  // namespace ts
