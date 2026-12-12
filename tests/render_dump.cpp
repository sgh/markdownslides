// render_dump: draws one slide of a deck, fully built, as character cells (what a terminal would
// show) on stdout. A test tool, not installed.
//
//   render_dump N DECK [--size WxH] [--at SECONDS] [--ansi] [--still] [--text]
//
// --at picks a moment of the slide's scenes and marquees; --still and --text load the deck as the
// server's options of those names do.

#include "deck.hpp"
#include "render.hpp"
#include "terminal.hpp"

#include <charconv>
#include <filesystem>
#include <print>
#include <string>
#include <string_view>

namespace {

bool parse_int(std::string_view s, int& out) {
    const std::from_chars_result r = std::from_chars(s.data(), s.data() + s.size(), out);
    return r.ec == std::errc{} && r.ptr == s.data() + s.size();
}

int usage() {
    std::println(stderr, "usage: render_dump N DECK [--size WxH] [--at SECONDS] [--ansi] [--still] [--text]");
    return 64;
}

}  // namespace

int main(int argc, char** argv) {
    int slide = 0;
    std::string file;
    int width = 80;
    int height = 24;
    double at = 0.0;
    bool ansi = false;
    bool still = false;
    bool text = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view a = argv[i];
        const bool has_value = i + 1 < argc;
        if (a == "--size" && has_value) {
            const std::string_view v = argv[++i];
            const std::size_t x = v.find('x');
            if (x == std::string_view::npos || !parse_int(v.substr(0, x), width) || !parse_int(v.substr(x + 1), height) ||
                width < 20 || height < 8) {
                return usage();
            }
        } else if (a == "--at" && has_value) {
            const std::string_view v = argv[++i];
            const std::from_chars_result r = std::from_chars(v.data(), v.data() + v.size(), at);
            if (r.ec != std::errc{} || r.ptr != v.data() + v.size() || at < 0.0) {
                return usage();
            }
        } else if (a == "--ansi") {
            ansi = true;
        } else if (a == "--still") {
            still = true;
        } else if (a == "--text") {
            text = true;
        } else if (slide == 0 && parse_int(a, slide)) {
            if (slide < 1) {
                return usage();
            }
        } else if (!a.empty() && a.front() != '-' && file.empty()) {
            file = a;
        } else {
            return usage();
        }
    }
    if (slide < 1 || file.empty()) {
        return usage();
    }
    ts::Deck deck;
    std::string error;
    if (!ts::load_deck_file(file, deck, error)) {
        std::println(stderr, "error: {}", error);
        return 1;
    }
    if (text) {
        ts::make_text(deck);
    } else if (still) {
        ts::make_still(deck);
    }
    const int index = slide - 1;
    if (index >= static_cast<int>(deck.slides.size())) {
        std::println(stderr, "error: the deck has only {} slide(s)", deck.slides.size());
        return 1;
    }
    const ts::RenderOutput out =
        ts::render_slide(deck, index, width, height, deck.slides[static_cast<std::size_t>(index)].steps, at);
    std::print("{}", ts::canvas_to_text(out.frame, ansi));
    return 0;
}
