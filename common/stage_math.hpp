#pragma once

// 3D math shared by the server (which plans camera and slide motion) and the viewer (which
// plays it back). Both sides evaluate motions with exactly this code, so the server always knows
// where the client's camera is and can start the next motion from there.
//
// Conventions: right-handed, y up, a slide faces +z (its front is seen from +z), the camera looks
// along its local -z. World units are viewer pixels at the framing distance: a slide that is
// cols*cell_w x rows*cell_h units large and framed by the camera covers exactly that many pixels.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace mds {

inline constexpr double kPi = 3.14159265358979323846;

struct Vec3 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline double dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline double length(Vec3 a) { return std::sqrt(dot(a, a)); }
inline Vec3 normalized(Vec3 a) {
    const double l = length(a);
    return l > 1e-12 ? a * (1.0 / l) : Vec3{0.0, 0.0, 1.0};
}
inline Vec3 lerp(Vec3 a, Vec3 b, double t) { return a + (b - a) * t; }

// Unit quaternion (x, y, z: vector part, w: scalar part).
struct Quat {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double w = 1.0;
};

inline Quat operator*(Quat a, Quat b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
inline Quat conjugate(Quat q) { return {-q.x, -q.y, -q.z, q.w}; }
inline Quat quat_normalized(Quat q) {
    const double l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (l < 1e-12) {
        return Quat{};
    }
    return {q.x / l, q.y / l, q.z / l, q.w / l};
}
// Rotation by `radians` about `axis`, counter-clockwise when looking from the tip of the axis.
inline Quat axis_angle(Vec3 axis, double radians) {
    const Vec3 a = normalized(axis);
    const double s = std::sin(radians * 0.5);
    return {a.x * s, a.y * s, a.z * s, std::cos(radians * 0.5)};
}
inline Vec3 rotate(Quat q, Vec3 v) {
    const Vec3 u{q.x, q.y, q.z};
    const Vec3 t = cross(u, v) * 2.0;
    return v + t * q.w + cross(u, t);
}
// Rotation from degrees about x, y and z (applied z first, then x, then y).
inline Quat euler_degrees(double rx, double ry, double rz) {
    const double k = kPi / 180.0;
    return axis_angle({0, 1, 0}, ry * k) * axis_angle({1, 0, 0}, rx * k) * axis_angle({0, 0, 1}, rz * k);
}
inline Quat slerp(Quat a, Quat b, double t) {
    double d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (d < 0.0) {  // take the short way round
        b = {-b.x, -b.y, -b.z, -b.w};
        d = -d;
    }
    if (d > 0.9995) {
        return quat_normalized({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t,
                                a.w + (b.w - a.w) * t});
    }
    const double th = std::acos(std::clamp(d, -1.0, 1.0));
    const double s = std::sin(th);
    const double wa = std::sin((1.0 - t) * th) / s;
    const double wb = std::sin(t * th) / s;
    return {a.x * wa + b.x * wb, a.y * wa + b.y * wb, a.z * wa + b.z * wb, a.w * wa + b.w * wb};
}
// Orientation whose -z axis points along `forward`, with +y as close to `up` as possible.
inline Quat look_rotation(Vec3 forward, Vec3 up) {
    const Vec3 f = normalized(forward);
    const Vec3 zaxis = f * -1.0;
    Vec3 xaxis = cross(up, zaxis);
    if (length(xaxis) < 1e-9) {
        xaxis = cross(Vec3{0, 0, 1}, zaxis);
    }
    xaxis = normalized(xaxis);
    const Vec3 yaxis = cross(zaxis, xaxis);
    // Rotation matrix columns: xaxis, yaxis, zaxis.
    const double m00 = xaxis.x, m01 = yaxis.x, m02 = zaxis.x;
    const double m10 = xaxis.y, m11 = yaxis.y, m12 = zaxis.y;
    const double m20 = xaxis.z, m21 = yaxis.z, m22 = zaxis.z;
    const double tr = m00 + m11 + m22;
    Quat q;
    if (tr > 0.0) {
        const double s = std::sqrt(tr + 1.0) * 2.0;
        q = {(m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s, 0.25 * s};
    } else if (m00 > m11 && m00 > m22) {
        const double s = std::sqrt(1.0 + m00 - m11 - m22) * 2.0;
        q = {0.25 * s, (m01 + m10) / s, (m02 + m20) / s, (m21 - m12) / s};
    } else if (m11 > m22) {
        const double s = std::sqrt(1.0 + m11 - m00 - m22) * 2.0;
        q = {(m01 + m10) / s, 0.25 * s, (m12 + m21) / s, (m02 - m20) / s};
    } else {
        const double s = std::sqrt(1.0 + m22 - m00 - m11) * 2.0;
        q = {(m02 + m20) / s, (m12 + m21) / s, 0.25 * s, (m10 - m01) / s};
    }
    return quat_normalized(q);
}

// Placement of a slide layer, or of the camera. For slides, (width, height) is the size in world
// units; for the camera, height is the vertical field of view in radians and width is unused.
struct Pose {
    Vec3 position;
    Quat rotation;
    double width = 0.0;
    double height = 0.0;
    double opacity = 1.0;
};

enum class MotionEase : std::uint8_t { Linear = 0, Smooth = 1, Out = 2, In = 3 };

enum class PathKind : std::uint8_t {
    Linear = 0,  // straight line from -> to, rotation slerped
    Curve = 1,   // quadratic Bezier from -> control -> to, rotation slerped
    Orbit = 2,   // rotates `from` about `pivot` around `axis` by `angle`; `to` is only used for
                 // size and opacity
};

// One movement of a track. `start` is in the local clock of whoever evaluates it (the server and
// the client each convert the delay in the message to their own clock).
struct Motion {
    double start = 0.0;
    double duration = 0.0;
    MotionEase ease = MotionEase::Smooth;
    PathKind path = PathKind::Linear;
    Pose from;
    Pose to;
    Vec3 aux;  // control point (Curve) or pivot (Orbit)
    Vec3 axis{0.0, 1.0, 0.0};
    double angle = 0.0;
};

inline double apply_ease(MotionEase e, double t) {
    t = std::clamp(t, 0.0, 1.0);
    switch (e) {
        case MotionEase::Linear: return t;
        case MotionEase::Out: return 1.0 - (1.0 - t) * (1.0 - t) * (1.0 - t);
        case MotionEase::In: return t * t * t;
        case MotionEase::Smooth:
        default: return t < 0.5 ? 4.0 * t * t * t : 1.0 - std::pow(-2.0 * t + 2.0, 3.0) / 2.0;
    }
}

inline Pose evaluate_motion(const Motion& m, double now) {
    const double raw = m.duration > 0.0 ? (now - m.start) / m.duration : 1.0;
    const double e = apply_ease(m.ease, raw);
    Pose p;
    p.width = m.from.width + (m.to.width - m.from.width) * e;
    p.height = m.from.height + (m.to.height - m.from.height) * e;
    p.opacity = m.from.opacity + (m.to.opacity - m.from.opacity) * e;
    switch (m.path) {
        case PathKind::Curve: {
            const Vec3 a = lerp(m.from.position, m.aux, e);
            const Vec3 b = lerp(m.aux, m.to.position, e);
            p.position = lerp(a, b, e);
            p.rotation = slerp(m.from.rotation, m.to.rotation, e);
            break;
        }
        case PathKind::Orbit: {
            const Quat r = axis_angle(m.axis, m.angle * e);
            p.position = m.aux + rotate(r, m.from.position - m.aux);
            p.rotation = quat_normalized(r * m.from.rotation);
            break;
        }
        case PathKind::Linear:
        default:
            p.position = lerp(m.from.position, m.to.position, e);
            p.rotation = slerp(m.from.rotation, m.to.rotation, e);
            break;
    }
    return p;
}

// A queue of motions for one object (a slide layer or the camera). The latest motion whose start
// time has passed is in effect; before any has started the track holds its last settled pose.
class Track {
public:
    // Replaces everything queued with `motions` (starts relative to their own `start`).
    void set(const std::vector<Motion>& motions, double now) {
        rest_ = at(now);
        motions_ = motions;
    }
    // Places the object immediately, dropping queued motions.
    void place(const Pose& pose) {
        rest_ = pose;
        motions_.clear();
    }
    [[nodiscard]] Pose at(double now) const {
        const Motion* active = nullptr;
        for (const Motion& m : motions_) {
            if (m.start <= now && (active == nullptr || m.start >= active->start)) {
                active = &m;
            }
        }
        return active != nullptr ? evaluate_motion(*active, now) : rest_;
    }
    [[nodiscard]] const std::vector<Motion>& motions() const { return motions_; }
    // True while a motion is running or still waiting to start.
    [[nodiscard]] bool busy(double now) const {
        for (const Motion& m : motions_) {
            if (now < m.start + m.duration) {
                return true;
            }
        }
        return false;
    }

private:
    Pose rest_;
    std::vector<Motion> motions_;
};

}  // namespace mds
