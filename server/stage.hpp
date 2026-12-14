#pragma once

#include "deck.hpp"
#include "presenter.hpp"
#include "protocol.hpp"
#include "stage_math.hpp"

#include <vector>

namespace mds {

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

// Plans camera and slide-layer motion on the 3D stage for one viewer, and keeps a mirror of
// the viewer's tracks so every new motion starts exactly where the viewer currently is.
class StageDirector {
public:
    // Lays the deck out and places the camera on slide `current`. Appends the tracks to send.
    void reset(const Deck& deck, const proto::ViewSize& view, int current, double now,
               std::vector<proto::TrackUpdate>& out);
    // Moves the camera (and, for some transitions, slide layers) for a slide change.
    void navigate(const Navigation& nav, double now, std::vector<proto::TrackUpdate>& out);
    // Flies out to see the whole deck, or back to slide `current`. In the overview one slide is
    // selected (at first `current`): it comes forward and the others dim.
    void set_overview(bool on, int current, double now, std::vector<proto::TrackUpdate>& out);
    [[nodiscard]] bool overview() const noexcept { return overview_; }
    // Overview: selects slide `index` (clamped). The selected slide starts coming forward after
    // `delay` seconds; it comes forward faster than the one losing the selection sinks back.
    void select(int index, double delay, double now, std::vector<proto::TrackUpdate>& out);
    [[nodiscard]] int selected() const noexcept { return selected_; }
    // Overview: the slide nearest the selected one in screen direction (dx, dy) (right, up), as
    // the overview camera sees them; -1 if there is none that way.
    [[nodiscard]] int neighbour(int dx, int dy) const;
    [[nodiscard]] bool busy(double now) const;
    [[nodiscard]] int slide_count() const { return static_cast<int>(poses_.size()); }

private:
    // Queues `motions` (starts relative to now) on a track and records them for sending.
    void emit(std::uint16_t id, Track& track, std::vector<Motion> motions, double now,
              std::vector<proto::TrackUpdate>& out);
    void settle_layers(double delay, double now, std::vector<proto::TrackUpdate>& out);
    // Where the overview camera looks from with slide `selected` chosen: the whole deck, or for
    // slides in one straight row, the few around the selection (they would be tiny otherwise).
    [[nodiscard]] Pose overview_view(int selected) const;
    // Leaving the overview: every slide glides back to its place and full opacity.
    void release_layers(double now, std::vector<proto::TrackUpdate>& out);
    // select(), with the slides taking `move_time` seconds to get to their overview places.
    void select_slide(int index, double delay, double move_time, double now, std::vector<proto::TrackUpdate>& out);
    void transition_3d(const Navigation& nav, double now, std::vector<proto::TrackUpdate>& out);
    // Turns the running 3D transition round: every object it moves heads back the way it came
    // from where it is now, to where it was when the transition began; or, turned round again,
    // on to where the transition ends.
    void retrace(double now, std::vector<proto::TrackUpdate>& out);

    StageGeometry geo_;
    std::vector<Pose> poses_;
    // Where the slides are in the overview: their own places when every slide has a position:,
    // otherwise a grid facing the camera (grid_).
    std::vector<Pose> overview_poses_;
    bool grid_ = false;
    std::vector<Track> layers_;
    std::vector<bool> displaced_;  // layer temporarily away from its world pose
    Track camera_;
    // The running 3D transition, as planned (so it can be turned round, as often as wanted):
    // each object it moves, with its motions as they were sent, from where it was before.
    struct PlannedTrack {
        std::uint16_t id = 0;
        Track plan;
    };
    std::vector<PlannedTrack> plan_;
    bool planned_ = false;
    bool recording_ = false;  // emit() adds to plan_
    double plan_start_ = 0.0;
    double plan_length_ = 0.0;
    double plan_at_ = 0.0;      // how far into the plan it was at the last turn (seconds)
    double plan_turned_ = 0.0;  // when that was
    bool plan_forward_ = true;  // heading for the plan's end
    bool overview_ = false;
    int selected_ = 0;
    bool in_a_row_ = false;  // every slide centre on one straight line (see overview_view)
    Pose overview_camera_;  // where the overview camera ends up
};

}  // namespace mds
