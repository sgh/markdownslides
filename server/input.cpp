#include "input.hpp"

#include "canvas.hpp"

#include <charconv>

namespace ts {

namespace {

KeyEvent key(KeyCode code, char32_t ch = 0) {
    KeyEvent ev;
    ev.code = code;
    ev.ch = ch;
    return ev;
}

// Parses up to two ';'-separated numbers from a CSI parameter string.
void parse_params(std::string_view s, int& a, int& b, int& c) {
    int* targets[] = {&a, &b, &c};
    std::size_t idx = 0;
    std::size_t pos = 0;
    while (pos <= s.size() && idx < 3) {
        std::size_t end = s.find(';', pos);
        if (end == std::string_view::npos) {
            end = s.size();
        }
        int v = 0;
        std::from_chars(s.data() + pos, s.data() + end, v);
        *targets[idx++] = v;
        pos = end + 1;
    }
}

}  // namespace

void KeyDecoder::feed(std::string_view bytes, std::vector<KeyEvent>& out) {
    pending_.append(bytes);
    const std::string& buf = pending_;
    std::size_t i = 0;
    while (i < buf.size()) {
        const auto c = static_cast<unsigned char>(buf[i]);
        if (skip_lf_) {
            skip_lf_ = false;
            if (c == '\n' || c == '\0') {
                ++i;
                continue;
            }
        }
        if (c == 0x1B) {
            if (i + 1 >= buf.size()) {
                break;  // incomplete; wait for more input or flush()
            }
            const char kind = buf[i + 1];
            if (kind == '[') {
                std::size_t j = i + 2;
                while (j < buf.size() && (static_cast<unsigned char>(buf[j]) < 0x40 || static_cast<unsigned char>(buf[j]) > 0x7E)) {
                    ++j;
                }
                if (j >= buf.size()) {
                    if (j - i > 32) {  // garbage; drop it
                        i = j;
                        continue;
                    }
                    break;
                }
                const char final_byte = buf[j];
                const std::string_view params(buf.data() + i + 2, j - i - 2);
                int a = 0;
                int b = 0;
                int p3 = 0;
                parse_params(params, a, b, p3);
                switch (final_byte) {
                    case 'A': out.push_back(key(KeyCode::Up)); break;
                    case 'B': out.push_back(key(KeyCode::Down)); break;
                    case 'C': out.push_back(key(KeyCode::Right)); break;
                    case 'D': out.push_back(key(KeyCode::Left)); break;
                    case 'H': out.push_back(key(KeyCode::Home)); break;
                    case 'F': out.push_back(key(KeyCode::End)); break;
                    case 'R': {
                        KeyEvent ev = key(KeyCode::SizeReport);
                        ev.a = a;
                        ev.b = b;
                        out.push_back(ev);
                        break;
                    }
                    case 't':
                        if (a == 8) {
                            KeyEvent ev = key(KeyCode::SizeReport);
                            ev.a = b;
                            ev.b = p3;
                            out.push_back(ev);
                        }
                        break;
                    case '~':
                        if (a == 1 || a == 7) {
                            out.push_back(key(KeyCode::Home));
                        } else if (a == 4 || a == 8) {
                            out.push_back(key(KeyCode::End));
                        } else if (a == 5) {
                            out.push_back(key(KeyCode::PageUp));
                        } else if (a == 6) {
                            out.push_back(key(KeyCode::PageDown));
                        }
                        break;
                    default: break;
                }
                i = j + 1;
                continue;
            }
            if (kind == 'O') {
                if (i + 2 >= buf.size()) {
                    break;
                }
                switch (buf[i + 2]) {
                    case 'A': out.push_back(key(KeyCode::Up)); break;
                    case 'B': out.push_back(key(KeyCode::Down)); break;
                    case 'C': out.push_back(key(KeyCode::Right)); break;
                    case 'D': out.push_back(key(KeyCode::Left)); break;
                    case 'H': out.push_back(key(KeyCode::Home)); break;
                    case 'F': out.push_back(key(KeyCode::End)); break;
                    default: break;
                }
                i += 3;
                continue;
            }
            out.push_back(key(KeyCode::Escape));
            ++i;
            continue;
        }
        if (c == '\r') {
            out.push_back(key(KeyCode::Enter));
            skip_lf_ = true;
            ++i;
            continue;
        }
        if (c == '\n') {
            out.push_back(key(KeyCode::Enter));
            ++i;
            continue;
        }
        if (c == 0x7F || c == 0x08) {
            out.push_back(key(KeyCode::Backspace));
            ++i;
            continue;
        }
        if (c == 0x03 || c == 0x04) {
            out.push_back(key(KeyCode::Interrupt));
            ++i;
            continue;
        }
        if (c < 0x20) {
            out.push_back(key(KeyCode::Char, c));  // other control keys, e.g. Ctrl-L
            ++i;
            continue;
        }
        // UTF-8 sequence
        std::size_t len = 1;
        if ((c & 0xE0) == 0xC0) {
            len = 2;
        } else if ((c & 0xF0) == 0xE0) {
            len = 3;
        } else if ((c & 0xF8) == 0xF0) {
            len = 4;
        }
        if (i + len > buf.size()) {
            break;
        }
        const std::u32string decoded = utf8_decode(std::string_view(buf.data() + i, len));
        out.push_back(key(KeyCode::Char, decoded.empty() ? U'?' : decoded.front()));
        i += len;
    }
    pending_.erase(0, i);
}

void KeyDecoder::flush(std::vector<KeyEvent>& out) {
    if (pending_ == "\x1b") {
        out.push_back(key(KeyCode::Escape));
    }
    pending_.clear();
}

}  // namespace ts
