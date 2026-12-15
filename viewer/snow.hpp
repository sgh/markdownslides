#pragma once
// Snowfall (the snow content effect): flakes that fall over a slide and settle on top of its
// content, piling up. Plain C++ with no graphics API: the renderer gives it where the content is
// (set_mask, from a coarse level of the content texture) and draws its flakes.
//
// The slide is divided into square cells a little larger than a flake. A cell is solid when there
// is content in it or a flake has settled in it. A falling flake settles in its cell when the cell
// below is solid: on content at once; on snow only when it cannot slide off to a free side, so the
// snow builds up in slopes rather than in towers. A settled flake whose support goes away (the
// content changed, or the flake under it faded) falls again. Flakes in the distance (smaller and
// dimmer) fall past everything.
// Content that comes over settled snow (laid out again a little differently) lifts it onto
// its top, if that is near; otherwise the snow fades out, buried.
//
// There are never more than kMaxFlakes flakes, in the air or settled: as they come near it, the
// oldest fade out (over kFadeTime seconds) to make room for new ones.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace mdsv {

struct SnowSettings {
    float density = 1.0f;     // how many in the air (1: about kAirborne)
    float wind = 0.0f;        // sideways drift (1: a tenth of the slide's height a second; < 0: left)
    bool falling_in = true;   // false (paused): no new flakes; the ones in the air fall on
};

struct Flake {
    float x = 0.0f;           // centre, layer pixels
    float y = 0.0f;
    float r = 0.0f;           // radius, layer pixels (times snow.size when drawn)
    float alpha = 1.0f;
    float vy = 0.0f;          // falling speed, layer pixels a second
    float sway = 0.0f;        // how far it sways from side to side, layer pixels
    float sway_rate = 1.0f;   // radians a second
    float phase = 0.0f;
    float age = 0.0f;         // seconds in the air
    float fade = 1.0f;        // 1, going to 0 as it fades out
    bool fading = false;
    bool far = false;         // in the distance: falls past everything
    bool landed = false;
    int cell = -1;            // landed: its cell
};

class SnowField {
public:
    static constexpr std::size_t kMaxFlakes = 1000;
    static constexpr std::size_t kAirborne = 360;
    static constexpr float kFadeTime = 1.5f;

    // An empty field over a slide of width x height layer pixels; 0 x 0 turns it off.
    void reset(float width, float height, std::uint32_t seed);
    // The slide was laid out again at another size (the window was resized): everything is
    // scaled with it, and the settled snow settles again in the new cells, in the same order. Its
    // content is not known until the next set_mask.
    void resize(float width, float height);
    [[nodiscard]] bool ready() const { return gw_ > 0; }
    [[nodiscard]] float width() const { return width_; }
    [[nodiscard]] float height() const { return height_; }
    // The cell size, layer pixels.
    [[nodiscard]] float cell() const { return cell_; }

    // The content flakes settle on: an RGBA picture of the whole slide, rows top to bottom, of any
    // size (its alpha is the content's coverage).
    void set_mask(const std::uint8_t* rgba, int mw, int mh);

    // Moves everything on by dt seconds (already scaled by the effect's speed).
    void advance(double dt, const SnowSettings& settings);

    [[nodiscard]] const std::vector<Flake>& flakes() const { return flakes_; }
    // Nothing in the air and nothing fading: the picture stands still.
    [[nodiscard]] bool settled() const;
    [[nodiscard]] std::size_t landed_count() const;

private:
    [[nodiscard]] float next01();
    [[nodiscard]] bool in_grid(int gx, int gy) const;
    [[nodiscard]] bool content(int gx, int gy) const;
    [[nodiscard]] bool snow(int gx, int gy) const;
    [[nodiscard]] bool solid(int gx, int gy) const;
    void spawn(float y, const SnowSettings& settings);
    void land(Flake& f, int gx, int gy);
    void unland(Flake& f);
    // A falling flake at its new position: settles, slides off or falls on.
    void collide(Flake& f);

    float width_ = 0.0f;
    float height_ = 0.0f;
    float cell_ = 1.0f;
    int gw_ = 0;
    int gh_ = 0;
    std::vector<std::uint8_t> content_;   // per cell: content there
    std::vector<std::uint16_t> occupied_; // per cell: settled flakes there
    std::vector<Flake> flakes_;           // oldest first
    std::uint32_t rng_ = 1;
    double spawn_credit_ = 0.0;
    bool filled_ = false;                 // the sky has had its first flakes
};

}  // namespace mdsv
