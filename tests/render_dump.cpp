// render_dump: lays out one slide of a deck, fully built, as the viewer is sent it, and prints its
// text line by line, its pictures as [image] and [scene], for the tests. Not installed.
//
//   render_dump N DECK [--size WxH] [--at SECONDS] [--still] [--text] [--colors]
//
// --at picks a moment of the slide's scenes and marquees; --still and --text load the deck as the
// server's options of those names do; --colors puts each text run's colour before it, as {#rrggbb},
// and the slide's background colour on the first line.

#include "deck.hpp"
#include "fonts.hpp"
#include "rich.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <print>
#include <string>
#include <string_view>
#include <vector>

namespace {

bool parse_int(std::string_view s, int& out) {
    const std::from_chars_result r = std::from_chars(s.data(), s.data() + s.size(), out);
    return r.ec == std::errc{} && r.ptr == s.data() + s.size();
}

int usage() {
    std::println(stderr, "usage: render_dump N DECK [--size WxH] [--at SECONDS] [--still] [--text] [--colors]");
    return 64;
}

// Packed RGBA (r in the low byte) as #rrggbb.
std::string hex(std::uint32_t c) {
    return std::format("#{:02x}{:02x}{:02x}", c & 0xFFu, (c >> 8) & 0xFFu, (c >> 16) & 0xFFu);
}

// What the dump shows of an op or a picture: where it is, and its text.
struct Item {
    double y = 0.0;
    double x = 0.0;
    double size = 0.0;
    double right = 0.0;
    std::string text;
};

bool item_before(const Item& a, const Item& b) {
    return a.y != b.y ? a.y < b.y : a.x < b.x;
}

}  // namespace

int main(int argc, char** argv) {
    int slide = 0;
    std::string file;
    int width = 1280;
    int height = 800;
    double at = 0.0;
    bool still = false;
    bool text = false;
    bool colors = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view a = argv[i];
        const bool has_value = i + 1 < argc;
        if (a == "--size" && has_value) {
            const std::string_view v = argv[++i];
            const std::size_t x = v.find('x');
            if (x == std::string_view::npos || !parse_int(v.substr(0, x), width) || !parse_int(v.substr(x + 1), height) ||
                width < 100 || height < 100) {
                return usage();
            }
        } else if (a == "--at" && has_value) {
            const std::string_view v = argv[++i];
            const std::from_chars_result r = std::from_chars(v.data(), v.data() + v.size(), at);
            if (r.ec != std::errc{} || r.ptr != v.data() + v.size() || at < 0.0) {
                return usage();
            }
        } else if (a == "--still") {
            still = true;
        } else if (a == "--text") {
            text = true;
        } else if (a == "--colors") {
            colors = true;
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
    mds::Deck deck;
    std::string error;
    if (!mds::load_deck_file(file, deck, error)) {
        std::println(stderr, "error: {}", error);
        return 1;
    }
    if (text) {
        mds::make_text(deck);
    } else if (still) {
        mds::make_still(deck);
    }
    const int index = slide - 1;
    if (index >= static_cast<int>(deck.slides.size())) {
        std::println(stderr, "error: the deck has only {} slide(s)", deck.slides.size());
        return 1;
    }
    mds::FontSet fonts;
    if (!fonts.init(deck.font, deck.code_font, error)) {
        std::println(stderr, "error: {}", error);
        return 1;
    }
    mds::RichView view;
    view.width = width;
    view.height = height;
    const mds::RichOutput out = mds::render_rich(deck, index, view, deck.slides[static_cast<std::size_t>(index)].steps,
                                               at, mds::RichAnimation{}, fonts);

    std::vector<Item> items;
    for (const mds::proto::DrawOp& op : out.list.ops) {
        if (op.kind != mds::proto::OpKind::Text || op.text.empty()) {
            continue;
        }
        Item it;
        it.y = std::round(op.y);
        it.x = op.x;
        it.size = op.size;
        it.right = op.x + op.w;
        it.text = (colors ? "{" + hex(op.color) + "}" : std::string()) + mds::utf8_encode(op.text);
        items.push_back(std::move(it));
    }
    for (const mds::Graphic& g : out.graphics) {
        Item it;
        it.y = std::round(g.y + g.h);
        it.x = g.x;
        it.right = g.x + g.w;
        it.text = g.kind == mds::Graphic::Kind::Scene ? "[scene]" : "[image]";
        items.push_back(std::move(it));
    }
    std::sort(items.begin(), items.end(), item_before);
    if (colors) {
        std::println("background {}", hex(out.list.clear));
    }
    // A line per baseline; runs on it apart by more than a space get " | " between them.
    std::string line;
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i > 0 && items[i].y != items[i - 1].y) {
            std::println("{}", line);
            line.clear();
        } else if (i > 0 && items[i].x - items[i - 1].right > 0.6 * std::max(items[i].size, 1.0)) {
            line += " | ";
        }
        line += items[i].text;
    }
    if (!line.empty()) {
        std::println("{}", line);
    }
    return 0;
}
