#pragma once

#include "deck.hpp"
#include "presenter.hpp"
#include "protocol.hpp"
#include "stage_math.hpp"

#include <vector>

namespace ts {

// Sizes that tie the 3D stage to the viewer's window.
struct StageGeometry {
    double slide_w = 800.0;  // slide size in world units (= viewer pixels when framed)
    double slide_h = 480.0;
    double fov = 0.0;        // vertical field of view, radians
    double distance = 0.0;   // camera distance at which a slide is framed pixel-exactly
};

StageGeometry stage_geometry(const proto::ViewSize& view);

// World pose of every slide: the deck's layout plus each slide's position/rotation settings.
std::vector<Pose> layout_slides(const Deck& deck, const StageGeometry& geo);
// Camera pose that shows `slide` filling the viewer's slide area.
Pose framing(const Pose& slide, const StageGeometry& geo);
// Camera pose that shows every slide at once.
Pose overview_framing(const std::vector<Pose>& slides, const StageGeometry& geo);

// Plans camera and slide-layer motion on the 3D stage for one GPU viewer, and keeps a mirror of
// the viewer's tracks so every new motion starts exactly where the viewer currently is.
class StageDirector {
public:
    // Lays the deck out and places the camera on slide `current`. Appends the tracks to send.
    void reset(const Deck& deck, const proto::ViewSize& view, int current, double now,
               std::vector<proto::TrackUpdate>& out);
    // Moves the camera (and, for some transitions, slide layers) for a slide change.
    void navigate(const Navigation& nav, double now, std::vector<proto::TrackUpdate>& out);
    // Flies out to see the whole deck, or back to slide `current`.
    void set_overview(bool on, int current, double now, std::vector<proto::TrackUpdate>& out);
    [[nodiscard]] bool overview() const noexcept { return overview_; }
    [[nodiscard]] bool busy(double now) const;
    [[nodiscard]] int slide_count() const { return static_cast<int>(poses_.size()); }

private:
    // Queues `motions` (starts relative to now) on a track and records them for sending.
    void emit(std::uint16_t id, Track& track, std::vector<Motion> motions, double now,
              std::vector<proto::TrackUpdate>& out);
    void settle_layers(double delay, double now, std::vector<proto::TrackUpdate>& out);
    void transition_3d(const Navigation& nav, double now, std::vector<proto::TrackUpdate>& out);

    StageGeometry geo_;
    std::vector<Pose> poses_;
    std::vector<Track> layers_;
    std::vector<bool> displaced_;  // layer temporarily away from its world pose
    Track camera_;
    bool overview_ = false;
};

}  // namespace ts
