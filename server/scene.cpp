#include "scene.hpp"

#include "deck.hpp"
#include "font.hpp"
#include "parse.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>

namespace mds {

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

// A number for a scene: a leading '+' is allowed, and it must be within kMaxCoordinate.
bool parse_coord(std::string_view s, double& out) {
    if (!s.empty() && s.front() == '+') {
        s.remove_prefix(1);
    }
    return parse_number_in(s, -kMaxCoordinate, kMaxCoordinate, out);
}

bool parse_pair(std::string_view s, double& a, double& b) {
    const std::size_t comma = s.find(',');
    return comma != std::string_view::npos && parse_coord(s.substr(0, comma), a) &&
           parse_coord(s.substr(comma + 1), b);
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

// The plain numeric attributes of a scene element: the names it is written as (space-separated),
// the field it sets and its range.
struct NumberKey {
    std::string_view names;
    double SceneElement::* field;
    double lo;
    double hi;
};

constexpr double kAny = kMaxCoordinate;
constexpr NumberKey kNumberKeys[] = {
    {"x x1 cx", &SceneElement::x, -kAny, kAny},
    {"y y1 cy", &SceneElement::y, -kAny, kAny},
    {"x2", &SceneElement::x2, -kAny, kAny},
    {"y2", &SceneElement::y2, -kAny, kAny},
    {"w width", &SceneElement::w, kAboveZero, kAny},
    {"h height", &SceneElement::h, kAboveZero, kAny},
    {"r radius", &SceneElement::r, kAboveZero, kAny},
    {"thickness rim stroke", &SceneElement::thickness, 0.0, kAny},
    {"scale size", &SceneElement::scale, kAboveZero, kAny},
    {"spacing", &SceneElement::spacing, kAboveZero, kAny},
    {"mark", &SceneElement::mark, 0.0, kAny},
    {"angle", &SceneElement::angle, -kAny, kAny},
    {"rotate spin", &SceneElement::spin, -kAny, kAny},
    {"bounce jump hop", &SceneElement::jump, 0.0, kAny},
    {"squash", &SceneElement::squash, 0.0, 0.9},
    {"pulse", &SceneElement::pulse, 0.0, 0.95},
    {"orbit", &SceneElement::orbit, -kAny, kAny},
    {"wave bob", &SceneElement::wave, -kAny, kAny},
    {"shake", &SceneElement::shake, 0.0, kAny},
    {"hue", &SceneElement::hue, -kAny, kAny},
    {"phase", &SceneElement::phase, -kAny, kAny},
    {"period duration", &SceneElement::period, kAboveZero, kAny},
    {"delay", &SceneElement::delay, 0.0, kAny},
    {"grow-time growtime", &SceneElement::grow_time, kAboveZero, kAny},
};

// Whether `key` is one of the space-separated `names`.
bool names_contain(std::string_view names, std::string_view key) {
    while (!names.empty()) {
        const std::size_t sp = names.find(' ');
        if (names.substr(0, sp) == key) {
            return true;
        }
        names = sp == std::string_view::npos ? std::string_view{} : names.substr(sp + 1);
    }
    return false;
}

constexpr Named<MoveMode> kModes[] = {{"loop", MoveMode::Loop},       {"repeat", MoveMode::Loop},
                                      {"bounce", MoveMode::Bounce},   {"pingpong", MoveMode::Bounce},
                                      {"ping-pong", MoveMode::Bounce}, {"once", MoveMode::Once}};
constexpr Named<GrowFrom> kGrows[] = {{"up", GrowFrom::Up},       {"down", GrowFrom::Down},
                                       {"left", GrowFrom::Left},   {"right", GrowFrom::Right},
                                       {"out", GrowFrom::Out},     {"none", GrowFrom::None}};
constexpr Named<Ease> kEases[] = {
    {"linear", Ease::Linear}, {"smooth", Ease::Smooth},   {"in", Ease::In},         {"out", Ease::Out},
    {"back", Ease::Back},     {"elastic", Ease::Elastic}, {"bounce", Ease::Bounce}, {"spring", Ease::Elastic},
};

// Returns false if the key is unknown; sets `valid` to false if the value is bad.
bool apply_element_key(SceneElement& e, const std::string& key, const std::string& raw, bool& valid) {
    const std::string value = lower(raw);
    double d = 0.0;
    valid = true;
    for (const NumberKey& k : kNumberKeys) {
        if (names_contain(k.names, key)) {
            double& field = e.*k.field;
            valid = parse_coord(value, field) && field >= k.lo && field <= k.hi;
            return true;
        }
    }
    if (key == "spokes" || key == "teeth") {
        valid = parse_coord(value, d) && d >= 0.0 && d <= 200.0;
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
    } else if (key == "src") {
        e.src = raw;
        valid = !raw.empty();
    } else if (key == "color" || key == "colour" || key == "fill") {
        valid = parse_rgba(value, e.color);
        e.has_color = valid;
    } else if (key == "color2" || key == "hub" || key == "marks" || key == "hole") {
        valid = parse_rgba(value, e.color2);
        e.has_color2 = valid;
    } else if (key == "rpm") {
        valid = parse_coord(value, d);
        e.spin = d * 6.0;
    } else if (key == "speed") {
        valid = parse_coord(value, d);
        (e.kind == ShapeKind::Belt ? e.belt_speed : e.surface_speed) = d;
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
        valid = lookup(kModes, value, e.mode);
    } else if (key == "path") {
        valid = parse_points(value, e.path, 2);
    } else if (key == "grow") {
        valid = lookup(kGrows, value, e.grow);
    } else if (key == "ease" || key == "easing") {
        valid = lookup(kEases, value, e.ease);
    } else if (key == "fade" || key == "blink") {
        valid = parse_coord(value, e.fade_min) && e.fade_min >= 0.0 && e.fade_min < 1.0;
        e.fading = valid;
    } else {
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------
// Rendering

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

// Rotates the hue of a colour by `degrees` (HSV space).
Rgba lighten(Rgba c, double k) {
    c.r = static_cast<std::uint8_t>(c.r + (255 - c.r) * k);
    c.g = static_cast<std::uint8_t>(c.g + (255 - c.g) * k);
    c.b = static_cast<std::uint8_t>(c.b + (255 - c.b) * k);
    return c;
}

// Colour of element `e` at rest-space point (x, y), or alpha 0 if the point is outside it.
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
        // Rim speed in units/s -> degrees per second, so a wheel can match a belt's speed exactly.
        e.spin += e.surface_speed / e.r * 180.0 / kPi;
    }
    return true;
}

bool apply_scene_header(std::string_view key, std::string_view value, Scene& scene, bool& valid) {
    valid = true;
    if (key == "size") {
        double w = 0.0;
        double h = 0.0;
        const std::size_t x = value.find('x');
        valid = x != std::string_view::npos && parse_coord(value.substr(0, x), w) &&
                parse_coord(value.substr(x + 1), h) && w >= 1.0 && h >= 1.0 && w <= 4000.0 && h <= 4000.0;
        if (valid) {
            scene.width = static_cast<int>(w);
            scene.height = static_cast<int>(h);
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

ShapeMotion shape_motion(const SceneElement& e) {
    ShapeMotion m;
    const Box rest = rest_bounds(e);
    m.rest[0] = rest.x0;
    m.rest[1] = rest.y0;
    m.rest[2] = rest.x1;
    m.rest[3] = rest.y1;
    m.x = e.x;
    m.y = e.y;
    m.has_pivot = e.has_pivot;
    m.pivot_x = e.pivot.x;
    m.pivot_y = e.pivot.y;
    m.angle = e.angle;
    m.spin = e.spin;
    m.swinging = e.swinging;
    m.swing_from = e.swing_from;
    m.swing_to = e.swing_to;
    m.vx = e.vx;
    m.vy = e.vy;
    m.has_wrap = e.has_wrap;
    m.wrap_from = e.wrap_from;
    m.wrap_to = e.wrap_to;
    for (const Point& point : e.path) {
        m.path.push_back(MotionPoint{point.x, point.y});
    }
    m.mode = e.mode;
    m.ease = e.ease;
    m.period = e.period;
    m.delay = e.delay;
    m.phase = e.phase;
    m.jump = e.jump;
    m.squash = std::max(0.0, e.squash);
    m.pulse = e.pulse;
    m.orbit = e.orbit;
    m.wave = e.wave;
    m.shake = e.shake;
    m.fading = e.fading;
    m.fade_min = e.fade_min;
    m.hue = e.hue;
    m.belt_speed = e.kind == ShapeKind::Belt && e.mark > 0.0 ? e.belt_speed : 0.0;
    if (e.grow != GrowFrom::None) {
        // From the edge it grows out of (up: the bottom edge), or the pivot.
        const double cx = (rest.x0 + rest.x1) / 2.0;
        const double cy = (rest.y0 + rest.y1) / 2.0;
        switch (e.grow) {
            case GrowFrom::None:
            case GrowFrom::Out: m.grow_axes = kGrowBoth; m.grow_x = cx; m.grow_y = cy; break;
            case GrowFrom::Up: m.grow_axes = kGrowY; m.grow_x = cx; m.grow_y = rest.y1; break;
            case GrowFrom::Down: m.grow_axes = kGrowY; m.grow_x = cx; m.grow_y = rest.y0; break;
            case GrowFrom::Left: m.grow_axes = kGrowX; m.grow_x = rest.x1; m.grow_y = cy; break;
            case GrowFrom::Right: m.grow_axes = kGrowX; m.grow_x = rest.x0; m.grow_y = cy; break;
        }
        if (e.has_pivot) {
            m.grow_x = e.pivot.x;
            m.grow_y = e.pivot.y;
        }
        m.grow_time = e.grow_time;
        m.grow_delay = e.delay;
    }
    return m;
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

std::vector<std::u32string> scene_tokens(std::u32string_view line) {
    return tokenize(line);
}

bool parse_scene_number(std::string_view s, double& out) {
    return parse_coord(s, out);
}

bool parse_scene_color(std::string_view s, Rgba& out) {
    return parse_rgba(lower(std::string(s)), out);
}

}  // namespace mds
