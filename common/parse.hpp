#pragma once

// Number parsing shared by the deck parser, scenes and the programs' command lines.

#include <charconv>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string_view>
#include <system_error>
#include <type_traits>

namespace mds {

// Parses all of `s` as a number: no spaces, no leading '+', and for floating point only finite
// values. `out` is left alone if `s` is not one.
template <typename T>
bool parse_number(std::string_view s, T& out) {
    T v{};
    const char* last = s.data() + s.size();
    const std::from_chars_result r = std::from_chars(s.data(), last, v);
    if (r.ec != std::errc{} || r.ptr != last) {
        return false;
    }
    if constexpr (std::is_floating_point_v<T>) {
        if (!std::isfinite(v)) {
            return false;
        }
    }
    out = v;
    return true;
}

// The smallest positive double: a lower bound of kAboveZero means "more than 0".
inline constexpr double kAboveZero = std::numeric_limits<double>::denorm_min();

// parse_number, and the result must lie in [lo, hi].
template <typename T>
bool parse_number_in(std::string_view s, T lo, T hi, T& out) {
    T v{};
    if (!parse_number(s, v) || v < lo || v > hi) {
        return false;
    }
    out = v;
    return true;
}

// "WxH" (e.g. 1280x800), each at least `min_w` / `min_h`.
template <typename T>
bool parse_size(std::string_view s, T min_w, T min_h, T& w, T& h) {
    const std::size_t x = s.find('x');
    T pw{};
    T ph{};
    if (x == std::string_view::npos || !parse_number(s.substr(0, x), pw) || !parse_number(s.substr(x + 1), ph) ||
        pw < min_w || ph < min_h) {
        return false;
    }
    w = pw;
    h = ph;
    return true;
}

// A name in a table of names, such as `{"left", Align::Left}`.
template <typename T>
struct Named {
    std::string_view name;
    T value;
};

// Sets `out` to the value `name` stands for in `table`. Returns false if it is not there.
template <typename T, std::size_t N>
bool lookup(const Named<T> (&table)[N], std::string_view name, T& out) {
    for (const Named<T>& n : table) {
        if (n.name == name) {
            out = n.value;
            return true;
        }
    }
    return false;
}

}  // namespace mds
