#include "stage.hpp"

#include "hash.hpp"

#include <algorithm>
#include <cmath>

namespace mds {

namespace {

constexpr double kFieldOfView = 40.0 * kPi / 180.0;
constexpr double kOverviewTime = 1.1;
constexpr double kSelectTime = 0.3;       // overview: moving the selection
constexpr double kFocusTime = 0.15;       // ... the newly selected slide comes forward quickly
constexpr double kUnfocusTime = 0.45;     // ... and the one it leaves sinks back slowly
constexpr double kSelectLift = 0.15;      // the selected slide comes this part of the way to the camera
constexpr double kUnselectedOpacity = 0.45;
constexpr int kRowWindow = 5;             // slides in a row: how many the overview shows at once
constexpr double kPanTime = 0.45;         // ... and how long the camera takes to follow the selection

// True if every slide centre lies on one straight line (within a tenth of a slide).
bool centres_in_a_row(const std::vector<Pose>& poses, double slide_h) {
    if (poses.size() < 3) {
        return true;
    }
    const Vec3 a = poses.front().position;
    Vec3 dir;
    for (const Pose& p : poses) {
        if (length(p.position - a) > length(dir)) {
            dir = p.position - a;
        }
    }
    if (length(dir) < 1e-9) {
        return true;
    }
    dir = normalized(dir);
    for (const Pose& p : poses) {
        const Vec3 v = p.position - a;
        if (length(v - dir * dot(v, dir)) > 0.1 * slide_h) {
            return false;
        }
    }
    return true;
}

const Vec3 kUp{0.0, 1.0, 0.0};
const Vec3 kRight{1.0, 0.0, 0.0};
const Vec3 kFront{0.0, 0.0, 1.0};

Motion instant(const Pose& pose, double delay) {
    Motion m;
    m.start = delay;
    m.duration = 0.0;
    m.ease = MotionEase::Linear;
    m.path = PathKind::Linear;
    m.from = pose;
    m.to = pose;
    return m;
}

Motion linear(const Pose& from, const Pose& to, double duration, MotionEase ease) {
    Motion m;
    m.duration = duration;
    m.ease = ease;
    m.path = PathKind::Linear;
    m.from = from;
    m.to = to;
    return m;
}

// Camera flight between two poses along a curve that pulls back from the slides, so both stay in
// view for most of the way. `lift` scales how far it pulls back.
Motion flight(const Pose& from, const Pose& to, double duration, double lift, double slide_h) {
    Motion m;
    m.duration = duration;
    m.ease = MotionEase::Smooth;
    m.path = PathKind::Curve;
    m.from = from;
    m.to = to;
    Vec3 back = rotate(from.rotation, kFront) + rotate(to.rotation, kFront);
    if (length(back) < 0.2) {
        back = kUp;
    }
    const double separation = length(to.position - from.position);
    const Vec3 mid = lerp(from.position, to.position, 0.5);
    m.aux = mid + normalized(back) * (separation * 0.45 * lift + slide_h * 0.35 * lift);
    return m;
}

// The camera from A's framing to B's in one eased sweep: its distance from the slides goes
// exponentially up to `reach` times the usual and back (the view shrinks and grows at an even
// rate), while it rolls `roll` radians about its line of sight. Sent as short straight steps that
// join up: the viewer has no such path.
std::vector<Motion> sweep(const Pose& slide_a, const Pose& slide_b, const Pose& cam_from, const Pose& cam_to, double t,
                          double reach, double roll, double distance) {
    const double k = std::log(reach);
    const int n = 60;
    std::vector<Motion> out;
    Pose prev = cam_from;
    for (int i = 1; i <= n; ++i) {
        const double u = apply_ease(MotionEase::Smooth, static_cast<double>(i) / n);
        Pose p = cam_from;
        const Quat facing = slerp(slide_a.rotation, slide_b.rotation, u);
        const double d = distance * std::exp(k * std::sin(kPi * u));
        p.position = lerp(slide_a.position, slide_b.position, u) + rotate(facing, kFront * d);
        p.rotation = quat_normalized(facing * axis_angle(kFront, roll * u));
        if (i == n) {
            p = cam_to;
        }
        Motion m = linear(prev, p, t / n, MotionEase::Linear);
        m.start = t * (i - 1) / n;
        out.push_back(m);
        prev = p;
    }
    return out;
}

void ring_pose(int i, int per_turn, double side, Pose& p) {
    const double step = 2.0 * kPi / per_turn;
    const double radius = side / (2.0 * std::tan(kPi / per_turn));  // polygon apothem
    const double th = step * i;
    p.position = {radius * std::sin(th), 0.0, radius * std::cos(th) - radius};
    p.rotation = axis_angle(kUp, th);
}

// The overview's grid: rows of slides facing the camera, about as many columns as rows (slides
// are the window's shape, so the grid is too), centred on where the deck's slides are.
std::vector<Pose> grid_poses(const std::vector<Pose>& poses, const StageGeometry& geo) {
    const int n = static_cast<int>(poses.size());
    const int cols = std::max(1, static_cast<int>(std::ceil(std::sqrt(static_cast<double>(n)))));
    const int rows = (n + cols - 1) / cols;
    Vec3 centre;
    for (const Pose& p : poses) {
        centre = centre + p.position;
    }
    centre = centre * (1.0 / std::max(1, n));
    const double dx = geo.slide_w * 1.1;
    const double dy = geo.slide_h * 1.15;
    std::vector<Pose> out(poses.size());
    for (int i = 0; i < n; ++i) {
        Pose& p = out[static_cast<std::size_t>(i)];
        p.width = geo.slide_w;
        p.height = geo.slide_h;
        p.position = centre + Vec3{((i % cols) - (cols - 1) * 0.5) * dx, ((rows - 1) * 0.5 - (i / cols)) * dy, 0.0};
    }
    return out;
}

}  // namespace

StageGeometry stage_geometry(const proto::ViewSize& view) {
    StageGeometry g;
    // Slides are laid out in viewer pixels at the window's size.
    g.slide_w = static_cast<double>(view.view_w);
    g.slide_h = static_cast<double>(view.view_h);
    g.fov = kFieldOfView;
    g.distance = (static_cast<double>(view.view_h) * 0.5) / std::tan(kFieldOfView * 0.5);
    return g;
}

std::vector<Pose> layout_slides(const Deck& deck, const StageGeometry& geo) {
    const int n = static_cast<int>(deck.slides.size());
    const double w = geo.slide_w;
    const double h = geo.slide_h;
    std::string layout = deck.layout;
    if ((layout == "circle" || layout == "helix") && n < 3) {
        layout = "line";
    }
    const int grid_cols = std::max(1, static_cast<int>(std::ceil(std::sqrt(static_cast<double>(n)))));
    const int per_turn = std::clamp(n, 3, 8);

    std::vector<Pose> out(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        Pose& p = out[static_cast<std::size_t>(i)];
        p.width = w;
        p.height = h;
        if (layout == "grid") {
            p.position = {(i % grid_cols) * w * 1.15, -static_cast<double>(i / grid_cols) * h * 1.2, 0.0};
        } else if (layout == "circle") {
            ring_pose(i, n, w * 1.15, p);
        } else if (layout == "helix") {
            ring_pose(i, per_turn, w * 1.15, p);
            p.position.y = -i * h * 1.35 / per_turn;
        } else if (layout == "stack") {
            // Deeper than the framing distance, so the previous slide is behind the camera.
            p.position = {0.0, 0.0, -i * geo.distance * 1.6};
        } else if (layout == "scatter") {
            const std::uint32_t k = static_cast<std::uint32_t>(i);
            p.position = {i * w * 1.15 + (hash01(k, 1) - 0.5) * w * 0.3, (hash01(k, 2) - 0.5) * h * 1.4,
                          (hash01(k, 3) - 0.5) * h * 1.6};
            p.rotation = euler_degrees((hash01(k, 4) - 0.5) * 16.0, (hash01(k, 5) - 0.5) * 40.0,
                                       (hash01(k, 6) - 0.5) * 12.0);
        } else {  // line
            p.position = {i * w * 1.2, 0.0, 0.0};
        }
        const SlideSettings& s = deck.slides[static_cast<std::size_t>(i)].settings;
        if (s.has_position) {
            p.position = {s.position[0] * w, s.position[1] * h, s.position[2] * h};
        }
        p.rotation = quat_normalized(p.rotation * euler_degrees(s.rotation[0], s.rotation[1], s.rotation[2]));
    }
    return out;
}

Pose framing(const Pose& slide, const StageGeometry& geo) {
    Pose cam;
    cam.position = slide.position + rotate(slide.rotation, kFront * geo.distance);
    cam.rotation = slide.rotation;
    cam.height = geo.fov;
    return cam;
}

Pose overview_framing(const std::vector<Pose>& slides, const StageGeometry& geo) {
    Pose cam;
    cam.height = geo.fov;
    if (slides.empty()) {
        cam.position = kFront * geo.distance;
        return cam;
    }
    Vec3 centre;
    Vec3 normals;
    for (const Pose& p : slides) {
        centre = centre + p.position;
        normals = normals + rotate(p.rotation, kFront);
    }
    centre = centre * (1.0 / static_cast<double>(slides.size()));
    double radius = 0.0;
    const double half_diag = 0.5 * std::sqrt(geo.slide_w * geo.slide_w + geo.slide_h * geo.slide_h);
    for (const Pose& p : slides) {
        radius = std::max(radius, length(p.position - centre) + half_diag);
    }
    // Look from the side most slides face, raised and turned a little so the arrangement reads as
    // 3D. Rings and spirals face every way: look at them from the front and above.
    Vec3 dir;
    if (length(normals) < 0.3 * static_cast<double>(slides.size())) {
        dir = normalized(Vec3{0.25, 0.65, 1.0});
    } else {
        dir = normalized(normalized(normals) + Vec3{0.3, 0.4, 0.0});
    }
    const double dist = radius / std::tan(geo.fov * 0.5) * 0.92;
    cam.position = centre + dir * dist;
    cam.rotation = look_rotation(centre - cam.position, kUp);
    return cam;
}

void StageDirector::emit(std::uint16_t id, Track& track, std::vector<Motion> motions, double now,
                         std::vector<proto::TrackUpdate>& out) {
    proto::TrackUpdate update;
    update.id = id;
    update.motions = motions;
    for (Motion& m : motions) {
        m.start += now;
    }
    track.set(motions, now);
    if (recording_) {
        PlannedTrack p;
        p.id = id;
        p.plan = track;
        bool replaced = false;
        for (PlannedTrack& q : plan_) {
            if (q.id == id) {
                q = p;
                replaced = true;
            }
        }
        if (!replaced) {
            plan_.push_back(p);
        }
    }
    out.push_back(std::move(update));
}

void StageDirector::reset(const Deck& deck, const proto::ViewSize& view, int current, double now,
                          std::vector<proto::TrackUpdate>& out) {
    geo_ = stage_geometry(view);
    poses_ = layout_slides(deck, geo_);
    layers_.assign(poses_.size(), Track{});
    displaced_.assign(poses_.size(), false);
    overview_ = false;
    planned_ = false;
    // The overview keeps the slides where they are only if the deck places every one of them.
    grid_ = false;
    for (const Slide& slide : deck.slides) {
        grid_ = grid_ || !slide.settings.has_position;
    }
    overview_poses_ = grid_ ? grid_poses(poses_, geo_) : poses_;
    in_a_row_ = !grid_ && centres_in_a_row(poses_, geo_.slide_h);
    for (std::size_t i = 0; i < poses_.size(); ++i) {
        emit(static_cast<std::uint16_t>(i), layers_[i], {instant(poses_[i], 0.0)}, now, out);
    }
    Pose cam;
    if (poses_.empty()) {
        cam.height = geo_.fov;
        cam.position = kFront * geo_.distance;
    } else {
        cam = framing(poses_[static_cast<std::size_t>(std::clamp(current, 0, slide_count() - 1))], geo_);
    }
    emit(proto::kCameraTrack, camera_, {instant(cam, 0.0)}, now, out);
}

bool StageDirector::busy(double now) const {
    if (camera_.busy(now)) {
        return true;
    }
    for (const Track& t : layers_) {
        if (t.busy(now)) {
            return true;
        }
    }
    return false;
}

void StageDirector::settle_layers(double delay, double now, std::vector<proto::TrackUpdate>& out) {
    for (std::size_t i = 0; i < poses_.size(); ++i) {
        if (displaced_[i]) {
            emit(static_cast<std::uint16_t>(i), layers_[i], {instant(poses_[i], delay)}, now, out);
            displaced_[i] = delay > 0.0;  // still away until the settle motion has run
        }
    }
}

void StageDirector::set_overview(bool on, int current, double now, std::vector<proto::TrackUpdate>& out) {
    if (poses_.empty() || on == overview_) {
        return;
    }
    overview_ = on;
    planned_ = false;  // a transition it interrupts is not turned round any more
    const Pose from = camera_.at(now);
    Pose to;
    if (on) {
        settle_layers(0.0, now, out);
        overview_camera_ = overview_view(current);
        to = overview_camera_;
    } else {
        release_layers(now, out);
        to = framing(poses_[static_cast<std::size_t>(std::clamp(current, 0, slide_count() - 1))], geo_);
    }
    emit(proto::kCameraTrack, camera_, {linear(from, to, kOverviewTime, MotionEase::Smooth)}, now, out);
    if (on && grid_) {
        // Every slide flies to its place in the grid while the camera pulls back.
        select_slide(current, 0.0, kOverviewTime, now, out);
    } else if (on) {
        // The selected slide comes forward only when the camera is nearly out: it moves towards
        // where the camera ends up, and while the camera is still close that would look like a
        // zoom in.
        select_slide(current, kOverviewTime * 0.75, kSelectTime, now, out);
    }
}

void StageDirector::release_layers(double now, std::vector<proto::TrackUpdate>& out) {
    for (std::size_t i = 0; i < poses_.size(); ++i) {
        if (displaced_[i]) {
            emit(static_cast<std::uint16_t>(i), layers_[i],
                 {linear(layers_[i].at(now), poses_[i], grid_ ? kOverviewTime : kSelectTime, MotionEase::Smooth)},
                 now, out);
            displaced_[i] = false;
        }
    }
}

void StageDirector::select(int index, double delay, double now, std::vector<proto::TrackUpdate>& out) {
    select_slide(index, delay, kSelectTime, now, out);
}

void StageDirector::select_slide(int index, double delay, double move_time, double now,
                                 std::vector<proto::TrackUpdate>& out) {
    if (!overview_ || poses_.empty()) {
        return;
    }
    selected_ = std::clamp(index, 0, slide_count() - 1);
    const Pose view = overview_view(selected_);
    if (length(view.position - overview_camera_.position) > 1e-6) {
        // A row of slides: the camera follows the selection along it.
        overview_camera_ = view;
        emit(proto::kCameraTrack, camera_, {linear(camera_.at(now), view, kPanTime, MotionEase::Smooth)}, now, out);
    }
    for (std::size_t i = 0; i < poses_.size(); ++i) {
        Pose target = overview_poses_[i];
        if (static_cast<int>(i) == selected_) {
            // Straight towards the overview camera: same place on screen, larger, in front.
            target.position = target.position + (overview_camera_.position - target.position) * kSelectLift;
        } else {
            target.opacity = kUnselectedOpacity;
        }
        double time = move_time;
        if (move_time == kSelectTime) {  // a change of selection (not the overview opening)
            time = static_cast<int>(i) == selected_ ? kFocusTime : kUnfocusTime;
        }
        Motion m = linear(layers_[i].at(now), target, time, MotionEase::Smooth);
        if (static_cast<int>(i) == selected_) {
            m.start = delay;
        }
        emit(static_cast<std::uint16_t>(i), layers_[i], {m}, now, out);
        displaced_[i] = true;
    }
}

Pose StageDirector::overview_view(int selected) const {
    if (grid_) {
        // Straight on, the whole grid filling the window.
        Vec3 lo = overview_poses_.front().position;
        Vec3 hi = lo;
        for (const Pose& p : overview_poses_) {
            lo = Vec3{std::min(lo.x, p.position.x), std::min(lo.y, p.position.y), lo.z};
            hi = Vec3{std::max(hi.x, p.position.x), std::max(hi.y, p.position.y), hi.z};
        }
        const Vec3 centre = lerp(lo, hi, 0.5);
        const double half_w = (hi.x - lo.x) * 0.5 + geo_.slide_w * 0.5;
        const double half_h = (hi.y - lo.y) * 0.5 + geo_.slide_h * 0.5;
        const double aspect = geo_.slide_w / std::max(geo_.slide_h, 1.0);
        const double tan_half = std::tan(geo_.fov * 0.5);
        Pose cam;
        cam.height = geo_.fov;
        cam.position = centre + kFront * (std::max(half_h / tan_half, half_w / (tan_half * aspect)) * 1.06);
        return cam;
    }
    if (!in_a_row_ || slide_count() <= kRowWindow) {
        return overview_framing(poses_, geo_);
    }
    // The window of kRowWindow slides centred on the selection, held still near the ends, seen
    // from the front and a little above, as wide as the window.
    const int first = std::clamp(selected - kRowWindow / 2, 0, slide_count() - kRowWindow);
    Vec3 centre;
    for (int i = first; i < first + kRowWindow; ++i) {
        centre = centre + poses_[static_cast<std::size_t>(i)].position;
    }
    // The direction the whole deck faces, so the camera only slides along the row as it follows.
    Vec3 normals;
    for (const Pose& p : poses_) {
        normals = normals + rotate(p.rotation, kFront);
    }
    centre = centre * (1.0 / kRowWindow);
    const Vec3 front = length(normals) > 1e-6 ? normalized(normals) : kFront;
    const Vec3 dir = normalized(front + kUp * 0.35);
    const Vec3 across = normalized(cross(kUp, dir));
    double half = 0.0;
    for (int i = first; i < first + kRowWindow; ++i) {
        const Pose& p = poses_[static_cast<std::size_t>(i)];
        half = std::max(half, std::abs(dot(p.position - centre, across)) + 0.5 * std::max(p.width, geo_.slide_w));
    }
    const double aspect = geo_.slide_w / std::max(geo_.slide_h, 1.0);
    Pose cam;
    cam.height = geo_.fov;
    cam.position = centre + dir * (half * 1.08 / (std::tan(geo_.fov * 0.5) * aspect));
    cam.rotation = look_rotation(centre - cam.position, kUp);
    return cam;
}

int StageDirector::neighbour(int dx, int dy) const {
    if (poses_.empty()) {
        return -1;
    }
    // Slide centres as the overview camera sees them (perspective divided).
    const Vec3 right = rotate(overview_camera_.rotation, kRight);
    const Vec3 up = rotate(overview_camera_.rotation, kUp);
    const Vec3 forward = rotate(overview_camera_.rotation, kFront * -1.0);
    std::vector<double> sx(poses_.size());
    std::vector<double> sy(poses_.size());
    for (std::size_t i = 0; i < poses_.size(); ++i) {
        const Vec3 v = overview_poses_[i].position - overview_camera_.position;
        const double depth = std::max(dot(v, forward), 1e-6);
        sx[i] = dot(v, right) / depth;
        sy[i] = dot(v, up) / depth;
    }
    const std::size_t from = static_cast<std::size_t>(selected_);
    // Prefer slides within 60 degrees of the direction, then any slide on that side; nearer
    // ones first, sideways distance counting double.
    int best = -1;
    double best_score = 0.0;
    for (int pass = 0; pass < 2 && best < 0; ++pass) {
        for (std::size_t i = 0; i < poses_.size(); ++i) {
            if (i == from) {
                continue;
            }
            const double ddx = sx[i] - sx[from];
            const double ddy = sy[i] - sy[from];
            const double along = ddx * dx + ddy * dy;
            const double across = std::abs(ddx * dy - ddy * dx);
            if (along <= 1e-6 || (pass == 0 && across > along * 1.75)) {
                continue;
            }
            const double score = along + 2.0 * across;
            if (best < 0 || score < best_score) {
                best = static_cast<int>(i);
                best_score = score;
            }
        }
    }
    return best;
}

void StageDirector::navigate(const Navigation& nav, double now, std::vector<proto::TrackUpdate>& out) {
    if (nav.to < 0 || nav.to >= slide_count()) {
        return;
    }
    const Pose target = framing(poses_[static_cast<std::size_t>(nav.to)], geo_);
    if (overview_) {
        // Leaving the overview: fly from wherever the camera is straight to the chosen slide.
        overview_ = false;
        planned_ = false;
        release_layers(now, out);
        emit(proto::kCameraTrack, camera_, {linear(camera_.at(now), target, kOverviewTime, MotionEase::Smooth)}, now, out);
        return;
    }
    if (nav.retrace && !nav.cut && is_3d_transition(nav.kind)) {
        retrace(now, out);
        return;
    }
    planned_ = false;
    settle_layers(0.0, now, out);
    if (nav.cut || !is_3d_transition(nav.kind) || nav.from < 0 || nav.from >= slide_count()) {
        // Flat transitions are drawn into the slide's own cells; the camera just cuts.
        emit(proto::kCameraTrack, camera_, {instant(target, 0.0)}, now, out);
        return;
    }
    plan_.clear();
    recording_ = true;
    transition_3d(nav, now, out);
    recording_ = false;
    planned_ = !plan_.empty();
    plan_start_ = now;
    plan_length_ = nav.duration;
    plan_at_ = 0.0;
    plan_turned_ = now;
    plan_forward_ = true;
}

namespace {

bool same_pose(const Pose& a, const Pose& b) {
    const double e = 1e-9;
    return length(a.position - b.position) < e && std::abs(a.rotation.w - b.rotation.w) < e &&
           std::abs(a.rotation.x - b.rotation.x) < e && std::abs(a.rotation.y - b.rotation.y) < e &&
           std::abs(a.rotation.z - b.rotation.z) < e && std::abs(a.width - b.width) < e &&
           std::abs(a.height - b.height) < e && std::abs(a.opacity - b.opacity) < e;
}

}  // namespace

void StageDirector::retrace(double now, std::vector<proto::TrackUpdate>& out) {
    if (!planned_ || plan_length_ <= 0.0) {
        return;
    }
    const double L = plan_length_;
    const double f = std::clamp(plan_at_ + (plan_forward_ ? 1.0 : -1.0) * (now - plan_turned_), 0.0, L);
    plan_forward_ = !plan_forward_;
    plan_at_ = f;
    plan_turned_ = now;
    const double target = plan_forward_ ? L : 0.0;
    const double remaining = std::abs(target - f);
    // The plan is walked in small straight steps, at the speed it was planned at: its own paths
    // and easing, whichever way round, and as often as it is turned.
    const int steps = remaining > 0.0 ? std::max(1, static_cast<int>(std::ceil(48.0 * remaining / L))) : 0;
    const double dt = steps > 0 ? remaining / steps : 0.0;
    const double inside = 1e-6;  // just short of the ends: objects jump there (see transition_3d)
    for (const PlannedTrack& p : plan_) {
        std::vector<Motion> motions;
        Pose prev = p.plan.at(plan_start_ + std::clamp(f, inside, L - inside));
        motions.push_back(instant(prev, 0.0));
        for (int k = 1; k <= steps; ++k) {
            double x = f + (target - f) * static_cast<double>(k) / steps;
            x = std::clamp(x, inside, L - inside);
            const Pose next = p.plan.at(plan_start_ + x);
            if (!same_pose(prev, next)) {
                Motion m = linear(prev, next, dt, MotionEase::Linear);
                m.start = dt * (k - 1);
                motions.push_back(m);
            }
            prev = next;
        }
        // Where the transition leaves it, or where it was before the transition.
        const Pose end = plan_forward_ ? p.plan.at(plan_start_ + L + inside) : p.plan.at(plan_start_ - inside);
        motions.push_back(instant(end, remaining));
        Track& track = p.id == proto::kCameraTrack ? camera_ : layers_[p.id];
        emit(p.id, track, motions, now, out);
    }
}

void StageDirector::transition_3d(const Navigation& nav, double now, std::vector<proto::TrackUpdate>& out) {
    const std::size_t a = static_cast<std::size_t>(nav.from);
    const std::size_t b = static_cast<std::size_t>(nav.to);
    const Pose& slide_a = poses_[a];
    const Pose& slide_b = poses_[b];
    const Pose cam_from = camera_.at(now);
    const Pose cam_to = framing(slide_b, geo_);
    const double t = nav.duration;
    const double sign = nav.backward ? -1.0 : 1.0;

    switch (nav.kind) {
        case TransitionKind::Fly: {
            emit(proto::kCameraTrack, camera_, {flight(cam_from, cam_to, t, 1.0, geo_.slide_h)}, now, out);
            return;
        }
        case TransitionKind::Zoom: {
            // Back, far enough to see both slides and what lies around them, and down into B, in
            // one sweep: the view shrinks and grows at an even rate, slowing to a standstill only
            // at A and B.
            const double separation = length(slide_b.position - slide_a.position);
            const double reach = std::max(2.4, 1.4 * (separation + geo_.slide_w) / geo_.slide_w);
            emit(proto::kCameraTrack, camera_, sweep(slide_a, slide_b, cam_from, cam_to, t, reach, 0.0, geo_.distance), now, out);
            return;
        }
        case TransitionKind::Spin: {
            // A corkscrew: one whole roll about the line of sight on the way from A to B, the
            // camera backing off a little so the turning slide stays in view. Back: the other way.
            const double separation = length(slide_b.position - slide_a.position);
            const double reach = std::max(1.7, 0.9 * (separation + geo_.slide_w) / geo_.slide_w);
            emit(proto::kCameraTrack, camera_, sweep(slide_a, slide_b, cam_from, cam_to, t, reach, 2.0 * kPi * sign,
                       geo_.distance),
                 now, out);
            return;
        }
        case TransitionKind::Cube:
        case TransitionKind::Flip: {
            // B is put on a face of a box behind A (cube: the side face; flip: A's back) and the
            // camera orbits round to it. When the orbit ends, B and the camera both jump to B's
            // real place: their relative position is unchanged, so nothing moves on screen.
            const bool cube = nav.kind == TransitionKind::Cube;
            const Quat qa = slide_a.rotation;
            const double depth = cube ? slide_a.width * 0.5 : 0.0;
            const Vec3 pivot = slide_a.position + rotate(qa, kFront * -depth);
            const double angle = (cube ? kPi * 0.5 : kPi) * sign;

            Pose face = slide_b;
            face.rotation = quat_normalized(qa * axis_angle(kUp, angle));
            face.position = pivot + rotate(face.rotation, kFront * depth);
            displaced_[b] = true;
            emit(static_cast<std::uint16_t>(b), layers_[b], {instant(face, 0.0), instant(slide_b, t)}, now, out);
            // The camera swings out round the box, past the slides that stand next to A (between
            // A and B when they are far apart): close up, they would flash by. Only A and B are
            // shown until the turn is over.
            for (std::size_t i = 0; i < poses_.size(); ++i) {
                if (i != a && i != b) {
                    Pose hidden = poses_[i];
                    hidden.opacity = 0.0;
                    displaced_[i] = true;
                    emit(static_cast<std::uint16_t>(i), layers_[i], {instant(hidden, 0.0), instant(poses_[i], t)}, now,
                         out);
                }
            }

            Motion orbit;
            orbit.duration = t;
            orbit.ease = MotionEase::Smooth;
            orbit.path = PathKind::Orbit;
            orbit.from = framing(slide_a, geo_);
            orbit.to = orbit.from;
            orbit.aux = pivot;
            orbit.axis = rotate(qa, kUp);
            orbit.angle = angle;
            emit(proto::kCameraTrack, camera_, {orbit, instant(cam_to, t)}, now, out);
            return;
        }
        case TransitionKind::Fall: {
            // The camera is already on B; A is held just in front of B and tips over towards the
            // viewer, fading out, then goes back to its own place.
            emit(proto::kCameraTrack, camera_, {instant(cam_to, 0.0)}, now, out);
            Pose held = slide_a;
            held.rotation = slide_b.rotation;
            held.position = slide_b.position + rotate(slide_b.rotation, kFront * 2.0);
            Motion fall;
            fall.duration = t;
            fall.ease = MotionEase::In;
            fall.path = PathKind::Orbit;
            fall.from = held;
            fall.to = held;
            fall.to.opacity = 0.0;
            fall.aux = held.position + rotate(held.rotation, kUp * (-held.height * 0.5));
            fall.axis = rotate(held.rotation, kRight);
            fall.angle = kPi * 0.5;
            displaced_[a] = true;
            emit(static_cast<std::uint16_t>(a), layers_[a], {fall, instant(slide_a, t)}, now, out);
            return;
        }
        default: emit(proto::kCameraTrack, camera_, {instant(cam_to, 0.0)}, now, out); return;
    }
}

}  // namespace mds
