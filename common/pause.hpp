#pragma once

// Pausing (the p key): animations come to rest. One that repeats runs on at its own speed to the
// end of its cycle (its start); one that does not (a crawl) eases its clock back to zero; a
// background, marquees, pulse beats and scenes slow down and stop where they are (paused_glide);
// the viewer fades ripple and glitch out, and lets flames die out; fireworks launch no more
// rockets, but those in the air burst and fade as usual. The server applies this to what it
// animates (frame animations, scenes), the viewer to its own clocks.

#include <algorithm>
#include <cmath>

namespace mds {

// How long a clock without a cycle takes to rewind to zero.
inline constexpr double kPauseRewindTime = 1.0;

// Where a clock goes when paused: its next whole cycle (`period` > 0, in clock units, running on
// at `rate` clock units per second) or 0. `at` is its value when the pause began.
inline double pause_target(double at, double period, double rate) {
    if (period <= 0.0) {
        return 0.0;
    }
    if (rate == 0.0) {
        return at;  // it was not moving: it stays where it is
    }
    const double cycles = at / period;
    const double whole = std::round(cycles);
    if (std::abs(cycles - whole) < 1e-9) {
        return whole * period;  // already at the start of a cycle
    }
    return (rate > 0.0 ? std::ceil(cycles) : std::floor(cycles)) * period;
}

// Seconds until a paused clock arrives (see pause_target).
inline double pause_duration(double at, double period, double rate) {
    if (period <= 0.0) {
        return at == 0.0 ? 0.0 : kPauseRewindTime;
    }
    return rate == 0.0 ? 0.0 : std::abs((pause_target(at, period, rate) - at) / rate);
}

// The value of a clock `since` seconds into a pause. Sets `moving` if it has not arrived yet.
inline double paused_clock(double at, double since, double period, double rate, bool& moving) {
    const double target = pause_target(at, period, rate);
    if (period <= 0.0) {
        const double u = std::clamp(since / kPauseRewindTime, 0.0, 1.0);
        if (u < 1.0 && at != 0.0) {
            moving = true;
        }
        const double eased = u * u * (3.0 - 2.0 * u);
        return at + (target - at) * eased;
    }
    const double v = at + since * rate;
    if ((rate > 0.0 && v < target) || (rate < 0.0 && v > target)) {
        moving = true;
        return v;
    }
    return target;
}

// How long a background takes to slow down to a stop, or to get up to speed again.
inline constexpr double kPauseGlideTime = 1.2;
// Paused, fireworks and confetti run on this long (seconds at their speed): the last rockets
// launched burst and fade, the confetti in the air falls out of the picture.
inline constexpr double kFireworksTail = 7.0;

// A clock that was running at `rate` when the pause found it at `at`, `since` seconds ago: it
// slows down evenly and stops. Sets `moving` until it has.
inline double paused_glide(double at, double since, double rate, bool& moving) {
    const double s = std::clamp(since, 0.0, kPauseGlideTime);
    if (s < kPauseGlideTime && rate != 0.0) {
        moving = true;
    }
    return at + rate * (s - s * s / (2.0 * kPauseGlideTime));
}

// After a pause: how much of its speed a background has got back, `since` seconds after play.
inline double resume_speed(double since) {
    return std::clamp(since / kPauseGlideTime, 0.0, 1.0);
}

}  // namespace mds
