#include "scene.hpp"

#include "deck.hpp"
#include "font.hpp"
#include "hash.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>
#include <numbers>

namespace ts {

namespace {

constexpr double kPi = std::numbers::pi;
constexpr double kDegToRad = kPi / 180.0;
constexpr int kSuper = 3;  // supersampling per axis (3x3 samples per output pixel)
constexpr double kMaxCoordinate = 100000.0;

// ---------------------------------------------------------------------------------------------
// Parsing

std::string narrow(std::u32string_view s) {
    return utf8_encode(s);
}

std::string lower(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return s;
}

// Splits on spaces, keeping "double quoted" values together (quotes are removed).
std::vector<std::u32string> tokenize(std::u32string_view line) {
    std::vector<std::u32string> tokens;
    std::u32string cur;
    bool quoted = false;
    bool have = false;
    for (char32_t c : line) {
        if (c == U'"') {
            quoted = !quoted;
            have = true;
            continue;
        }
        if (!quoted && (c == U' ' || c == U'\t')) {
            if (have) {
                tokens.push_back(cur);
                cur.clear();
                have = false;
            }
            continue;
        }
        cur.push_back(c);
        have = true;
    }
    if (have) {
        tokens.push_back(cur);
    }
    return tokens;
}

bool parse_number(std::string_view s, double& out) {
    if (!s.empty() && s.front() == '+') {
        s.remove_prefix(1);
    }
    double v = 0.0;
    const std::from_chars_result r = std::from_chars(s.data(), s.data() + s.size(), v);
    if (r.ec != std::errc{} || r.ptr != s.data() + s.size() || !std::isfinite(v) || std::abs(v) > kMaxCoordinate) {
        return false;
    }
    out = v;
    return true;
}

bool parse_pair(std::string_view s, double& a, double& b) {
    const std::size_t comma = s.find(',');
    return comma != std::string_view::npos && parse_number(s.substr(0, comma), a) &&
           parse_number(s.substr(comma + 1), b);
}

bool parse_rgba(std::string_view s, Rgba& out) {
    Color c = kDefaultColor;
    int r = 0;
    int g = 0;
    int b = 0;
    if (!color_by_name(s, c) || !color_to_rgb(c, r, g, b)) {
        return false;
    }
    out = Rgba{static_cast<std::uint8_t>(r), static_cast<std::uint8_t>(g), static_cast<std::uint8_t>(b), 255};
    return true;
}

bool parse_points(std::string_view s, std::vector<Point>& out, std::size_t min_points = 3) {
    out.clear();
    std::size_t pos = 0;
    while (pos <= s.size()) {
        std::size_t end = s.find(';', pos);
        if (end == std::string_view::npos) {
            end = s.size();
        }
        Point p;
        if (!parse_pair(s.substr(pos, end - pos), p.x, p.y)) {
            return false;
        }
        out.push_back(p);
        pos = end + 1;
    }
    return out.size() >= min_points;
}

struct ShapeName {
    std::string_view name;
    ShapeKind kind;
};

constexpr ShapeName kShapes[] = {
    {"rect", ShapeKind::Rect},   {"box", ShapeKind::Rect},   {"circle", ShapeKind::Circle},
    {"wheel", ShapeKind::Wheel}, {"gear", ShapeKind::Gear},  {"belt", ShapeKind::Belt},
    {"line", ShapeKind::Line},   {"poly", ShapeKind::Poly},  {"polygon", ShapeKind::Poly},
    {"text", ShapeKind::Text},   {"image", ShapeKind::Image},
};

bool is_round(ShapeKind k) {
    return k == ShapeKind::Circle || k == ShapeKind::Wheel || k == ShapeKind::Gear;
}

// Returns false if the key is unknown; sets `valid` to false if the value is bad.
bool apply_element_key(SceneElement& e, const std::string& key, const std::string& raw, bool& valid) {
    const std::string value = lower(raw);
    double d = 0.0;
    valid = true;
    if (key == "x" || key == "x1" || key == "cx") {
        valid = parse_number(value, e.x);
    } else if (key == "y" || key == "y1" || key == "cy") {
        valid = parse_number(value, e.y);
    } else if (key == "x2") {
        valid = parse_number(value, e.x2);
    } else if (key == "y2") {
        valid = parse_number(value, e.y2);
    } else if (key == "w" || key == "width") {
        valid = parse_number(value, e.w) && e.w > 0.0;
    } else if (key == "h" || key == "height") {
        valid = parse_number(value, e.h) && e.h > 0.0;
    } else if (key == "r" || key == "radius") {
        valid = parse_number(value, e.r) && e.r > 0.0;
    } else if (key == "thickness" || key == "rim" || key == "stroke") {
        valid = parse_number(value, e.thickness) && e.thickness >= 0.0;
    } else if (key == "spokes" || key == "teeth") {
        valid = parse_number(value, d) && d >= 0.0 && d <= 200.0;
        e.count = static_cast<int>(d);
    } else if (key == "points") {
        valid = parse_points(value, e.points);
    } else if (key == "text") {
        std::u32string text = utf8_decode(raw);
        for (char32_t& c : text) {
            if (c >= U'a' && c <= U'z') {
                c = c - U'a' + U'A';
            }
        }
        valid = render_big_text(text, e.glyphs);
    } else if (key == "scale" || key == "size") {
        valid = parse_number(value, e.scale) && e.scale > 0.0;
    } else if (key == "src") {
        e.src = raw;
        valid = !raw.empty();
    } else if (key == "spacing") {
        valid = parse_number(value, e.spacing) && e.spacing > 0.0;
    } else if (key == "mark") {
        valid = parse_number(value, e.mark) && e.mark >= 0.0;
    } else if (key == "color" || key == "colour" || key == "fill") {
        valid = parse_rgba(value, e.color);
        e.has_color = valid;
    } else if (key == "color2" || key == "hub" || key == "marks" || key == "hole") {
        valid = parse_rgba(value, e.color2);
        e.has_color2 = valid;
    } else if (key == "angle") {
        valid = parse_number(value, e.angle);
    } else if (key == "rotate" || key == "spin") {
        valid = parse_number(value, e.spin);
    } else if (key == "rpm") {
        valid = parse_number(value, d);
        e.spin = d * 6.0;
    } else if (key == "speed") {
        valid = parse_number(value, d);
        if (e.kind == ShapeKind::Belt) {
            e.belt_speed = d;
        } else {
            e.surface_speed = d;
        }
    } else if (key == "swing") {
        valid = parse_pair(value, e.swing_from, e.swing_to);
        e.swinging = valid;
    } else if (key == "pivot") {
        valid = parse_pair(value, e.pivot.x, e.pivot.y);
        e.has_pivot = valid;
    } else if (key == "move") {
        valid = parse_pair(value, e.vx, e.vy);
    } else if (key == "wrap") {
        valid = parse_pair(value, e.wrap_from, e.wrap_to) && e.wrap_to > e.wrap_from;
        e.has_wrap = valid;
    } else if (key == "to") {
        valid = parse_pair(value, e.target.x, e.target.y);
        e.has_target = valid;
    } else if (key == "mode") {
        if (value == "loop" || value == "repeat") {
            e.mode = MoveMode::Loop;
        } else if (value == "bounce" || value == "pingpong" || value == "ping-pong") {
            e.mode = MoveMode::Bounce;
        } else if (value == "once") {
            e.mode = MoveMode::Once;
        } else {
            valid = false;
        }
    } else if (key == "path") {
        valid = parse_points(value, e.path, 2);
    } else if (key == "ease" || key == "easing") {
        struct EaseName {
            std::string_view name;
            Ease ease;
        };
        static constexpr EaseName kEases[] = {
            {"linear", Ease::Linear}, {"smooth", Ease::Smooth},   {"in", Ease::In},         {"out", Ease::Out},
            {"back", Ease::Back},     {"elastic", Ease::Elastic}, {"bounce", Ease::Bounce}, {"spring", Ease::Elastic},
        };
        valid = false;
        for (const EaseName& n : kEases) {
            if (n.name == value) {
                e.ease = n.ease;
                valid = true;
            }
        }
    } else if (key == "bounce" || key == "jump" || key == "hop") {
        valid = parse_number(value, e.jump) && e.jump >= 0.0;
    } else if (key == "squash") {
        valid = parse_number(value, e.squash) && e.squash >= 0.0 && e.squash <= 0.9;
    } else if (key == "pulse") {
        valid = parse_number(value, e.pulse) && e.pulse >= 0.0 && e.pulse <= 0.95;
    } else if (key == "orbit") {
        valid = parse_number(value, e.orbit);
    } else if (key == "wave" || key == "bob") {
        valid = parse_number(value, e.wave);
    } else if (key == "shake") {
        valid = parse_number(value, e.shake) && e.shake >= 0.0;
    } else if (key == "fade" || key == "blink") {
        valid = parse_number(value, e.fade_min) && e.fade_min >= 0.0 && e.fade_min < 1.0;
        e.fading = valid;
    } else if (key == "hue") {
        valid = parse_number(value, e.hue);
    } else if (key == "phase") {
        valid = parse_number(value, e.phase);
    } else if (key == "period" || key == "duration") {
        valid = parse_number(value, e.period) && e.period > 0.0;
    } else if (key == "delay") {
        valid = parse_number(value, e.delay) && e.delay >= 0.0;
    } else {
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------
// Rendering

double pmod(double a, double m) {
    const double r = std::fmod(a, m);
    return r < 0.0 ? r + m : r;
}

double smooth(double x) {
    x = std::clamp(x, 0.0, 1.0);
    return x * x * (3.0 - 2.0 * x);
}

struct Box {
    double x0 = 0.0;
    double y0 = 0.0;
    double x1 = 0.0;
    double y1 = 0.0;
};

int text_columns(const SceneElement& e) {
    int cols = 0;
    for (const std::u32string& row : e.glyphs) {
        cols = std::max(cols, static_cast<int>(row.size()));
    }
    return cols;
}

Box rest_bounds(const SceneElement& e) {
    Box b;
    switch (e.kind) {
        case ShapeKind::Rect:
        case ShapeKind::Image: b = Box{e.x, e.y, e.x + e.w, e.y + e.h}; break;
        case ShapeKind::Circle:
        case ShapeKind::Wheel:
        case ShapeKind::Gear: b = Box{e.x - e.r, e.y - e.r, e.x + e.r, e.y + e.r}; break;
        case ShapeKind::Belt: {
            const double m = e.r + e.thickness;
            b = Box{std::min(e.x, e.x2) - m, std::min(e.y, e.y2) - m, std::max(e.x, e.x2) + m, std::max(e.y, e.y2) + m};
            break;
        }
        case ShapeKind::Line: {
            const double m = e.thickness;
            b = Box{std::min(e.x, e.x2) - m, std::min(e.y, e.y2) - m, std::max(e.x, e.x2) + m, std::max(e.y, e.y2) + m};
            break;
        }
        case ShapeKind::Poly: {
            b = Box{e.points.front().x, e.points.front().y, e.points.front().x, e.points.front().y};
            for (const Point& p : e.points) {
                b.x0 = std::min(b.x0, p.x);
                b.y0 = std::min(b.y0, p.y);
                b.x1 = std::max(b.x1, p.x);
                b.y1 = std::max(b.y1, p.y);
            }
            break;
        }
        case ShapeKind::Text:
            b = Box{e.x, e.y, e.x + text_columns(e) * e.scale, e.y + static_cast<double>(e.glyphs.size()) * e.scale};
            break;
    }
    return b;
}

bool rotates(const SceneElement& e) {
    return e.spin != 0.0 || e.swinging || e.angle != 0.0;
}

double ease_out_bounce(double x) {
    constexpr double n = 7.5625;
    constexpr double d = 2.75;
    if (x < 1.0 / d) {
        return n * x * x;
    }
    if (x < 2.0 / d) {
        x -= 1.5 / d;
        return n * x * x + 0.75;
    }
    if (x < 2.5 / d) {
        x -= 2.25 / d;
        return n * x * x + 0.9375;
    }
    x -= 2.625 / d;
    return n * x * x + 0.984375;
}

double apply_ease(Ease ease, double x) {
    x = std::clamp(x, 0.0, 1.0);
    switch (ease) {
        case Ease::Auto:
        case Ease::Smooth: return smooth(x);
        case Ease::Linear: return x;
        case Ease::In: return x * x;
        case Ease::Out: return 1.0 - (1.0 - x) * (1.0 - x);
        case Ease::Back: {
            constexpr double c = 1.70158;
            const double k = x - 1.0;
            return 1.0 + (c + 1.0) * k * k * k + c * k * k;
        }
        case Ease::Elastic:
            if (x <= 0.0 || x >= 1.0) {
                return x;
            }
            return std::pow(2.0, -10.0 * x) * std::sin((x * 10.0 - 0.75) * 2.0 * kPi / 3.0) + 1.0;
        case Ease::Bounce: return ease_out_bounce(x);
    }
    return x;
}

// Point at fraction f (0..1, may overshoot slightly with back/elastic easing) along a polyline.
Point path_point(const std::vector<Point>& path, double f) {
    double total = 0.0;
    for (std::size_t i = 1; i < path.size(); ++i) {
        total += std::hypot(path[i].x - path[i - 1].x, path[i].y - path[i - 1].y);
    }
    if (total <= 0.0) {
        return path.front();
    }
    if (f <= 0.0 || f >= 1.0) {
        // Extrapolate along the first / last segment so overshooting eases stay smooth.
        const std::size_t a = f <= 0.0 ? 0 : path.size() - 2;
        const Point& p0 = path[a];
        const Point& p1 = path[a + 1];
        const double len = std::hypot(p1.x - p0.x, p1.y - p0.y);
        const double over = (f <= 0.0 ? f : f - 1.0) * total;
        const Point& base = f <= 0.0 ? p0 : p1;
        return len > 0.0 ? Point{base.x + (p1.x - p0.x) / len * over, base.y + (p1.y - p0.y) / len * over} : base;
    }
    double want = f * total;
    for (std::size_t i = 1; i < path.size(); ++i) {
        const double len = std::hypot(path[i].x - path[i - 1].x, path[i].y - path[i - 1].y);
        if (want <= len || i + 1 == path.size()) {
            const double k = len > 0.0 ? want / len : 0.0;
            return Point{path[i - 1].x + (path[i].x - path[i - 1].x) * k, path[i - 1].y + (path[i].y - path[i - 1].y) * k};
        }
        want -= len;
    }
    return path.back();
}

// An element's pose at one moment: scale about an anchor, rotation about a pivot, translation,
// plus opacity and hue changes.
struct Placed {
    const SceneElement* e = nullptr;
    double dx = 0.0;
    double dy = 0.0;
    double c = 1.0;  // cos / sin of the rotation
    double s = 0.0;
    Point pivot;
    double sx = 1.0;  // scale factors and the point they scale about
    double sy = 1.0;
    Point anchor;
    double alpha = 1.0;
    double hue = 0.0;  // degrees
    Box bounds;  // world-space bounding box, for culling
    Box clip;    // world-space area the element may draw in
    double t = 0.0;
};

Placed place(const SceneElement& e, const Scene& scene, double t_slide, std::uint32_t index) {
    Placed p;
    p.e = &e;
    const double t = std::max(0.0, t_slide - e.delay) + e.phase;
    p.t = t;
    const double cycle = t / e.period;
    const double wave_angle = 2.0 * kPi * cycle;
    const Box rest = rest_bounds(e);
    p.pivot = e.has_pivot ? e.pivot : Point{(rest.x0 + rest.x1) / 2.0, (rest.y0 + rest.y1) / 2.0};
    p.anchor = p.pivot;

    double theta = e.angle + e.spin * t;
    if (e.swinging) {
        const double f = 0.5 - 0.5 * std::cos(wave_angle);
        theta += e.swing_from + (e.swing_to - e.swing_from) * f;
    }
    p.c = std::cos(theta * kDegToRad);
    p.s = std::sin(theta * kDegToRad);

    if (e.path.size() >= 2) {
        double f = 0.0;
        switch (e.mode) {
            case MoveMode::Loop: f = apply_ease(e.ease == Ease::Auto ? Ease::Linear : e.ease, pmod(cycle, 1.0)); break;
            case MoveMode::Bounce: {
                const double k = pmod(cycle, 2.0);
                f = apply_ease(e.ease, k < 1.0 ? k : 2.0 - k);
                break;
            }
            case MoveMode::Once: f = apply_ease(e.ease, cycle); break;
        }
        const Point at = path_point(e.path, f);
        p.dx += at.x - e.x;
        p.dy += at.y - e.y;
    }
    if (e.jump > 0.0) {
        // A hop per period: parabolic height, squashed on landing and stretched in flight.
        const double f = pmod(cycle, 1.0);
        p.dy -= e.jump * 4.0 * f * (1.0 - f);
        if (e.squash > 0.0) {
            constexpr double kContact = 0.12;
            const double g = std::min(f, 1.0 - f);
            double k = 0.0;
            if (g < kContact) {
                k = e.squash * (1.0 - g / kContact);
            } else {
                k = -0.4 * e.squash * std::abs(1.0 - 2.0 * f) * smooth((g - kContact) / kContact);
            }
            p.sy = 1.0 - k;
            p.sx = 1.0 + 0.8 * k;
            p.anchor = Point{(rest.x0 + rest.x1) / 2.0, rest.y1};  // squash onto the ground
        }
    }
    if (e.pulse > 0.0) {
        const double k = 1.0 + e.pulse * std::sin(wave_angle);
        p.sx *= k;
        p.sy *= k;
    }
    if (e.orbit != 0.0) {
        p.dx += e.orbit * std::cos(wave_angle);
        p.dy += e.orbit * std::sin(wave_angle);
    }
    if (e.wave != 0.0) {
        p.dy += e.wave * std::sin(wave_angle);
    }
    if (e.shake > 0.0) {
        const std::uint32_t tick = static_cast<std::uint32_t>(t * 30.0);
        p.dx += e.shake * (2.0 * hash01(index, tick, 1) - 1.0);
        p.dy += e.shake * (2.0 * hash01(index, tick, 2) - 1.0);
    }
    if (e.fading) {
        p.alpha = e.fade_min + (1.0 - e.fade_min) * (0.5 + 0.5 * std::cos(wave_angle));
    }
    p.hue = e.hue * t;

    // Bounds: scaled rest box, then (if rotating) the circle it sweeps around the pivot.
    Box b{p.anchor.x + (rest.x0 - p.anchor.x) * p.sx, p.anchor.y + (rest.y0 - p.anchor.y) * p.sy,
          p.anchor.x + (rest.x1 - p.anchor.x) * p.sx, p.anchor.y + (rest.y1 - p.anchor.y) * p.sy};
    if (rotates(e)) {
        double rad = 0.0;
        const double xs[2] = {b.x0, b.x1};
        const double ys[2] = {b.y0, b.y1};
        for (double x : xs) {
            for (double y : ys) {
                rad = std::max(rad, std::hypot(x - p.pivot.x, y - p.pivot.y));
            }
        }
        b = Box{p.pivot.x - rad, p.pivot.y - rad, p.pivot.x + rad, p.pivot.y + rad};
    }
    // Constant velocity wraps around: leaving one edge re-enters at the opposite one. The span is
    // the scene, or `wrap=from,to` along the motion axis (x when moving horizontally), in which
    // case the element is clipped to that span so it slides in and out smoothly.
    p.clip = Box{-kMaxCoordinate, -kMaxCoordinate, kMaxCoordinate, kMaxCoordinate};
    const bool wrap_x = e.has_wrap && e.vx != 0.0;
    const bool wrap_y = e.has_wrap && e.vx == 0.0 && e.vy != 0.0;
    if (e.vx != 0.0) {
        const double lo = wrap_x ? e.wrap_from : 0.0;
        const double hi = wrap_x ? e.wrap_to : scene.width;
        const double ew = b.x1 - b.x0;
        const double nx = lo - ew + pmod(b.x0 + p.dx - (lo - ew) + e.vx * t, hi - lo + ew);
        p.dx = nx - b.x0;
        if (wrap_x) {
            p.clip.x0 = lo;
            p.clip.x1 = hi;
        }
    }
    if (e.vy != 0.0) {
        const double lo = wrap_y ? e.wrap_from : 0.0;
        const double hi = wrap_y ? e.wrap_to : scene.height;
        const double eh = b.y1 - b.y0;
        const double ny = lo - eh + pmod(b.y0 + p.dy - (lo - eh) + e.vy * t, hi - lo + eh);
        p.dy = ny - b.y0;
        if (wrap_y) {
            p.clip.y0 = lo;
            p.clip.y1 = hi;
        }
    }
    p.bounds = Box{std::max(b.x0 + p.dx, p.clip.x0), std::max(b.y0 + p.dy, p.clip.y0),
                   std::min(b.x1 + p.dx, p.clip.x1), std::min(b.y1 + p.dy, p.clip.y1)};
    return p;
}

// Rotates the hue of a colour by `degrees` (HSV space).
Rgba shift_hue(Rgba c, double degrees) {
    const double r = c.r / 255.0;
    const double g = c.g / 255.0;
    const double b = c.b / 255.0;
    const double mx = std::max({r, g, b});
    const double mn = std::min({r, g, b});
    const double delta = mx - mn;
    if (delta <= 0.0) {
        return c;  // grey has no hue
    }
    double h = 0.0;
    if (mx == r) {
        h = 60.0 * pmod((g - b) / delta, 6.0);
    } else if (mx == g) {
        h = 60.0 * ((b - r) / delta + 2.0);
    } else {
        h = 60.0 * ((r - g) / delta + 4.0);
    }
    h = pmod(h + degrees, 360.0);
    const double chroma = delta;
    const double x = chroma * (1.0 - std::abs(pmod(h / 60.0, 2.0) - 1.0));
    double rr = 0.0;
    double gg = 0.0;
    double bb = 0.0;
    switch (static_cast<int>(h / 60.0)) {
        case 0: rr = chroma; gg = x; break;
        case 1: rr = x; gg = chroma; break;
        case 2: gg = chroma; bb = x; break;
        case 3: gg = x; bb = chroma; break;
        case 4: rr = x; bb = chroma; break;
        default: rr = chroma; bb = x; break;
    }
    return Rgba{static_cast<std::uint8_t>((rr + mn) * 255.0 + 0.5), static_cast<std::uint8_t>((gg + mn) * 255.0 + 0.5),
                static_cast<std::uint8_t>((bb + mn) * 255.0 + 0.5), c.a};
}

Rgba lighten(Rgba c, double k) {
    c.r = static_cast<std::uint8_t>(c.r + (255 - c.r) * k);
    c.g = static_cast<std::uint8_t>(c.g + (255 - c.g) * k);
    c.b = static_cast<std::uint8_t>(c.b + (255 - c.b) * k);
    return c;
}

double segment_distance(double px, double py, double ax, double ay, double bx, double by) {
    const double vx = bx - ax;
    const double vy = by - ay;
    const double len2 = vx * vx + vy * vy;
    double k = len2 > 0.0 ? ((px - ax) * vx + (py - ay) * vy) / len2 : 0.0;
    k = std::clamp(k, 0.0, 1.0);
    return std::hypot(px - (ax + k * vx), py - (ay + k * vy));
}

Rgba sample_image(const Image& img, double u, double v) {
    // Bilinear sample at image pixel coordinates (u, v); outside the image is transparent.
    const double fx = u - 0.5;
    const double fy = v - 0.5;
    const int x0 = static_cast<int>(std::floor(fx));
    const int y0 = static_cast<int>(std::floor(fy));
    const double ax = fx - x0;
    const double ay = fy - y0;
    double acc[4] = {0.0, 0.0, 0.0, 0.0};
    const std::vector<std::uint8_t>& px = img.rgba();
    for (int j = 0; j < 2; ++j) {
        for (int i = 0; i < 2; ++i) {
            const int x = std::clamp(x0 + i, 0, img.width() - 1);
            const int y = std::clamp(y0 + j, 0, img.height() - 1);
            const double wgt = (i == 0 ? 1.0 - ax : ax) * (j == 0 ? 1.0 - ay : ay);
            const std::uint8_t* p = px.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(img.width()) +
                                                 static_cast<std::size_t>(x)) * 4;
            const double a = p[3] * wgt;
            acc[0] += p[0] * a;
            acc[1] += p[1] * a;
            acc[2] += p[2] * a;
            acc[3] += a;
        }
    }
    if (acc[3] <= 0.0) {
        return Rgba{};
    }
    return Rgba{static_cast<std::uint8_t>(acc[0] / acc[3]), static_cast<std::uint8_t>(acc[1] / acc[3]),
                static_cast<std::uint8_t>(acc[2] / acc[3]), static_cast<std::uint8_t>(std::min(255.0, acc[3]))};
}

// Colour of element `e` at rest-space point (x, y), or alpha 0 if the point is outside it.
Rgba shade(const SceneElement& e, double x, double y, double t, Rgba base) {
    const Rgba col = e.has_color ? e.color : base;
    switch (e.kind) {
        case ShapeKind::Rect: {
            if (x < e.x || y < e.y || x >= e.x + e.w || y >= e.y + e.h) {
                return Rgba{};
            }
            const double th = e.thickness;
            if (th > 0.0 && x >= e.x + th && y >= e.y + th && x < e.x + e.w - th && y < e.y + e.h - th) {
                return Rgba{};
            }
            return col;
        }
        case ShapeKind::Circle: {
            const double d = std::hypot(x - e.x, y - e.y);
            if (d > e.r || (e.thickness > 0.0 && d < e.r - e.thickness)) {
                return Rgba{};
            }
            return col;
        }
        case ShapeKind::Wheel: {
            const double d = std::hypot(x - e.x, y - e.y);
            if (d > e.r) {
                return Rgba{};
            }
            const double rim = e.thickness > 0.0 ? e.thickness : std::max(1.0, e.r * 0.18);
            if (d >= e.r - rim) {
                return col;
            }
            if (d <= std::max(1.0, e.r * 0.22)) {
                return e.has_color2 ? e.color2 : col;
            }
            const int spokes = e.count > 0 ? e.count : 5;
            const double a = std::atan2(y - e.y, x - e.x);
            const double step = 2.0 * kPi / spokes;
            const double rel = pmod(a + step / 2.0, step) - step / 2.0;
            const double half_width = std::max(0.6, e.r * 0.07);
            if (std::abs(d * std::sin(rel)) <= half_width && std::cos(rel) > 0.0) {
                return col;
            }
            return Rgba{};
        }
        case ShapeKind::Gear: {
            const double d = std::hypot(x - e.x, y - e.y);
            const double depth = std::max(1.5, e.r * 0.2);
            if (d > e.r) {
                return Rgba{};
            }
            if (d <= std::max(1.0, e.r * 0.25)) {
                return e.has_color2 ? e.color2 : Rgba{};
            }
            if (d <= e.r - depth) {
                return col;
            }
            const int teeth = e.count > 0 ? e.count : 12;
            const double f = pmod(std::atan2(y - e.y, x - e.x) / (2.0 * kPi) * teeth, 1.0);
            // Trapezoidal teeth: narrower at the tip than at the root.
            const double k = (d - (e.r - depth)) / depth;  // 0 at root, 1 at tip
            const double half = 0.30 - 0.10 * k;
            return std::abs(f - 0.5) <= half ? col : Rgba{};
        }
        case ShapeKind::Belt: {
            const double lx = e.x2 - e.x;
            const double ly = e.y2 - e.y;
            const double len = std::hypot(lx, ly);
            const double ux = len > 0.0 ? lx / len : 1.0;
            const double uy = len > 0.0 ? ly / len : 0.0;
            const double u = (x - e.x) * ux + (y - e.y) * uy;   // along the belt
            const double v = -(x - e.x) * uy + (y - e.y) * ux;  // across: negative = top run
            double dist = 0.0;
            double s = 0.0;  // arc length along the loop, clockwise from the top of pulley 1
            if (u < 0.0) {
                dist = std::hypot(u, v);
                double psi = std::atan2(v, u);
                if (psi < 0.0) {
                    psi += 2.0 * kPi;
                }
                s = 2.0 * len + kPi * e.r + (psi - kPi / 2.0) * e.r;
            } else if (u > len) {
                dist = std::hypot(u - len, v);
                s = len + (std::atan2(v, u - len) + kPi / 2.0) * e.r;
            } else {
                dist = std::abs(v);
                s = v < 0.0 ? u : len + kPi * e.r + (len - u);
            }
            const double th = e.thickness > 0.0 ? e.thickness : 2.0;
            if (std::abs(dist - e.r) > th / 2.0) {
                return Rgba{};
            }
            if (e.mark > 0.0 && pmod(s - e.belt_speed * t, e.spacing) < e.mark) {
                return e.has_color2 ? e.color2 : lighten(col, 0.55);
            }
            return col;
        }
        case ShapeKind::Line: {
            const double half = (e.thickness > 0.0 ? e.thickness : 1.0) / 2.0;
            return segment_distance(x, y, e.x, e.y, e.x2, e.y2) <= half ? col : Rgba{};
        }
        case ShapeKind::Poly: {
            bool inside = false;
            const std::size_t n = e.points.size();
            for (std::size_t i = 0, j = n - 1; i < n; j = i++) {
                const Point& a = e.points[i];
                const Point& b = e.points[j];
                if ((a.y > y) != (b.y > y) && x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x) {
                    inside = !inside;
                }
            }
            return inside ? col : Rgba{};
        }
        case ShapeKind::Text: {
            if (x < e.x || y < e.y) {
                return Rgba{};
            }
            const std::size_t row = static_cast<std::size_t>((y - e.y) / e.scale);
            const std::size_t column = static_cast<std::size_t>((x - e.x) / e.scale);
            if (row >= e.glyphs.size() || column >= e.glyphs[row].size()) {
                return Rgba{};
            }
            return e.glyphs[row][column] == U' ' ? Rgba{} : col;
        }
        case ShapeKind::Image: {
            if (!e.image || x < e.x || y < e.y || x >= e.x + e.w || y >= e.y + e.h) {
                return Rgba{};
            }
            return sample_image(*e.image, (x - e.x) / e.w * e.image->width(), (y - e.y) / e.h * e.image->height());
        }
    }
    return Rgba{};
}

}  // namespace

std::string scene_shape_names() {
    return "rect, circle, wheel, gear, belt, line, poly, text, image";
}

bool parse_scene_element(std::u32string_view line, SceneElement& e, std::vector<std::string>& problems) {
    const std::vector<std::u32string> tokens = tokenize(line);
    if (tokens.empty()) {
        return false;
    }
    const std::string kind = lower(narrow(tokens.front()));
    bool known = false;
    for (const ShapeName& s : kShapes) {
        if (s.name == kind) {
            e.kind = s.kind;
            known = true;
        }
    }
    if (!known) {
        problems.push_back(std::format("unknown scene shape '{}' (valid: {})", kind, scene_shape_names()));
        return false;
    }
    for (std::size_t i = 1; i < tokens.size(); ++i) {
        const std::size_t eq = tokens[i].find(U'=');
        if (eq == std::u32string::npos) {
            problems.push_back(std::format("ignoring '{}' (expected key=value)", narrow(tokens[i])));
            continue;
        }
        const std::string key = lower(narrow(std::u32string_view(tokens[i]).substr(0, eq)));
        const std::string value = narrow(std::u32string_view(tokens[i]).substr(eq + 1));
        bool valid = true;
        if (!apply_element_key(e, key, value, valid)) {
            problems.push_back(std::format("unknown {} parameter '{}'", kind, key));
        } else if (!valid) {
            problems.push_back(std::format("invalid value '{}' for '{}'", value, key));
        }
    }

    // Shape-specific requirements and defaults.
    switch (e.kind) {
        case ShapeKind::Rect:
            if (e.w <= 0.0 || e.h <= 0.0) {
                problems.push_back("rect needs w= and h=");
                return false;
            }
            break;
        case ShapeKind::Circle:
        case ShapeKind::Wheel:
        case ShapeKind::Gear:
            if (e.r <= 0.0) {
                problems.push_back(std::format("{} needs r=", kind));
                return false;
            }
            break;
        case ShapeKind::Belt:
            if (e.r <= 0.0) {
                problems.push_back("belt needs r= (the pulley radius)");
                return false;
            }
            break;
        case ShapeKind::Line: break;
        case ShapeKind::Poly:
            if (e.points.size() < 3) {
                problems.push_back("poly needs points=x,y;x,y;x,y");
                return false;
            }
            e.x = e.points.front().x;
            e.y = e.points.front().y;
            break;
        case ShapeKind::Text:
            if (e.glyphs.empty()) {
                problems.push_back("text needs text=\"...\" (letters, digits and common punctuation)");
                return false;
            }
            break;
        case ShapeKind::Image:
            if (e.src.empty()) {
                problems.push_back("image needs src=");
                return false;
            }
            break;
    }
    if (e.has_target && e.path.empty()) {
        e.path = {Point{e.x, e.y}, e.target};
    }
    if (e.squash < 0.0) {
        e.squash = e.jump > 0.0 ? 0.25 : 0.0;
    }
    if (e.surface_speed != 0.0 && is_round(e.kind)) {
        // Rim speed in px/s -> degrees per second, so a wheel can match a belt's speed exactly.
        e.spin += e.surface_speed / e.r * 180.0 / kPi;
    }
    return true;
}

bool apply_scene_header(std::string_view key, std::string_view value, Scene& scene, bool& valid) {
    valid = true;
    if (key == "size") {
        const std::size_t x = value.find('x');
        double w = 0.0;
        double h = 0.0;
        valid = x != std::string_view::npos && parse_number(value.substr(0, x), w) &&
                parse_number(value.substr(x + 1), h) && w >= 1.0 && h >= 1.0 && w <= 4000.0 && h <= 4000.0;
        if (valid) {
            scene.width = static_cast<int>(w);
            scene.height = static_cast<int>(h);
        }
        return true;
    }
    if (key == "fps") {
        double fps = 0.0;
        valid = parse_number(value, fps) && fps >= 1.0 && fps <= 60.0;
        if (valid) {
            scene.fps = fps;
        }
        return true;
    }
    if (key == "background" || key == "bg") {
        valid = parse_rgba(value, scene.background);
        scene.has_background = valid;
        return true;
    }
    return false;
}

void finish_scene_images(Scene& scene) {
    for (SceneElement& e : scene.elements) {
        if (e.kind != ShapeKind::Image || !e.image) {
            continue;
        }
        const double iw = e.image->width();
        const double ih = e.image->height();
        if (e.w <= 0.0 && e.h <= 0.0) {
            e.w = iw;
            e.h = ih;
        } else if (e.h <= 0.0) {
            e.h = e.w * ih / iw;
        } else if (e.w <= 0.0) {
            e.w = e.h * iw / ih;
        }
    }
}

bool scene_is_live(const Scene& scene, double t) {
    for (const SceneElement& e : scene.elements) {
        if (e.spin != 0.0 || e.swinging || e.vx != 0.0 || e.vy != 0.0 || e.jump > 0.0 || e.pulse > 0.0 ||
            e.orbit != 0.0 || e.wave != 0.0 || e.shake > 0.0 || e.fading || e.hue != 0.0 ||
            (e.kind == ShapeKind::Belt && e.belt_speed != 0.0 && e.mark > 0.0)) {
            return true;
        }
        if (e.path.size() >= 2 && (e.mode != MoveMode::Once || t + e.phase < e.delay + e.period)) {
            return true;
        }
    }
    return false;
}

std::vector<std::uint8_t> render_scene(const Scene& scene, int width, int height, double t_raw, Rgba default_color) {
    // Quantise time to the scene's frame rate: between ticks the frame is identical, so the diff
    // encoder has nothing to send.
    const double t = std::floor(t_raw * scene.fps) / scene.fps;
    std::vector<std::uint8_t> out(static_cast<std::size_t>(std::max(0, width)) * static_cast<std::size_t>(std::max(0, height)) * 4);
    if (width <= 0 || height <= 0) {
        return out;
    }
    std::vector<Placed> placed;
    placed.reserve(scene.elements.size());
    for (const SceneElement& e : scene.elements) {
        if (e.kind == ShapeKind::Image && !e.image) {
            continue;
        }
        placed.push_back(place(e, scene, t, static_cast<std::uint32_t>(placed.size())));
    }
    const double sx = static_cast<double>(scene.width) / width;   // scene units per output pixel
    const double sy = static_cast<double>(scene.height) / height;
    std::vector<const Placed*> active;
    active.reserve(placed.size());

    for (int py = 0; py < height; ++py) {
        const double row_y0 = py * sy;
        const double row_y1 = row_y0 + sy;
        for (int px = 0; px < width; ++px) {
            const double cell_x0 = px * sx;
            const double cell_x1 = cell_x0 + sx;
            active.clear();
            for (const Placed& p : placed) {
                if (p.bounds.x1 >= cell_x0 && p.bounds.x0 <= cell_x1 && p.bounds.y1 >= row_y0 && p.bounds.y0 <= row_y1) {
                    active.push_back(&p);
                }
            }
            // Average kSuper x kSuper samples in premultiplied form.
            double acc_r = 0.0;
            double acc_g = 0.0;
            double acc_b = 0.0;
            double acc_a = 0.0;
            for (int j = 0; j < kSuper; ++j) {
                for (int i = 0; i < kSuper; ++i) {
                    const double wx = cell_x0 + (i + 0.5) * sx / kSuper;
                    const double wy = row_y0 + (j + 0.5) * sy / kSuper;
                    double r = 0.0;
                    double g = 0.0;
                    double b = 0.0;
                    double a = 0.0;
                    if (scene.has_background) {
                        r = scene.background.r;
                        g = scene.background.g;
                        b = scene.background.b;
                        a = 1.0;
                    }
                    for (const Placed* p : active) {
                        if (wx < p->clip.x0 || wx >= p->clip.x1 || wy < p->clip.y0 || wy >= p->clip.y1) {
                            continue;
                        }
                        // World -> rest space: undo the translation, then the rotation about the pivot.
                        const double qx0 = wx - p->dx - p->pivot.x;
                        const double qy0 = wy - p->dy - p->pivot.y;
                        const double ux = p->c * qx0 + p->s * qy0 + p->pivot.x;
                        const double uy = -p->s * qx0 + p->c * qy0 + p->pivot.y;
                        // ...and the scaling about the anchor.
                        const double qx = (ux - p->anchor.x) / p->sx + p->anchor.x;
                        const double qy = (uy - p->anchor.y) / p->sy + p->anchor.y;
                        Rgba c = shade(*p->e, qx, qy, p->t, default_color);
                        if (c.a == 0) {
                            continue;
                        }
                        if (p->hue != 0.0) {
                            c = shift_hue(c, p->hue);
                        }
                        const double ca = c.a / 255.0 * p->alpha;
                        // "over" compositing, premultiplied accumulators
                        r = c.r * ca + r * (1.0 - ca);
                        g = c.g * ca + g * (1.0 - ca);
                        b = c.b * ca + b * (1.0 - ca);
                        a = ca + a * (1.0 - ca);
                    }
                    acc_r += r;
                    acc_g += g;
                    acc_b += b;
                    acc_a += a;
                }
            }
            std::uint8_t* o = out.data() + (static_cast<std::size_t>(py) * static_cast<std::size_t>(width) +
                                            static_cast<std::size_t>(px)) * 4;
            if (acc_a > 0.0) {
                o[0] = static_cast<std::uint8_t>(std::clamp(acc_r / acc_a, 0.0, 255.0));
                o[1] = static_cast<std::uint8_t>(std::clamp(acc_g / acc_a, 0.0, 255.0));
                o[2] = static_cast<std::uint8_t>(std::clamp(acc_b / acc_a, 0.0, 255.0));
            }
            o[3] = static_cast<std::uint8_t>(std::clamp(acc_a / (kSuper * kSuper) * 255.0, 0.0, 255.0));
        }
    }
    return out;
}

std::vector<ElementPose> pose_scene(const Scene& scene, double t) {
    std::vector<ElementPose> out;
    std::uint32_t index = 0;
    for (const SceneElement& e : scene.elements) {
        if (e.kind == ShapeKind::Image && !e.image) {
            continue;
        }
        const Placed p = place(e, scene, t, index++);
        ElementPose pose;
        pose.element = &e;
        pose.dx = p.dx;
        pose.dy = p.dy;
        pose.cos_a = p.c;
        pose.sin_a = p.s;
        pose.pivot = p.pivot;
        pose.sx = p.sx;
        pose.sy = p.sy;
        pose.anchor = p.anchor;
        pose.alpha = p.alpha;
        pose.hue = p.hue;
        pose.clip[0] = p.clip.x0;
        pose.clip[1] = p.clip.y0;
        pose.clip[2] = p.clip.x1;
        pose.clip[3] = p.clip.y1;
        pose.bounds[0] = p.bounds.x0;
        pose.bounds[1] = p.bounds.y0;
        pose.bounds[2] = p.bounds.x1;
        pose.bounds[3] = p.bounds.y1;
        pose.t = p.t;
        out.push_back(pose);
    }
    return out;
}

Rgba element_color(const SceneElement& e, Rgba ink) {
    return e.has_color ? e.color : ink;
}

Rgba element_color2(const SceneElement& e, Rgba ink) {
    const Rgba col = element_color(e, ink);
    switch (e.kind) {
        case ShapeKind::Wheel: return e.has_color2 ? e.color2 : col;
        case ShapeKind::Gear: return e.has_color2 ? e.color2 : Rgba{};
        case ShapeKind::Belt: return e.has_color2 ? e.color2 : lighten(col, 0.55);
        default: return e.has_color2 ? e.color2 : col;
    }
}

}  // namespace ts
