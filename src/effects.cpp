#include "effects.hpp"

#include "hash.hpp"

#include <algorithm>
#include <cmath>

namespace ts {

namespace {

struct NamedTransition {
    std::string_view name;
    TransitionKind kind;
};

constexpr NamedTransition kTransitions[] = {
    {"none", TransitionKind::None},           {"cut", TransitionKind::None},
    {"wipe-left", TransitionKind::WipeLeft},  {"wipe-right", TransitionKind::WipeRight},
    {"wipe-up", TransitionKind::WipeUp},      {"wipe-down", TransitionKind::WipeDown},
    {"slide-left", TransitionKind::SlideLeft}, {"slide-right", TransitionKind::SlideRight},
    {"slide-up", TransitionKind::SlideUp},    {"slide-down", TransitionKind::SlideDown},
    {"dissolve", TransitionKind::Dissolve},   {"fade", TransitionKind::Fade},
    {"blinds", TransitionKind::Blinds},       {"iris", TransitionKind::Iris},
    {"matrix", TransitionKind::Matrix},       {"explode", TransitionKind::Explode},
    {"explosion", TransitionKind::Explode},   {"melt", TransitionKind::Melt},
    {"zoom-in", TransitionKind::ZoomIn},      {"zoom-out", TransitionKind::ZoomOut},
    {"random", TransitionKind::Random},
    {"fly", TransitionKind::Fly},             {"zoom", TransitionKind::Zoom},
    {"cube", TransitionKind::Cube},           {"flip", TransitionKind::Flip},
    {"fall", TransitionKind::Fall},
};

struct NamedAnimation {
    std::string_view name;
    AnimationKind kind;
};

constexpr NamedAnimation kAnimations[] = {
    {"none", AnimationKind::None},         {"typewriter", AnimationKind::Typewriter},
    {"lines", AnimationKind::Lines},       {"scramble", AnimationKind::Scramble},
    {"rain", AnimationKind::Rain},         {"slide-in", AnimationKind::SlideIn},
    {"glow", AnimationKind::Glow},
};

constexpr std::u32string_view kMatrixGlyphs = U"ｱｲｳｴｵｶｷｸｹｺｻｼｽｾｿﾀﾁﾂﾃﾄﾅﾆﾇﾈﾉﾊﾋﾌﾍﾎﾏﾐﾑﾒﾓ0123456789:=*+-<>";
constexpr std::u32string_view kScrambleGlyphs = U"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789#$%&*+-=<>?/\\|{}[]";
constexpr char32_t kShades[] = {U'░', U'▒', U'▓'};

double clamp01(double v) {
    return std::clamp(v, 0.0, 1.0);
}

double smoothstep(double p) {
    p = clamp01(p);
    return p * p * (3.0 - 2.0 * p);
}

double ease_out_cubic(double p) {
    p = clamp01(p);
    const double q = 1.0 - p;
    return 1.0 - q * q * q;
}

std::uint32_t u32(int v) {
    return static_cast<std::uint32_t>(v);
}

bool differs(const Canvas& a, const Canvas& b, int x, int y) {
    return a.at(x, y) != b.at(x, y);
}

// Replaces a non-blank cell's character with a shade block, keeping its colours.
Cell shaded(const Cell& c, int level) {
    if (c.ch == U' ') {
        return c;
    }
    Cell out = c;
    out.ch = kShades[std::clamp(level, 0, 2)];
    return out;
}

Canvas transition_wipe(TransitionKind kind, const Canvas& from, const Canvas& to, double p) {
    Canvas out = to;
    const int w = to.width();
    const int h = to.height();
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            int d = 0;  // >= 0: revealed, < 0: distance (in cells) still covered by the old slide
            switch (kind) {
                case TransitionKind::WipeLeft: d = x - (w - static_cast<int>(std::lround(p * (w + 3)))); break;
                case TransitionKind::WipeRight: d = static_cast<int>(std::lround(p * (w + 3))) - 1 - x; break;
                case TransitionKind::WipeUp: d = y - (h - static_cast<int>(std::lround(p * (h + 3)))); break;
                default: d = static_cast<int>(std::lround(p * (h + 3))) - 1 - y; break;
            }
            if (d >= 0) {
                continue;
            }
            const Cell& old = from.at(x, y);
            if (d >= -3) {
                Cell edge = old;
                edge.ch = kShades[3 + d];  // -1 → ▓, -2 → ▒, -3 → ░
                if (edge.style.fg == kDefaultColor && to.at(x, y).style.fg != kDefaultColor) {
                    edge.style.fg = to.at(x, y).style.fg;
                }
                out.at(x, y) = edge;
            } else {
                out.at(x, y) = old;
            }
        }
    }
    return out;
}

Canvas transition_slide(TransitionKind kind, const Canvas& from, const Canvas& to, double p) {
    Canvas out = to;
    const int w = to.width();
    const int h = to.height();
    const double e = smoothstep(p);
    const int ox = static_cast<int>(std::lround(e * w));
    const int oy = static_cast<int>(std::lround(e * h));
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            Cell c;
            switch (kind) {
                case TransitionKind::SlideLeft:
                    c = x + ox < w ? from.at(x + ox, y) : to.at(x + ox - w, y);
                    break;
                case TransitionKind::SlideRight:
                    c = x - ox >= 0 ? from.at(x - ox, y) : to.at(x - ox + w, y);
                    break;
                case TransitionKind::SlideUp:
                    c = y + oy < h ? from.at(x, y + oy) : to.at(x, y + oy - h);
                    break;
                default:
                    c = y - oy >= 0 ? from.at(x, y - oy) : to.at(x, y - oy + h);
                    break;
            }
            out.at(x, y) = c;
        }
    }
    return out;
}

Canvas transition_matrix(const Canvas& from, const Canvas& to, double p, std::uint32_t seed) {
    Canvas out = to;
    const int w = to.width();
    const int h = to.height();
    const int trail = std::max(4, h / 3);
    const std::uint32_t frame = static_cast<std::uint32_t>(p * 40.0);
    static constexpr Color kTrail[] = {157, 46, 40, 34, 28, 22};
    for (int x = 0; x < w; ++x) {
        const double delay = hash01(u32(x), seed) * 0.5;
        const double prog = p * 1.5 - delay;
        const double head = prog * (h + trail);
        for (int y = 0; y < h; ++y) {
            if (prog <= 0.0 || y > head) {
                out.at(x, y) = from.at(x, y);
            } else if (y >= head - trail) {
                const double intensity = (head - y) / trail;  // 0 at the head
                const int shade = std::clamp(static_cast<int>(intensity * 6.0), 0, 5);
                Cell c;
                c.ch = kMatrixGlyphs[hash32(u32(x), u32(y), frame + seed) % kMatrixGlyphs.size()];
                c.style.fg = kTrail[shade];
                c.style.bg = to.at(x, y).style.bg;
                c.style.attr = shade == 0 ? kAttrBold : 0;
                out.at(x, y) = c;
            }
        }
    }
    return out;
}

// The old slide's characters blown outward from a point near the middle, each at its own speed,
// over the new slide; they are gone by the end.
Canvas transition_explode(const Canvas& from, const Canvas& to, double p, std::uint32_t seed) {
    Canvas out = to;
    const int w = to.width();
    const int h = to.height();
    if (p > 0.85) {
        return out;
    }
    const double e = 1.0 - std::pow(1.0 - p, 2.5);
    const double cx = w * (0.5 + (hash01(seed, 1u) - 0.5) * 0.15);
    const double cy = h * (0.5 + (hash01(seed, 2u) - 0.5) * 0.15);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const Cell& c = from.at(x, y);
            if (c.ch == U' ') {
                continue;
            }
            const double k = 1.0 + 5.0 * hash01(u32(x / 3), u32(y / 2), seed);
            const double nx = cx + (x - cx) * (1.0 + e * k) + (hash01(u32(x), u32(y), seed + 7u) - 0.5) * e * 6.0;
            const double ny = cy + (y - cy) * (1.0 + e * k) + e * e * 3.0;  // a little gravity
            const int ix = static_cast<int>(std::lround(nx));
            const int iy = static_cast<int>(std::lround(ny));
            if (ix >= 0 && ix < w && iy >= 0 && iy < h) {
                Cell moved = c;
                moved.style.bg = out.at(ix, iy).style.bg;
                out.at(ix, iy) = moved;
            }
        }
    }
    return out;
}

// The old slide slides down in columns, each starting a little after its neighbours, so the edge
// ripples like melting paint; the new slide shows above it.
Canvas transition_melt(const Canvas& from, const Canvas& to, double p, std::uint32_t seed) {
    Canvas out = to;
    const int w = to.width();
    const int h = to.height();
    double delay = hash01(seed) * 0.15;
    for (int x = 0; x < w; ++x) {
        // A random walk: each column starts close to its neighbour.
        delay = std::clamp(delay + (hash01(u32(x), seed) - 0.5) * 0.06, 0.0, 0.3);
        const double local = std::max(0.0, p - delay) / 0.7;
        const int drop = static_cast<int>(std::pow(std::min(1.0, local), 1.6) * h);
        for (int y = 0; y < h; ++y) {
            if (y >= drop) {
                out.at(x, y) = from.at(x, y - drop);
            }
        }
    }
    return out;
}

// Zoom in: the old slide grows towards the viewer and fades, the new one grows into place from a
// little smaller; zoom out: the old one shrinks away, the new one comes in from larger.
Canvas transition_zoom(bool in, const Canvas& from, const Canvas& to, double p) {
    Canvas out = to;
    const int w = to.width();
    const int h = to.height();
    const double e = p * p * (3.0 - 2.0 * p);
    const double old_scale = in ? 1.0 + 1.5 * e : 1.0 - 0.5 * e;
    const double new_scale = in ? 0.8 + 0.2 * e : 1.4 - 0.4 * e;
    const bool old_on_top = e < 0.5;
    const double cx = (w - 1) * 0.5;
    const double cy = (h - 1) * 0.5;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const double s = old_on_top ? old_scale : new_scale;
            const int sx = static_cast<int>(std::lround(cx + (x - cx) / s));
            const int sy = static_cast<int>(std::lround(cy + (y - cy) / s));
            const Canvas& src = old_on_top ? from : to;
            if (sx >= 0 && sx < w && sy >= 0 && sy < h) {
                out.at(x, y) = src.at(sx, sy);
            } else {
                Cell blank;
                blank.style.bg = to.at(x, y).style.bg;
                out.at(x, y) = blank;
            }
        }
    }
    return out;
}

}  // namespace

bool is_one_way_transition(TransitionKind kind) {
    return kind == TransitionKind::Explode || kind == TransitionKind::Melt;
}

double default_transition_time(TransitionKind kind, double fallback) {
    switch (kind) {
        case TransitionKind::Explode: return 2.0;
        case TransitionKind::Melt: return 1.6;
        default: return fallback;
    }
}

bool transition_from_name(std::string_view name, TransitionKind& kind) {
    for (const NamedTransition& t : kTransitions) {
        if (t.name == name) {
            kind = t.kind;
            return true;
        }
    }
    return false;
}

bool animation_from_name(std::string_view name, AnimationKind& kind) {
    for (const NamedAnimation& a : kAnimations) {
        if (a.name == name) {
            kind = a.kind;
            return true;
        }
    }
    return false;
}

bool is_transition_name(std::string_view name) {
    TransitionKind k = TransitionKind::None;
    return transition_from_name(name, k);
}

bool is_animation_name(std::string_view name) {
    AnimationKind k = AnimationKind::None;
    return animation_from_name(name, k);
}

std::string transition_names() {
    std::string out;
    for (const NamedTransition& t : kTransitions) {
        out += out.empty() ? "" : ", ";
        out += t.name;
    }
    return out;
}

std::string animation_names() {
    std::string out;
    for (const NamedAnimation& a : kAnimations) {
        out += out.empty() ? "" : ", ";
        out += a.name;
    }
    return out;
}

TransitionKind mirrored(TransitionKind kind) {
    switch (kind) {
        case TransitionKind::WipeLeft: return TransitionKind::WipeRight;
        case TransitionKind::WipeRight: return TransitionKind::WipeLeft;
        case TransitionKind::WipeUp: return TransitionKind::WipeDown;
        case TransitionKind::WipeDown: return TransitionKind::WipeUp;
        case TransitionKind::SlideLeft: return TransitionKind::SlideRight;
        case TransitionKind::SlideRight: return TransitionKind::SlideLeft;
        case TransitionKind::SlideUp: return TransitionKind::SlideDown;
        case TransitionKind::SlideDown: return TransitionKind::SlideUp;
        default: return kind;
    }
}

TransitionKind random_transition(std::uint32_t seed) {
    static constexpr TransitionKind kChoices[] = {
        TransitionKind::WipeLeft,  TransitionKind::WipeDown, TransitionKind::SlideLeft, TransitionKind::SlideUp,
        TransitionKind::Dissolve,  TransitionKind::Fade,     TransitionKind::Blinds,    TransitionKind::Iris,
        TransitionKind::Matrix,    TransitionKind::Explode,  TransitionKind::Melt,      TransitionKind::ZoomIn,
        TransitionKind::ZoomOut,
    };
    return kChoices[hash32(seed) % std::size(kChoices)];
}

bool is_3d_transition(TransitionKind kind) {
    switch (kind) {
        case TransitionKind::Fly:
        case TransitionKind::Zoom:
        case TransitionKind::Cube:
        case TransitionKind::Flip:
        case TransitionKind::Fall: return true;
        default: return false;
    }
}

TransitionKind flat_transition(TransitionKind kind) {
    switch (kind) {
        case TransitionKind::Fly:
        case TransitionKind::Cube: return TransitionKind::SlideLeft;
        case TransitionKind::Zoom: return TransitionKind::Iris;
        case TransitionKind::Flip: return TransitionKind::Blinds;
        case TransitionKind::Fall: return TransitionKind::WipeDown;
        default: return kind;
    }
}

Canvas apply_transition(TransitionKind kind, const Canvas& from, const Canvas& to, double progress,
                        std::uint32_t seed) {
    kind = flat_transition(kind);
    if (!from.same_size(to) || progress >= 1.0 || kind == TransitionKind::None) {
        return to;
    }
    const double p = clamp01(progress);
    const int w = to.width();
    const int h = to.height();
    switch (kind) {
        case TransitionKind::WipeLeft:
        case TransitionKind::WipeRight:
        case TransitionKind::WipeUp:
        case TransitionKind::WipeDown: return transition_wipe(kind, from, to, p);
        case TransitionKind::SlideLeft:
        case TransitionKind::SlideRight:
        case TransitionKind::SlideUp:
        case TransitionKind::SlideDown: return transition_slide(kind, from, to, p);
        case TransitionKind::Matrix: return transition_matrix(from, to, p, seed);
        case TransitionKind::Explode: return transition_explode(from, to, p, seed);
        case TransitionKind::Melt: return transition_melt(from, to, p, seed);
        case TransitionKind::ZoomIn: return transition_zoom(true, from, to, p);
        case TransitionKind::ZoomOut: return transition_zoom(false, from, to, p);
        default: break;
    }
    Canvas out = to;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            switch (kind) {
                case TransitionKind::Dissolve:
                    if (hash01(u32(x), u32(y), seed) >= p) {
                        out.at(x, y) = from.at(x, y);
                    }
                    break;
                case TransitionKind::Fade: {
                    // Old slide crumbles to shade blocks, then the new one condenses out of them.
                    const double jitter = hash01(u32(x), u32(y), seed) * 0.25;
                    if (p < 0.5) {
                        const double q = std::min(1.0, p * 2.0 + jitter);
                        const int level = static_cast<int>(q * 4.0);
                        const Cell& c = from.at(x, y);
                        out.at(x, y) = level == 0 ? c : level >= 4 ? Cell{U' ', c.style} : shaded(c, 3 - level);
                    } else {
                        const double q = std::min(1.0, (1.0 - p) * 2.0 + jitter);
                        const int level = static_cast<int>(q * 4.0);
                        const Cell& c = to.at(x, y);
                        out.at(x, y) = level == 0 ? c : level >= 4 ? Cell{U' ', c.style} : shaded(c, 3 - level);
                    }
                    break;
                }
                case TransitionKind::Blinds: {
                    const int band = std::max(2, h / 6);
                    if ((y % band) >= p * band) {
                        out.at(x, y) = from.at(x, y);
                    }
                    break;
                }
                case TransitionKind::Iris: {
                    const double dx = (x - w / 2.0) / (w / 2.0);
                    const double dy = (y - h / 2.0) / (h / 2.0);
                    const double d = std::sqrt(dx * dx + dy * dy) / std::sqrt(2.0);
                    const double r = p * 1.08;
                    if (d > r) {
                        out.at(x, y) = from.at(x, y);
                    } else if (d > r - 0.04) {
                        Cell ring = to.at(x, y);
                        ring.ch = U'░';
                        out.at(x, y) = ring;
                    }
                    break;
                }
                default: break;
            }
        }
    }
    return out;
}

bool apply_animation(AnimationKind kind, const Canvas& content, const Canvas& base, double t, double speed,
                     std::uint32_t seed, Canvas& out) {
    if (kind == AnimationKind::None || !content.same_size(base)) {
        out = content;
        return true;
    }
    speed = std::max(0.05, speed);
    t = std::max(0.0, t);
    const int w = content.width();
    const int h = content.height();
    out = base;

    switch (kind) {
        case AnimationKind::Typewriter: {
            const long reveal = static_cast<long>(t * 150.0 * speed);
            long count = 0;
            bool cursor = false;
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    if (!differs(content, base, x, y)) {
                        continue;
                    }
                    const Cell& c = content.at(x, y);
                    if (count < reveal) {
                        out.at(x, y) = c;
                    } else if (!cursor && c.ch != kWideTail) {
                        out.at(x, y) = Cell{U'▌', c.style};
                        cursor = true;
                    }
                    ++count;
                }
            }
            return reveal >= count;
        }
        case AnimationKind::Lines: {
            const double row_delay = 0.12 / speed;
            const double fade = 0.25 / speed;
            int k = 0;
            for (int y = 0; y < h; ++y) {
                bool has = false;
                for (int x = 0; x < w && !has; ++x) {
                    has = differs(content, base, x, y);
                }
                if (!has) {
                    continue;
                }
                const double q = (t - k * row_delay) / fade;
                ++k;
                if (q <= 0.0) {
                    continue;
                }
                for (int x = 0; x < w; ++x) {
                    if (differs(content, base, x, y)) {
                        out.at(x, y) = q >= 1.0 ? content.at(x, y) : shaded(content.at(x, y), static_cast<int>(q * 3.0));
                    }
                }
            }
            return k == 0 || t >= (k - 1) * row_delay + fade;
        }
        case AnimationKind::Scramble: {
            const double dur = 1.4 / speed;
            const std::uint32_t tick = static_cast<std::uint32_t>(t * 25.0);
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    if (!differs(content, base, x, y)) {
                        continue;
                    }
                    const Cell& c = content.at(x, y);
                    const double settle = (0.25 + 0.75 * hash01(u32(x), u32(y), seed)) * dur;
                    if (t >= settle || c.ch == U' ') {
                        out.at(x, y) = c;
                    } else if (t >= settle * 0.3) {
                        Cell r = c;
                        r.ch = kScrambleGlyphs[hash32(u32(x), u32(y), tick ^ seed) % kScrambleGlyphs.size()];
                        out.at(x, y) = r;
                    }
                }
            }
            return t >= dur;
        }
        case AnimationKind::Rain: {
            const double rows_per_s = (h * 2.0 + 10.0) * speed;
            const double spread = 0.8 / speed;
            double max_end = 0.0;
            // Pass 0 draws landed cells, pass 1 draws falling ones on top.
            for (int pass = 0; pass < 2; ++pass) {
                for (int y = 0; y < h; ++y) {
                    for (int x = 0; x < w; ++x) {
                        if (!differs(content, base, x, y)) {
                            continue;
                        }
                        const int col = content.at(x, y).ch == kWideTail ? x - 1 : x;  // keep wide pairs together
                        const double delay = hash01(u32(col), seed) * spread * 0.6 +
                                             hash01(u32(col), u32(y), seed + 1) * spread * 0.4;
                        const double fall = (t - delay) * rows_per_s;
                        max_end = std::max(max_end, delay + (y + 1) / rows_per_s);
                        if (fall < 0.0) {
                            continue;
                        }
                        const bool landed = fall >= y;
                        if (landed && pass == 0) {
                            out.at(x, y) = content.at(x, y);
                        } else if (!landed && pass == 1) {
                            out.at(x, static_cast<int>(fall)) = content.at(x, y);
                        }
                    }
                }
            }
            return t >= max_end;
        }
        case AnimationKind::SlideIn: {
            const double row_delay = 0.05 / speed;
            const double dur = 0.45 / speed;
            int k = 0;
            for (int y = 0; y < h; ++y) {
                bool has = false;
                for (int x = 0; x < w && !has; ++x) {
                    has = differs(content, base, x, y);
                }
                if (!has) {
                    continue;
                }
                const double q = (t - k * row_delay) / dur;
                ++k;
                if (q <= 0.0) {
                    continue;
                }
                const int offset = static_cast<int>(std::lround((1.0 - ease_out_cubic(q)) * w));
                for (int x = 0; x < w; ++x) {
                    if (differs(content, base, x, y) && x + offset < w) {
                        out.at(x + offset, y) = content.at(x, y);
                    }
                }
            }
            return k == 0 || t >= (k - 1) * row_delay + dur;
        }
        case AnimationKind::Glow: {
            // A bright highlight sweeps diagonally across the revealed content.
            const double dur = 1.2 / speed;
            const double pos = t / dur * (w + h) * 1.2 - h * 0.2;
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    if (!differs(content, base, x, y)) {
                        continue;
                    }
                    Cell c = content.at(x, y);
                    const double d = std::abs((x + y * 2) - pos);
                    if (d < 2.0 && c.ch != U' ') {
                        c.style.fg = 231;
                        c.style.attr = static_cast<std::uint8_t>(c.style.attr | kAttrBold);
                    } else if (d < 5.0 && c.ch != U' ') {
                        c.style.attr = static_cast<std::uint8_t>(c.style.attr | kAttrBold);
                    }
                    if ((x + y * 2) > pos + 5.0) {
                        c.style.attr = static_cast<std::uint8_t>(c.style.attr | kAttrDim);
                    }
                    out.at(x, y) = c;
                }
            }
            return t >= dur;
        }
        default: break;
    }
    out = content;
    return true;
}

}  // namespace ts
