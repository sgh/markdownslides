#include "snow.hpp"

#include <algorithm>
#include <cmath>

namespace mdsv {

namespace {

constexpr float kCellOfHeight = 0.0055f;  // a cell: this much of the slide's height
constexpr float kFarShare = 0.35f;        // how many flakes are in the distance
constexpr float kSticky = 0.12f;          // chance a flake settles on snow where it could slide off
constexpr std::size_t kHeadroom = 40;     // the oldest start fading this far below kMaxFlakes
constexpr std::uint8_t kSolidCoverage = 90;  // content coverage (of 255) a cell needs to be solid

}  // namespace

void SnowField::reset(float width, float height, std::uint32_t seed) {
    flakes_.clear();
    content_.clear();
    occupied_.clear();
    spawn_credit_ = 0.0;
    filled_ = false;
    rng_ = seed == 0 ? 1u : seed;
    width_ = std::max(0.0f, width);
    height_ = std::max(0.0f, height);
    if (width_ <= 0.0f || height_ <= 0.0f) {
        gw_ = 0;
        gh_ = 0;
        return;
    }
    cell_ = std::max(1.0f, height_ * kCellOfHeight);
    gw_ = static_cast<int>(std::ceil(width_ / cell_));
    gh_ = static_cast<int>(std::ceil(height_ / cell_));
    content_.assign(static_cast<std::size_t>(gw_) * static_cast<std::size_t>(gh_), 0);
    occupied_.assign(content_.size(), 0);
}

void SnowField::resize(float width, float height) {
    if (!ready() || width <= 0.0f || height <= 0.0f) {
        reset(width, height, rng_);
        return;
    }
    const float sx = width / width_;
    const float sy = height / height_;
    width_ = width;
    height_ = height;
    cell_ = std::max(1.0f, height_ * kCellOfHeight);
    gw_ = static_cast<int>(std::ceil(width_ / cell_));
    gh_ = static_cast<int>(std::ceil(height_ / cell_));
    content_.assign(static_cast<std::size_t>(gw_) * static_cast<std::size_t>(gh_), 0);
    occupied_.assign(content_.size(), 0);
    for (Flake& f : flakes_) {
        f.x *= sx;
        f.y *= sy;
        f.r *= sy;
        f.vy *= sy;
        f.sway *= sy;
        if (!f.landed) {
            continue;
        }
        f.landed = false;
        f.cell = -1;
        // Oldest first: a pile is rebuilt from the bottom, a flake that finds its cell taken
        // goes on top.
        const int gx = std::clamp(static_cast<int>(std::floor(f.x / cell_)), 0, gw_ - 1);
        int gy = std::clamp(static_cast<int>(std::floor(f.y / cell_)), 0, gh_ - 2);
        while (gy >= 0 && snow(gx, gy)) {
            --gy;
        }
        if (gy >= 0) {
            land(f, gx, gy);
        }
    }
}

float SnowField::next01() {
    // xorshift32
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 17;
    rng_ ^= rng_ << 5;
    return static_cast<float>(rng_ >> 8) / 16777216.0f;
}

bool SnowField::in_grid(int gx, int gy) const {
    return gx >= 0 && gy >= 0 && gx < gw_ && gy < gh_;
}

bool SnowField::content(int gx, int gy) const {
    return in_grid(gx, gy) && content_[static_cast<std::size_t>(gy * gw_ + gx)] != 0;
}

bool SnowField::snow(int gx, int gy) const {
    return in_grid(gx, gy) && occupied_[static_cast<std::size_t>(gy * gw_ + gx)] != 0;
}

bool SnowField::solid(int gx, int gy) const {
    return content(gx, gy) || snow(gx, gy);
}

void SnowField::set_mask(const std::uint8_t* rgba, int mw, int mh) {
    if (!ready() || rgba == nullptr || mw <= 0 || mh <= 0) {
        return;
    }
    std::fill(content_.begin(), content_.end(), std::uint8_t{0});
    // A cell is solid if any texel over it is covered enough. A texel marks every cell it
    // overlaps (a coarse mask has texels larger than a cell).
    const float kx = width_ / static_cast<float>(mw) / cell_;   // cells per texel
    const float ky = height_ / static_cast<float>(mh) / cell_;
    for (int ty = 0; ty < mh; ++ty) {
        const int gy0 = std::min(gh_ - 1, static_cast<int>(static_cast<float>(ty) * ky));
        const int gy1 = std::min(gh_ - 1, static_cast<int>(static_cast<float>(ty + 1) * ky - 1e-3f));
        const std::uint8_t* row = rgba + static_cast<std::size_t>(ty) * static_cast<std::size_t>(mw) * 4;
        for (int tx = 0; tx < mw; ++tx) {
            if (row[static_cast<std::size_t>(tx) * 4 + 3] < kSolidCoverage) {
                continue;
            }
            const int gx0 = std::min(gw_ - 1, static_cast<int>(static_cast<float>(tx) * kx));
            const int gx1 = std::min(gw_ - 1, static_cast<int>(static_cast<float>(tx + 1) * kx - 1e-3f));
            for (int gy = gy0; gy <= gy1; ++gy) {
                for (int gx = gx0; gx <= gx1; ++gx) {
                    content_[static_cast<std::size_t>(gy * gw_ + gx)] = 1;
                }
            }
        }
    }
}

void SnowField::spawn(float y, const SnowSettings& settings) {
    Flake f;
    f.far = next01() < kFarShare;
    const float h = height_;
    if (f.far) {
        f.r = cell_ * (0.18f + 0.12f * next01());
        f.alpha = 0.35f + 0.2f * next01();
        f.vy = h * (0.05f + 0.03f * next01());
    } else {
        f.r = cell_ * (0.32f + 0.23f * next01());
        f.alpha = 0.8f + 0.2f * next01();
        f.vy = h * (0.09f + 0.06f * next01());
    }
    f.sway = cell_ * (0.6f + 1.4f * next01());
    f.sway_rate = 1.2f + 1.6f * next01();
    f.phase = 6.2831853f * next01();
    // Wider than the slide upwind, so the wind brings flakes in at the edge.
    const float margin = std::abs(settings.wind) * 0.1f * h * 8.0f + cell_ * 4.0f;
    f.x = -margin + (width_ + 2.0f * margin) * next01();
    f.y = y;
    flakes_.push_back(f);
}

void SnowField::land(Flake& f, int gx, int gy) {
    f.landed = true;
    f.cell = gy * gw_ + gx;
    ++occupied_[static_cast<std::size_t>(f.cell)];
    // Snug at the bottom of its cell, on whatever it rests on.
    f.x = (static_cast<float>(gx) + 0.3f + 0.4f * next01()) * cell_;
    f.y = (static_cast<float>(gy) + 0.72f) * cell_;
}

void SnowField::unland(Flake& f) {
    if (f.landed && f.cell >= 0) {
        std::uint16_t& n = occupied_[static_cast<std::size_t>(f.cell)];
        n = static_cast<std::uint16_t>(n > 0 ? n - 1 : 0);
    }
    f.landed = false;
    f.cell = -1;
    f.age = 0.0f;
}

void SnowField::collide(Flake& f) {
    const int gx = static_cast<int>(std::floor(f.x / cell_));
    const int gy = static_cast<int>(std::floor(f.y / cell_));
    if (!in_grid(gx, gy) || gy + 1 >= gh_ || content(gx, gy)) {
        return;  // off the slide, at its bottom edge, or passing through content
    }
    if (snow(gx, gy)) {
        // Blown into a drift: it settles on top of it.
        for (int k = 1; k <= 3; ++k) {
            if (gy - k >= 0 && !solid(gx, gy - k)) {
                land(f, gx, gy - k);
                return;
            }
        }
        f.fading = true;  // deep inside: it merges into the drift
        return;
    }
    if (!solid(gx, gy + 1)) {
        return;
    }
    if (content(gx, gy + 1)) {
        land(f, gx, gy);
        return;
    }
    // On snow: it slides off a side that is free, unless it sticks; never on a peak (snow on
    // neither side below it), so the snow cannot grow in thin towers.
    const bool can_left = gx - 1 < 0 || (!solid(gx - 1, gy + 1) && !solid(gx - 1, gy));
    const bool can_right = gx + 1 >= gw_ || (!solid(gx + 1, gy + 1) && !solid(gx + 1, gy));
    const bool peak = !solid(gx - 1, gy + 1) && !solid(gx + 1, gy + 1);
    if ((can_left || can_right) && (peak || next01() >= kSticky)) {
        int side = can_left ? -1 : 1;
        if (can_left && can_right && next01() < 0.5f) {
            side = 1;
        }
        f.x = (static_cast<float>(gx + side) + 0.5f) * cell_;
        return;
    }
    land(f, gx, gy);
}

void SnowField::advance(double dt, const SnowSettings& settings) {
    if (!ready()) {
        return;
    }
    const float t = static_cast<float>(std::max(0.0, dt));
    const std::size_t airborne_goal =
        std::min<std::size_t>(kMaxFlakes * 6 / 10,
                              static_cast<std::size_t>(std::max(0.0f, settings.density) * static_cast<float>(kAirborne)));

    // New flakes: the sky fills at once the first time, then they come in at the top.
    if (settings.falling_in && airborne_goal > 0) {
        if (!filled_) {
            filled_ = true;
            for (std::size_t i = 0; i < airborne_goal && flakes_.size() < kMaxFlakes; ++i) {
                spawn(height_ * (next01() * 1.05f - 0.05f), settings);
            }
        }
        std::size_t airborne = 0;
        for (const Flake& f : flakes_) {
            airborne += f.landed ? 0 : 1;
        }
        // About as many a second as leave the air (a flake falls for some ten seconds).
        spawn_credit_ += dt * static_cast<double>(airborne_goal) / 10.0;
        while (spawn_credit_ >= 1.0) {
            spawn_credit_ -= 1.0;
            if (airborne < airborne_goal + airborne_goal / 8 && flakes_.size() < kMaxFlakes) {
                spawn(-cell_ * (1.0f + 6.0f * next01()), settings);
                ++airborne;
            }
        }
    } else {
        spawn_credit_ = 0.0;
    }
    if (dt <= 0.0) {
        return;  // standing still (--still, or speed 0): the sky is filled, nothing moves
    }

    const float vx = settings.wind * 0.1f * height_;
    const float margin = std::abs(settings.wind) * 0.1f * height_ * 8.0f + cell_ * 4.0f;
    for (Flake& f : flakes_) {
        if (f.fading) {
            f.fade -= t / kFadeTime;
        }
        if (f.landed) {
            const int gx = f.cell % gw_;
            const int gy = f.cell / gw_;
            if (content(gx, gy)) {
                // Content came over it: onto its top if that is near, else buried.
                int top = -1;
                for (int k = 1; k <= 8 && gy - k >= 0 && top < 0; ++k) {
                    if (!solid(gx, gy - k)) {
                        top = gy - k;
                    }
                }
                if (top >= 0 && !f.fading) {
                    unland(f);
                    land(f, gx, top);
                } else {
                    f.fading = true;
                }
            } else if (!solid(gx, gy + 1)) {
                unland(f);  // what it rested on is gone: it falls again
            }
            continue;
        }
        // In the air: small steps, so it cannot fall through a thin line.
        const float fall = f.vy * t;
        const int steps = std::max(1, static_cast<int>(std::ceil(fall / (cell_ * 0.5f))));
        const float st = t / static_cast<float>(steps);
        for (int s = 0; s < steps && !f.landed && !f.fading; ++s) {
            f.age += st;
            f.x += (vx + f.sway * f.sway_rate * std::cos(f.phase + f.sway_rate * f.age)) * st;
            f.y += f.vy * st;
            if (f.x < -margin) {
                f.x += width_ + 2.0f * margin;
            } else if (f.x > width_ + margin) {
                f.x -= width_ + 2.0f * margin;
            }
            if (!f.far) {
                collide(f);
            }
        }
        if (!f.landed && f.y - f.r > height_) {
            f.fading = true;
            f.fade = 0.0f;  // out of the picture
        }
    }

    // Gone: faded out.
    std::size_t kept = 0;
    for (std::size_t i = 0; i < flakes_.size(); ++i) {
        Flake& f = flakes_[i];
        if (f.fading && f.fade <= 0.0f) {
            unland(f);
            continue;
        }
        if (kept != i) {
            flakes_[kept] = f;
        }
        ++kept;
    }
    flakes_.resize(kept);

    // Near the limit the oldest fade out, to make room.
    std::size_t fading = 0;
    for (const Flake& f : flakes_) {
        fading += f.fading ? 1 : 0;
    }
    for (std::size_t i = 0; i < flakes_.size() && flakes_.size() - fading > kMaxFlakes - kHeadroom; ++i) {
        if (!flakes_[i].fading) {
            flakes_[i].fading = true;
            ++fading;
        }
    }
}

bool SnowField::settled() const {
    for (const Flake& f : flakes_) {
        if (!f.landed || f.fading) {
            return false;
        }
    }
    return true;
}

std::size_t SnowField::landed_count() const {
    std::size_t n = 0;
    for (const Flake& f : flakes_) {
        n += f.landed ? 1 : 0;
    }
    return n;
}

}  // namespace mdsv
