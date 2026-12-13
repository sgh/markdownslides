#include "scene_motion.hpp"

#include "hash.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace mds {

namespace {

constexpr double kPi = std::numbers::pi;
constexpr double kDegToRad = kPi / 180.0;
constexpr double kFar = 100000.0;  // no clipping

double pmod(double a, double m) {
    const double r = std::fmod(a, m);
    return r < 0.0 ? r + m : r;
}

double smooth(double x) {
    x = std::clamp(x, 0.0, 1.0);
    return x * x * (3.0 - 2.0 * x);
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
MotionPoint path_point(const std::vector<MotionPoint>& path, double f) {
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
        const MotionPoint& p0 = path[a];
        const MotionPoint& p1 = path[a + 1];
        const double len = std::hypot(p1.x - p0.x, p1.y - p0.y);
        const double over = (f <= 0.0 ? f : f - 1.0) * total;
        const MotionPoint& base = f <= 0.0 ? p0 : p1;
        return len > 0.0 ? MotionPoint{base.x + (p1.x - p0.x) / len * over, base.y + (p1.y - p0.y) / len * over}
                         : base;
    }
    double want = f * total;
    for (std::size_t i = 1; i < path.size(); ++i) {
        const double len = std::hypot(path[i].x - path[i - 1].x, path[i].y - path[i - 1].y);
        if (want <= len || i + 1 == path.size()) {
            const double k = len > 0.0 ? want / len : 0.0;
            return MotionPoint{path[i - 1].x + (path[i].x - path[i - 1].x) * k,
                               path[i - 1].y + (path[i].y - path[i - 1].y) * k};
        }
        want -= len;
    }
    return path.back();
}

}  // namespace

MotionPose pose_motion(const ShapeMotion& m, double scene_w, double scene_h, double t_scene, std::uint32_t index) {
    MotionPose p;
    const double t = std::max(0.0, t_scene - m.delay) + m.phase;
    const double cycle = t / (m.period > 0.0 ? m.period : 1.0);  // (the server never sends 0)
    const double wave_angle = 2.0 * kPi * cycle;
    const double* rest = m.rest;
    p.pivot_x = m.has_pivot ? m.pivot_x : (rest[0] + rest[2]) / 2.0;
    p.pivot_y = m.has_pivot ? m.pivot_y : (rest[1] + rest[3]) / 2.0;
    p.anchor_x = p.pivot_x;
    p.anchor_y = p.pivot_y;

    double theta = m.angle + m.spin * t;
    if (m.swinging) {
        const double f = 0.5 - 0.5 * std::cos(wave_angle);
        theta += m.swing_from + (m.swing_to - m.swing_from) * f;
    }
    p.cos_a = std::cos(theta * kDegToRad);
    p.sin_a = std::sin(theta * kDegToRad);

    if (m.path.size() >= 2) {
        double f = 0.0;
        switch (m.mode) {
            case MoveMode::Loop: f = apply_ease(m.ease == Ease::Auto ? Ease::Linear : m.ease, pmod(cycle, 1.0)); break;
            case MoveMode::Bounce: {
                const double k = pmod(cycle, 2.0);
                f = apply_ease(m.ease, k < 1.0 ? k : 2.0 - k);
                break;
            }
            case MoveMode::Once: f = apply_ease(m.ease, cycle); break;
        }
        const MotionPoint at = path_point(m.path, f);
        p.dx += at.x - m.x;
        p.dy += at.y - m.y;
    }
    if (m.jump > 0.0) {
        // A hop per period: parabolic height, squashed on landing and stretched in flight.
        const double f = pmod(cycle, 1.0);
        p.dy -= m.jump * 4.0 * f * (1.0 - f);
        if (m.squash > 0.0) {
            constexpr double kContact = 0.12;
            const double g = std::min(f, 1.0 - f);
            double k = 0.0;
            if (g < kContact) {
                k = m.squash * (1.0 - g / kContact);
            } else {
                k = -0.4 * m.squash * std::abs(1.0 - 2.0 * f) * smooth((g - kContact) / kContact);
            }
            p.sy = 1.0 - k;
            p.sx = 1.0 + 0.8 * k;
            p.anchor_x = (rest[0] + rest[2]) / 2.0;  // squash onto the ground
            p.anchor_y = rest[3];
        }
    }
    if (m.pulse > 0.0) {
        const double k = 1.0 + m.pulse * std::sin(wave_angle);
        p.sx *= k;
        p.sy *= k;
    }
    if (m.grow_axes != kGrowNone && m.grow_time > 0.0) {
        const double g = (t_scene - m.grow_delay) / m.grow_time;
        if (g < 1.0) {
            // Before it starts the shape is not shown; back/elastic eases overshoot a little.
            double k = apply_ease(m.ease == Ease::Auto ? Ease::Out : m.ease, g);
            if (g <= 0.0 || k <= 0.0) {
                k = 1e-4;
                p.alpha = 0.0;
            }
            p.anchor_x = m.grow_x;
            p.anchor_y = m.grow_y;
            if ((m.grow_axes & kGrowX) != 0) {
                p.sx *= k;
            }
            if ((m.grow_axes & kGrowY) != 0) {
                p.sy *= k;
            }
        }
    }
    if (m.orbit != 0.0) {
        p.dx += m.orbit * std::cos(wave_angle);
        p.dy += m.orbit * std::sin(wave_angle);
    }
    if (m.wave != 0.0) {
        p.dy += m.wave * std::sin(wave_angle);
    }
    if (m.shake > 0.0) {
        const std::uint32_t tick = static_cast<std::uint32_t>(t * 30.0);
        p.dx += m.shake * (2.0 * hash01(index, tick, 1) - 1.0);
        p.dy += m.shake * (2.0 * hash01(index, tick, 2) - 1.0);
    }
    if (m.fading && p.alpha > 0.0) {
        p.alpha = m.fade_min + (1.0 - m.fade_min) * (0.5 + 0.5 * std::cos(wave_angle));
    }
    p.hue = m.hue * t;
    p.belt_offset = m.belt_speed * t;

    // Bounds: scaled rest box, then (if rotating) the circle it sweeps around the pivot.
    double b[4] = {p.anchor_x + (rest[0] - p.anchor_x) * p.sx, p.anchor_y + (rest[1] - p.anchor_y) * p.sy,
                   p.anchor_x + (rest[2] - p.anchor_x) * p.sx, p.anchor_y + (rest[3] - p.anchor_y) * p.sy};
    if (m.spin != 0.0 || m.swinging || m.angle != 0.0) {
        double rad = 0.0;
        for (int i = 0; i < 2; ++i) {
            for (int j = 0; j < 2; ++j) {
                rad = std::max(rad, std::hypot(b[2 * i] - p.pivot_x, b[2 * j + 1] - p.pivot_y));
            }
        }
        b[0] = p.pivot_x - rad;
        b[1] = p.pivot_y - rad;
        b[2] = p.pivot_x + rad;
        b[3] = p.pivot_y + rad;
    }
    // Constant velocity wraps around: leaving one edge re-enters at the opposite one. The span is
    // the scene, or `wrap=from,to` along the motion axis (x when moving horizontally), in which
    // case the shape is clipped to that span so it slides in and out smoothly.
    p.clip[0] = -kFar;
    p.clip[1] = -kFar;
    p.clip[2] = kFar;
    p.clip[3] = kFar;
    const bool wrap_x = m.has_wrap && m.vx != 0.0;
    const bool wrap_y = m.has_wrap && m.vx == 0.0 && m.vy != 0.0;
    if (m.vx != 0.0) {
        const double lo = wrap_x ? m.wrap_from : 0.0;
        const double hi = wrap_x ? m.wrap_to : scene_w;
        const double ew = b[2] - b[0];
        const double nx = lo - ew + pmod(b[0] + p.dx - (lo - ew) + m.vx * t, hi - lo + ew);
        p.dx = nx - b[0];
        if (wrap_x) {
            p.clip[0] = lo;
            p.clip[2] = hi;
        }
    }
    if (m.vy != 0.0) {
        const double lo = wrap_y ? m.wrap_from : 0.0;
        const double hi = wrap_y ? m.wrap_to : scene_h;
        const double eh = b[3] - b[1];
        const double ny = lo - eh + pmod(b[1] + p.dy - (lo - eh) + m.vy * t, hi - lo + eh);
        p.dy = ny - b[1];
        if (wrap_y) {
            p.clip[1] = lo;
            p.clip[3] = hi;
        }
    }
    p.bounds[0] = std::max(b[0] + p.dx, p.clip[0]);
    p.bounds[1] = std::max(b[1] + p.dy, p.clip[1]);
    p.bounds[2] = std::min(b[2] + p.dx, p.clip[2]);
    p.bounds[3] = std::min(b[3] + p.dy, p.clip[3]);
    return p;
}

bool motion_is_live(const ShapeMotion& m, double t) {
    if (m.spin != 0.0 || m.swinging || m.vx != 0.0 || m.vy != 0.0 || m.jump > 0.0 || m.pulse > 0.0 ||
        m.orbit != 0.0 || m.wave != 0.0 || m.shake > 0.0 || m.fading || m.hue != 0.0 || m.belt_speed != 0.0) {
        return true;
    }
    if (m.grow_axes != kGrowNone && m.grow_time > 0.0 && t < m.grow_delay + m.grow_time) {
        return true;
    }
    return m.path.size() >= 2 && (m.mode != MoveMode::Once || t + m.phase < m.delay + m.period);
}

}  // namespace mds
