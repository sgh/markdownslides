#include "renderer.hpp"

#include "pause.hpp"

#include <algorithm>
#include <chrono>
#include <format>
#include <cmath>
#include <cstring>

namespace mdsv {

namespace {

// Column-major 4x4 matrix.
struct Mat4 {
    float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
};

Mat4 mul(const Mat4& a, const Mat4& b) {
    Mat4 r;
    for (int c = 0; c < 4; ++c) {
        for (int row = 0; row < 4; ++row) {
            float s = 0.0f;
            for (int k = 0; k < 4; ++k) {
                s += a.m[k * 4 + row] * b.m[c * 4 + k];
            }
            r.m[c * 4 + row] = s;
        }
    }
    return r;
}

Mat4 rotation_matrix(const mds::Quat& q) {
    const mds::Vec3 x = mds::rotate(q, {1, 0, 0});
    const mds::Vec3 y = mds::rotate(q, {0, 1, 0});
    const mds::Vec3 z = mds::rotate(q, {0, 0, 1});
    Mat4 r;
    r.m[0] = static_cast<float>(x.x);
    r.m[1] = static_cast<float>(x.y);
    r.m[2] = static_cast<float>(x.z);
    r.m[4] = static_cast<float>(y.x);
    r.m[5] = static_cast<float>(y.y);
    r.m[6] = static_cast<float>(y.z);
    r.m[8] = static_cast<float>(z.x);
    r.m[9] = static_cast<float>(z.y);
    r.m[10] = static_cast<float>(z.z);
    return r;
}

Mat4 model_matrix(const mds::Pose& p) {
    Mat4 r = rotation_matrix(p.rotation);
    for (int i = 0; i < 3; ++i) {
        r.m[i] *= static_cast<float>(p.width);
        r.m[4 + i] *= static_cast<float>(p.height);
    }
    r.m[12] = static_cast<float>(p.position.x);
    r.m[13] = static_cast<float>(p.position.y);
    r.m[14] = static_cast<float>(p.position.z);
    return r;
}

// True if any part of the unit quad transformed by `mvp` can be inside the view frustum.
// How far a quad's centre is from the middle of the view, in clip space (large if behind).
float distance_from_centre(const Mat4& mvp) {
    const float* m = mvp.m;
    const float w = m[15];
    if (w <= 0.0f) {
        return 1e30f;
    }
    return std::hypot(m[12] / w, m[13] / w);
}

// The colour a slide's background reads as: its backdrop's base colour, or its clear colour.
void background_colour(const mds::proto::BackdropSpec& backdrop, std::uint32_t clear, float out[3]) {
    if (backdrop.effect != 0) {
        for (int i = 0; i < 3; ++i) {
            out[i] = static_cast<float>(backdrop.rgb[0][i]) / 255.0f;
        }
        return;
    }
    for (int i = 0; i < 3; ++i) {
        out[i] = static_cast<float>((clear >> (8 * i)) & 0xFFu) / 255.0f;
    }
}

// How large a layer's quad looks on screen, relative to the layer's own size (1: a layer pixel per
// screen pixel; larger when it is enlarged). 1 if part of it is behind the camera.
float screen_scale(const Mat4& mvp, int fb_w, int fb_h, float layer_w, float layer_h) {
    const float corners[4][2] = {{-0.5f, -0.5f}, {0.5f, -0.5f}, {-0.5f, 0.5f}, {0.5f, 0.5f}};
    float sx[4];
    float sy[4];
    for (int i = 0; i < 4; ++i) {
        const float* m = mvp.m;
        const float x = m[0] * corners[i][0] + m[4] * corners[i][1] + m[12];
        const float y = m[1] * corners[i][0] + m[5] * corners[i][1] + m[13];
        const float w = m[3] * corners[i][0] + m[7] * corners[i][1] + m[15];
        if (w <= 1e-4f) {
            return 1.0f;
        }
        sx[i] = (x / w) * 0.5f * static_cast<float>(fb_w);
        sy[i] = (y / w) * 0.5f * static_cast<float>(fb_h);
    }
    const float top = std::hypot(sx[1] - sx[0], sy[1] - sy[0]);
    const float bottom = std::hypot(sx[3] - sx[2], sy[3] - sy[2]);
    const float left = std::hypot(sx[2] - sx[0], sy[2] - sy[0]);
    const float right = std::hypot(sx[3] - sx[1], sy[3] - sy[1]);
    return std::max(std::max(top, bottom) / std::max(1.0f, layer_w), std::max(left, right) / std::max(1.0f, layer_h));
}

// The scale to draw a layer at, for one that looks `needed` times its size: 1, 1/2, 1/4 or 1/8,
// the smallest that still has a pixel for every screen pixel (with some room).
float render_scale_for(float needed) {
    float s = 1.0f;
    while (s > 0.125f && needed * 1.15f <= s * 0.5f) {
        s *= 0.5f;
    }
    return s;
}

// The quad's corners in normalised device coordinates and their depths (clip w), in the order
// (-,-), (+,-), (+,+), (-,+). False if a corner is behind the camera.
bool quad_corners(const Mat4& mvp, float nx[4], float ny[4], float depth[4]) {
    const float corners[4][2] = {{-0.5f, -0.5f}, {0.5f, -0.5f}, {0.5f, 0.5f}, {-0.5f, 0.5f}};
    for (int i = 0; i < 4; ++i) {
        const float* m = mvp.m;
        const float x = m[0] * corners[i][0] + m[4] * corners[i][1] + m[12];
        const float y = m[1] * corners[i][0] + m[5] * corners[i][1] + m[13];
        const float w = m[3] * corners[i][0] + m[7] * corners[i][1] + m[15];
        if (w <= 1e-4f) {
            return false;
        }
        nx[i] = x / w;
        ny[i] = y / w;
        depth[i] = w;
    }
    return true;
}

// True if the (convex) quad covers the whole window.
bool covers_window(const float nx[4], const float ny[4]) {
    const float wx[4] = {-1.0f, 1.0f, 1.0f, -1.0f};
    const float wy[4] = {-1.0f, -1.0f, 1.0f, 1.0f};
    for (int c = 0; c < 4; ++c) {
        int pos = 0;
        int neg = 0;
        for (int i = 0; i < 4; ++i) {
            const int j = (i + 1) % 4;
            const float cross = (nx[j] - nx[i]) * (wy[c] - ny[i]) - (ny[j] - ny[i]) * (wx[c] - nx[i]);
            // A window corner on the quad's edge (a slide that fills the window exactly) counts as
            // inside: the tolerance absorbs rounding.
            pos += cross > 1e-4f ? 1 : 0;
            neg += cross < -1e-4f ? 1 : 0;
        }
        if (pos != 0 && neg != 0) {
            return false;  // this window corner is outside the quad
        }
    }
    return true;
}

bool quad_on_screen(const Mat4& mvp) {
    const float corners[4][2] = {{-0.5f, -0.5f}, {0.5f, -0.5f}, {-0.5f, 0.5f}, {0.5f, 0.5f}};
    int out[6] = {0, 0, 0, 0, 0, 0};  // corners beyond each clip plane
    for (const auto& c : corners) {
        const float* m = mvp.m;
        const float x = m[0] * c[0] + m[4] * c[1] + m[12];
        const float y = m[1] * c[0] + m[5] * c[1] + m[13];
        const float z = m[2] * c[0] + m[6] * c[1] + m[14];
        const float w = m[3] * c[0] + m[7] * c[1] + m[15];
        out[0] += x < -w ? 1 : 0;
        out[1] += x > w ? 1 : 0;
        out[2] += y < -w ? 1 : 0;
        out[3] += y > w ? 1 : 0;
        out[4] += z < -w ? 1 : 0;
        out[5] += z > w ? 1 : 0;
    }
    for (int n : out) {
        if (n == 4) {
            return false;
        }
    }
    return true;
}

// Inverse of the camera's rigid transform. Computed in double precision relative to the camera, so
// large world coordinates do not cost precision near the slide being viewed.
Mat4 view_matrix(const mds::Pose& cam) {
    const mds::Quat inv = mds::conjugate(cam.rotation);
    Mat4 r = rotation_matrix(inv);
    const mds::Vec3 t = mds::rotate(inv, cam.position * -1.0);
    r.m[12] = static_cast<float>(t.x);
    r.m[13] = static_cast<float>(t.y);
    r.m[14] = static_cast<float>(t.z);
    return r;
}

Mat4 perspective(double fovy, double aspect, double znear, double zfar, double shift_x, double shift_y) {
    const double f = 1.0 / std::tan(fovy * 0.5);
    Mat4 r;
    r.m[0] = static_cast<float>(f / aspect);
    r.m[5] = static_cast<float>(f);
    r.m[10] = static_cast<float>((zfar + znear) / (znear - zfar));
    r.m[11] = -1.0f;
    r.m[14] = static_cast<float>(2.0 * zfar * znear / (znear - zfar));
    r.m[15] = 0.0f;
    // Sub-pixel shift in NDC (applied after the projection, scaled by w).
    r.m[8] = static_cast<float>(-shift_x);
    r.m[9] = static_cast<float>(-shift_y);
    return r;
}

}  // namespace

Renderer::~Renderer() {
    release();
}

void Renderer::attach(GpuDevice& gpu) {
    gpu_ = &gpu;
    atlas_.attach(gpu);
}

void Renderer::release() {
    if (gpu_ == nullptr) {
        return;  // never attached, or already released
    }
    clear_layers();
    atlas_.release();
    gpu_ = nullptr;
}

void Renderer::destroy_layer(Layer& layer) {
    const TextureId textures[] = {layer.color_tex, layer.content_tex, layer.snap_tex, layer.spare_tex,
                                  layer.chrome_tex, layer.glow_tex, layer.section_glow_tex,
                                  layer.snow_mask_tex};
    for (TextureId t : textures) {
        if (t != 0) {
            gpu_->destroy_texture(t);
        }
    }
    layer.spare_tex = 0;
    layer.snap_tex = 0;
    layer.snap_w = 0;
    layer.snap_h = 0;
    layer.fade_start = -1.0;
    layer.content_tex = 0;
    layer.chrome_tex = 0;
    layer.glow_tex = 0;
    layer.section_glow_tex = 0;
    layer.snow_mask_tex = 0;
    layer.snow_mask_set = false;
    layer.content_valid = false;
    layer.glow_valid = false;
    layer.color_tex = 0;
    layer.tex_w = 0;
    layer.tex_h = 0;
}

void Renderer::clear_layers() {
    for (auto& entry : layers_) {
        destroy_layer(entry.second);
    }
    layers_.clear();
    transitions_.clear();
    for (const auto& entry : bitmaps_) {
        gpu_->destroy_texture(entry.second.tex);
    }
    bitmaps_.clear();
}

void Renderer::begin_reload(const mds::proto::ReloadSpec& spec, double now) {
    for (auto it = layers_.begin(); it != layers_.end();) {
        if (it->first != mds::proto::kHudLayer && it->first >= spec.slides) {
            destroy_layer(it->second);
            transitions_.erase(it->first);
            it = layers_.erase(it);
            continue;
        }
        Layer& l = it->second;
        l.fade_pending = it->first != mds::proto::kHudLayer && l.color_tex != 0 && spec.fade > 0.0f;
        l.fade_ready = false;
        ++it;
    }
    for (auto it = transitions_.begin(); it != transitions_.end();) {
        it = it->second.spec.from >= spec.slides ? transitions_.erase(it) : std::next(it);
    }
    reload_fade_ = spec.fade;
    reload_until_ = now + 3.0;  // content that takes longer than this just appears
}

void Renderer::reset_glyphs() {
    atlas_.reset();
    invalidate_layers();
}

void Renderer::forget_bitmaps(const std::vector<std::uint32_t>& ids) {
    for (std::uint32_t id : ids) {
        const auto it = bitmaps_.find(id);
        if (it != bitmaps_.end()) {
            gpu_->destroy_texture(it->second.tex);
            bitmaps_.erase(it);
        }
    }
}

void Renderer::snapshot(Layer& layer) {
    const int w = layer.tex_w;
    const int h = layer.tex_h;
    if (layer.snap_tex == 0 || layer.snap_w != w || layer.snap_h != h) {
        if (layer.snap_tex != 0) {
            gpu_->destroy_texture(layer.snap_tex);
        }
        layer.snap_tex = gpu_->create_render_texture(w, h, Sampling::Linear);
        layer.snap_w = w;
        layer.snap_h = h;
    }
    // The old picture: the slide image with its footer on top, as the quad shader shows it.
    gpu_->copy_texture(layer.color_tex, layer.snap_tex, w, h);
    gpu_->set_target(layer.snap_tex, w, h);
    gpu_->blit(layer.chrome_tex, 0, 0, w, h);
}

// Content effects whose look changes over time (glass and shadow only follow the background).
// Fireworks and confetti: paused, they run on a while (kFireworksTail), launching nothing new.
constexpr std::uint16_t kFireworksBit = (1u << 9) | (1u << 11);
// Snow: falls and settles in the viewer (snow.cpp), drawn over the composed picture.
constexpr std::uint16_t kSnowBit = 1u << 12;
constexpr int kSnowEffect = 13;  // its properties' content effect number (effect_params.cpp)
constexpr std::uint8_t kShapeLine = 5;  // mds::ShapeKind::Line (server/scene.hpp)
constexpr std::uint16_t kMovingEffects = (1u << 0) | (1u << 2) | (1u << 3) | (1u << 4) | (1u << 5) | (1u << 7) |
                                         (1u << 9) | (1u << 10) | (1u << 11) | kSnowBit;

void Renderer::update_fx_moving(Layer& layer) {
    // An ::: effect section (or an inline {flame}) whose effects move, used by an op or by a
    // shape of a picture (a {flame} bar in a bar chart). The list and the pictures arrive
    // separately: worked out again when either does.
    const std::vector<mds::proto::FxGroup>& groups = layer.list.fx_groups;
    std::vector<bool> used(groups.size() + 1, false);
    for (const mds::proto::DrawOp& op : layer.list.ops) {
        if (op.fx_group <= groups.size()) {
            used[op.fx_group] = true;
        }
    }
    for (const mds::proto::GraphicItem& g : layer.graphics) {
        if (g.fx_group <= groups.size()) {
            used[g.fx_group] = true;
        }
        for (const mds::proto::ShapeInstance& s : g.shapes) {
            used[static_cast<std::size_t>(shape_group(g, s, layer))] = true;
        }
    }
    layer.fx_moving = false;
    for (std::size_t i = 0; i < groups.size(); ++i) {
        const mds::proto::FxGroup& g = groups[i];
        layer.fx_moving = layer.fx_moving || (used[i + 1] && (g.effects & kMovingEffects) != 0 && g.speed != 0.0f);
    }
}

void Renderer::set_draw(std::uint16_t id, mds::proto::DrawList list, double now) {
    Layer& layer = layers_[id];
    if (layer.fade_pending) {
        layer.fade_pending = false;
        layer.fade_ready = true;
    }
    layer.list = std::move(list);
    layer.has_list = true;
    layer.dirty = true;
    layer.anim_origin = now - static_cast<double>(layer.list.anim_time);
    layer.anim_end = 0.0;
    layer.anim_running = false;
    layer.pulsing = false;
    const bool had_crawl = layer.crawling;
    layer.crawling = false;
    layer.scrolling = false;
    layer.fx_clocks.resize(layer.list.fx_groups.size());
    update_fx_moving(layer);
    for (const mds::proto::DrawOp& op : layer.list.ops) {
        layer.crawling = layer.crawling || (op.crawl && layer.list.crawl_speed > 0.0f);
        layer.scrolling = layer.scrolling || op.marquee != 0;
        layer.pulsing = layer.pulsing || (op.pulse != 0 && layer.list.pulse_amount > 0.0f);
        if (op.animated) {
            const mds::proto::OpAnim& a = op.anim;
            layer.anim_running = true;
            layer.anim_end = std::max({layer.anim_end, static_cast<double>(a.delay + a.duration),
                                       static_cast<double>(a.noise_until),
                                       a.flash_w > 0.0f ? static_cast<double>(a.flash_at + 2.5f * a.flash_w) : 0.0});
        }
    }
    if (!layer.crawling || !had_crawl) {
        layer.crawl_origin = -1.0;  // a new crawl starts when the slide comes into view
    }
}

void Renderer::invalidate_layers() {
    for (auto& entry : layers_) {
        entry.second.dirty = true;
    }
}

void Renderer::start_transition(const mds::proto::TransitionSpec& spec, double now) {
    // Turned round half-way: it runs on from where it is, and the one it turns round is over.
    const double at = std::clamp(static_cast<double>(spec.at), 0.0, 1.0);
    transitions_.erase(spec.from);
    transitions_[spec.to] = Transition{spec, now - at * std::max(0.01f, spec.duration)};
}

void Renderer::ensure_spare(Layer& layer) {
    if (layer.spare_tex == 0) {
        layer.spare_tex = gpu_->create_render_texture(layer.tex_w, layer.tex_h, Sampling::Anisotropic);
    }
}

namespace {

// Which backgrounds share their clocks: the same kind, colours, speed and second speed.
std::string backdrop_clock_key(const mds::proto::BackdropSpec& spec) {
    std::string key;
    key.push_back(static_cast<char>(spec.effect));
    for (const auto& rgb : spec.rgb) {
        for (std::uint8_t c : rgb) {
            key.push_back(static_cast<char>(c));
        }
    }
    const float speeds[2] = {spec.params[mds::backdrop_slot(0)], spec.params[mds::backdrop_slot(4)]};
    key.append(reinterpret_cast<const char*>(speeds), sizeof(speeds));
    return key;
}

// The cycles of the effect clocks that repeat (see the compose shaders): ripple's wave
// (ripple.glsl: sin(... - u_ripple_t * 3.2)) and shine's sweep (shine.glsl: fract(u_shine_t * 0.22)).
constexpr double kRipplePeriod = 2.0 * 3.14159265358979 / 3.2;
constexpr double kShinePeriod = 1.0 / 0.22;

// Runs effect clocks on by `fx` (seconds times the effects' speed), each at the rate the
// effect properties `p` give it.
void advance_clock(EffectClock& c, double fx, const mds::EffectParams& p) {
    c.fx_t += fx;
    c.ripple_t += fx * p[mds::content_effect_slot(4, 2)];
    c.shine_t += fx / std::max(0.01f, p[mds::content_effect_slot(3, 2)]);
    c.glitch_t += fx * p[mds::content_effect_slot(5, 1)];
    c.fire_t += fx;
    c.fireworks_t += fx;
}

// How fast the clocks that repeat (ripple and shine) run, for pausing: in ripple_t and shine_t.
EffectClock cycle_rates(double speed, const mds::EffectParams& p) {
    EffectClock r;
    r.ripple_t = speed * p[mds::content_effect_slot(4, 2)];
    r.shine_t = speed / std::max(0.01f, p[mds::content_effect_slot(3, 2)]);
    r.fire_t = speed;
    return r;
}

// The clocks `since` seconds into a pause that found them at `from`, running at `rates`.
EffectClock paused_clocks(const EffectClock& from, const EffectClock& rates, double since, bool& moving) {
    EffectClock c;
    c.fx_t = mds::paused_clock(from.fx_t, since, 0.0, 0.0, moving);
    c.glitch_t = from.glitch_t;  // held: the glitch fades out instead (paused_params)
    // Flames do not run backwards: they burn on, slowing, as they die out (u_pause_fade).
    c.fire_t = mds::paused_glide(from.fire_t, since, rates.fire_t, moving);
    // Fireworks run on at their speed for a while, launching nothing new.
    const double tail = std::clamp(since, 0.0, mds::kFireworksTail);
    if (tail < mds::kFireworksTail && rates.fire_t != 0.0) {
        moving = true;
    }
    c.fireworks_t = from.fireworks_t + tail * rates.fire_t;
    c.quiet_from = from.fireworks_t;
    c.quiet_to = 1e30;
    c.ripple_t = mds::paused_clock(from.ripple_t, since, kRipplePeriod, rates.ripple_t, moving);
    c.shine_t = mds::paused_clock(from.shine_t, since, kShinePeriod, rates.shine_t, moving);
    return c;
}

// How long those clocks take to come to rest.
double clocks_pause_duration(const EffectClock& from, const EffectClock& rates) {
    return std::max(mds::pause_duration(from.ripple_t, kRipplePeriod, rates.ripple_t),
                    mds::pause_duration(from.shine_t, kShinePeriod, rates.shine_t));
}

}  // namespace

void Renderer::set_paused(bool paused, double time) {
    if (paused == paused_) {
        return;
    }
    if (paused) {
        glide_at_ = glide_clock(time);
        glide_rate_ = paused_before_ ? mds::resume_speed(time - resume_time_) : 1.0;
    } else {
        bool moving = false;
        glide_rest_ = mds::paused_glide(glide_at_, time - pause_time_, glide_rate_, moving);
        paused_before_ = true;
    }
    paused_ = paused;
    if (!paused) {
        // Every clock is at the start of a cycle, at 0 or where it stopped: run on from there.
        // (The shared background clocks start again from the slides' own.)
        resume_time_ = time;
        backdrop_clocks_.clear();
        for (auto& entry : layers_) {
            Layer& l = entry.second;
            l.pause_from.valid = false;
            // Fireworks launch again from here on.
            l.fx.quiet_to = l.fx.fireworks_t;
            for (EffectClock& c : l.fx_clocks) {
                c.quiet_to = c.fireworks_t;
            }
        }
        return;
    }
    pause_time_ = time;
    pause_horizon_ = std::max(mds::kPauseRewindTime, mds::kPauseGlideTime);
    for (auto& entry : layers_) {
        Layer& l = entry.second;
        take_pause_snapshot(l);
        const Layer::PauseFrom& f = l.pause_from;
        pause_horizon_ = std::max(pause_horizon_, clocks_pause_duration(f.fx, f.fx_rates));
        bool fireworks = l.shown_valid && (l.shown.effects & kFireworksBit) != 0;
        for (const mds::proto::FxGroup& g : l.list.fx_groups) {
            fireworks = fireworks || (g.effects & kFireworksBit) != 0;
        }
        if (fireworks) {
            pause_horizon_ = std::max(pause_horizon_, mds::kFireworksTail);
        }
        for (std::size_t i = 0; i < f.sections.size() && i < f.section_rates.size(); ++i) {
            pause_horizon_ = std::max(pause_horizon_, clocks_pause_duration(f.sections[i], f.section_rates[i]));
        }
    }
}

void Renderer::take_pause_snapshot(Layer& layer) const {
    Layer::PauseFrom& f = layer.pause_from;
    f.valid = true;
    f.bg_t = layer.bg_t;
    f.cloud_t = layer.cloud_t;
    f.fx = layer.fx;
    f.crawl_t = layer.crawl_origin >= 0.0 ? layer.crawl_t : 0.0;
    f.scene_t = layer.scene_t;
    f.scene_rate = scenes_moving(layer) ? layer.scene_speed * mds::resume_speed(last_draw_time_ - resume_time_) : 0.0;
    f.fx_rates = EffectClock{};
    f.bg_rate = 0.0;
    f.cloud_rate = 0.0;
    if (layer.shown_valid) {
        const mds::EffectParams& p = layer.shown.params;
        // As fast as they run now (still picking up speed, if a pause has only just ended).
        const double pickup = mds::resume_speed(last_draw_time_ - resume_time_);
        f.bg_rate = p[mds::backdrop_slot(0)] * pickup;
        f.cloud_rate = p[mds::backdrop_slot(4)] * pickup;
        f.fx_rates = cycle_rates(layer.shown.fx_speed, p);
    }
    f.sections = layer.fx_clocks;
    f.section_rates.assign(layer.fx_clocks.size(), EffectClock{});
    for (std::size_t i = 0; i < layer.fx_clocks.size() && i < layer.list.fx_groups.size(); ++i) {
        const mds::proto::FxGroup& g = layer.list.fx_groups[i];
        f.section_rates[i] = cycle_rates(g.speed, g.params);
    }
}

void Renderer::settle_paused(Layer& layer) {
    if (!layer.pause_from.valid) {
        // A layer that came after the pause: it holds still where it is.
        take_pause_snapshot(layer);
        Layer::PauseFrom& f = layer.pause_from;
        f.bg_t = f.cloud_t = f.fx.fx_t = f.fx.glitch_t = f.crawl_t = 0.0;
        f.bg_rate = f.cloud_rate = f.scene_rate = 0.0;
        f.fx_rates = EffectClock{};
        f.section_rates.assign(f.section_rates.size(), EffectClock{});
        for (EffectClock& c : f.sections) {
            c.fx_t = 0.0;
            c.glitch_t = 0.0;
        }
    }
    const Layer::PauseFrom& f = layer.pause_from;
    const double since = std::max(0.0, last_draw_time_ - pause_time_);
    bool moving = false;
    layer.bg_t = mds::paused_glide(f.bg_t, since, f.bg_rate, moving);
    layer.cloud_t = mds::paused_glide(f.cloud_t, since, f.cloud_rate, moving);
    layer.scene_t = mds::paused_glide(f.scene_t, since, f.scene_rate, moving);
    layer.fx = paused_clocks(f.fx, f.fx_rates, since, moving);
    if (layer.crawl_origin >= 0.0) {
        layer.crawl_t = mds::paused_clock(f.crawl_t, since, 0.0, 0.0, moving);
    }
    for (std::size_t i = 0; i < layer.fx_clocks.size() && i < f.sections.size() && i < f.section_rates.size(); ++i) {
        layer.fx_clocks[i] = paused_clocks(f.sections[i], f.section_rates[i], since, moving);
    }
    // Pulse beats and marquees slow to a stop in draw_list (glide_clock), and ripple and glitch
    // fade out (paused_params): redraw until all have arrived.
    const bool fading = (since < mds::kPauseRewindTime + 0.05 && layer.shown_valid && layer.shown.effects != 0) ||
                        (layer.snow.ready() && !layer.snow.settled());  // snow in the air falls on
    if (moving || fading || (since < pause_horizon_ + 0.05 && (layer.pulsing || layer.scrolling))) {
        layer.dirty = true;
    }
}

float Renderer::pause_fade() const {
    if (!paused_ && !paused_before_) {
        return 1.0f;
    }
    const double since = last_draw_time_ - (paused_ ? pause_time_ : resume_time_);
    const double u = std::clamp(since / mds::kPauseRewindTime, 0.0, 1.0);
    const double eased = u * u * (3.0 - 2.0 * u);
    return static_cast<float>(paused_ ? 1.0 - eased : eased);
}

mds::EffectParams Renderer::paused_params(const mds::EffectParams& params) const {
    const float k = pause_fade();
    mds::EffectParams out = params;
    out[static_cast<std::size_t>(mds::content_effect_slot(4, 0))] *= k;  // ripple.amplitude
    out[static_cast<std::size_t>(mds::content_effect_slot(5, 0))] *= k;  // glitch.amount
    return out;
}

double Renderer::glide_clock(double time) const {
    if (paused_) {
        bool moving = false;
        return mds::paused_glide(glide_at_, time - pause_time_, glide_rate_, moving);
    }
    if (!paused_before_) {
        return time;
    }
    // Picking up speed evenly over kPauseGlideTime, then at full speed.
    const double x = std::max(0.0, time - resume_time_);
    const double d = mds::kPauseGlideTime;
    return glide_rest_ + (x < d ? x * x / (2.0 * d) : x - 0.5 * d);
}

bool Renderer::animated(const Layer& layer) const {
    if (paused_) {
        return false;  // settle_paused marks what still moves as dirty
    }
    constexpr std::uint16_t kMoving = kMovingEffects;
    // Speeds below zero run backwards: only 0 stands still.
    const bool backdrop = layer.backdrop.effect != 0 &&
                          (layer.backdrop.speed != 0.0f || layer.backdrop.params[mds::backdrop_slot(4)] != 0.0f);
    const bool fx = (layer.backdrop.effects & kMoving) != 0 && layer.backdrop.fx_speed != 0.0f;
    return backdrop || fx || layer.pulsing || layer.crawling || layer.scrolling || layer.fx_moving ||
           scenes_moving(layer);
}

bool Renderer::content_moving(const Layer& layer) const {
    return layer.anim_running || layer.pulsing || layer.crawling || layer.scrolling || scenes_moving(layer);
}

bool Renderer::section_area(const Layer& layer, std::size_t group, int w, int h, int area[4]) const {
    const mds::proto::DrawList& list = layer.list;
    if (group == 0 || group > list.fx_groups.size() || list.width <= 0.0f || list.height <= 0.0f) {
        return false;
    }
    const mds::proto::FxGroup& fg = list.fx_groups[group - 1];
    constexpr int kEverywhere = (1 << 9) | (1 << 11);  // fireworks, confetti: all over the sky
    if ((fg.effects & kEverywhere) != 0) {
        return false;
    }
    // What the section draws, in layer pixels.
    float x0 = 1e9f;
    float y0 = 1e9f;
    float x1 = -1e9f;
    float y1 = -1e9f;
    for (const mds::proto::DrawOp& op : list.ops) {
        if (op.fx_group != group) {
            continue;
        }
        if (op.crawl || op.marquee != 0 || op.animated || op.pulse != 0) {
            return false;  // it moves about: anywhere
        }
        const float top = op.kind == mds::proto::OpKind::Text ? op.y - op.size * 1.1f : op.y;
        const float bottom = op.kind == mds::proto::OpKind::Text ? op.y + op.size * 0.4f : op.y + op.h;
        x0 = std::min(x0, op.x);
        x1 = std::max(x1, op.x + op.w);
        y0 = std::min(y0, top);
        y1 = std::max(y1, bottom);
    }
    for (const mds::proto::GraphicItem& item : layer.graphics) {
        bool used = item.fx_group == group;
        for (const mds::proto::ShapeInstance& s : item.shapes) {
            used = used || s.fx_group == group;
        }
        if (used) {
            x0 = std::min(x0, item.x);
            x1 = std::max(x1, item.x + item.w);
            y0 = std::min(y0, item.y);
            y1 = std::max(y1, item.y + item.h);
        }
    }
    if (x1 < x0 || y1 < y0) {
        return false;
    }
    // How far its effects reach beyond it: the glow's widest blur, shadows, distortions, and
    // flames rising above it.
    const float H = list.height;
    const mds::EffectParams& p = fg.params;
    float side = 0.06f * H;
    if ((fg.effects & 1) != 0) {
        side = std::max(side, 0.12f * H * std::max(1.0f, p[5]));
    }
    float up = side;
    if ((fg.effects & (1 << 10)) != 0) {
        up = std::max(up, 0.16f * H * std::max(1.0f, p[44]) + side);
        side = std::max(side, 0.05f * H);
    }
    x0 -= side;
    x1 += side;
    y0 -= up;
    y1 += side;
    // To target pixels, from the bottom-left corner.
    const float kx = static_cast<float>(w) / list.width;
    const float ky = static_cast<float>(h) / list.height;
    const int ax = std::clamp(static_cast<int>(std::floor(x0 * kx)), 0, w);
    const int bx = std::clamp(static_cast<int>(std::ceil(x1 * kx)), 0, w);
    const int ay = std::clamp(static_cast<int>(std::floor((list.height - y1) * ky)), 0, h);
    const int by = std::clamp(static_cast<int>(std::ceil((list.height - y0) * ky)), 0, h);
    if (bx <= ax || by <= ay) {
        return false;
    }
    area[0] = ax;
    area[1] = ay;
    area[2] = bx - ax;
    area[3] = by - ay;
    return true;
}

void Renderer::advance_effects(Layer& layer, double dt) {
    // The crawl's clock runs at crawl.speed, which glides to a new value like the others.
    const float crawl_goal = layer.backdrop_set ? layer.backdrop.params[mds::kCrawlSlot] : 1.0f;
    layer.crawl_rate += (crawl_goal - layer.crawl_rate) * static_cast<float>(1.0 - std::exp(-dt / 0.08));
    if (std::abs(crawl_goal - layer.crawl_rate) <= 1e-4f) {
        layer.crawl_rate = crawl_goal;
    }
    if (paused_) {
        settle_paused(layer);
    } else {
        if (layer.crawl_origin >= 0.0) {
            layer.crawl_t += dt * layer.crawl_rate;
        }
        // After a pause the scenes get up to speed again from where they stopped.
        layer.scene_t += dt * layer.scene_speed * mds::resume_speed(last_draw_time_ - resume_time_);
    }
    // ::: effect sections: their own clocks, at their own speeds and properties.
    for (std::size_t i = 0; !paused_ && i < layer.fx_clocks.size() && i < layer.list.fx_groups.size(); ++i) {
        const mds::proto::FxGroup& g = layer.list.fx_groups[i];
        advance_clock(layer.fx_clocks[i], dt * g.speed, g.params);
    }
    const mds::proto::BackdropSpec& target = layer.backdrop;
    mds::proto::BackdropSpec& s = layer.shown;
    if (target.effect == 0 && target.effects == 0) {
        layer.shown_valid = false;
        layer.easing = false;
        return;
    }
    // A different background or set of effects (a new slide, a reloaded deck) starts from its
    // own values; only property changes glide.
    if (!layer.shown_valid || s.effect != target.effect || s.effects != target.effects) {
        s = target;
        layer.shown_valid = true;
        layer.easing = false;
    } else {
        const mds::EffectParams goal = target.params;
        const float goal_intensity = target.fx_intensity;
        const float goal_speed = target.fx_speed;
        const mds::EffectParams from = s.params;
        const float from_intensity = s.fx_intensity;
        const float from_speed = s.fx_speed;
        s = target;  // colours and flags are taken as they are
        s.params = from;
        s.fx_intensity = from_intensity;
        s.fx_speed = from_speed;
        // About 95 % of the way in a quarter of a second, whatever the frame rate.
        const float k = static_cast<float>(1.0 - std::exp(-dt / 0.08));
        bool moving = false;
        for (std::size_t i = 0; i < s.params.size(); ++i) {
            float& v = s.params[i];
            v += (goal[i] - v) * k;
            if (std::abs(goal[i] - v) <= 1e-4f * (1.0f + std::abs(goal[i]))) {
                v = goal[i];
            } else {
                moving = true;
            }
        }
        float* scalars[2] = {&s.fx_intensity, &s.fx_speed};
        const float goals[2] = {goal_intensity, goal_speed};
        for (int i = 0; i < 2; ++i) {
            *scalars[i] += (goals[i] - *scalars[i]) * k;
            if (std::abs(goals[i] - *scalars[i]) <= 1e-4f * (1.0f + std::abs(goals[i]))) {
                *scalars[i] = goals[i];
            } else {
                moving = true;
            }
        }
        layer.easing = moving;
    }
    if (layer.easing) {
        layer.dirty = true;
    }
    if (paused_) {
        return;  // the clocks were set by settle_paused
    }
    const mds::EffectParams& p = s.params;
    // After a pause the background gets up to speed again from where it stopped. The clocks are
    // shared with the other slides that have this background: the first of them this frame
    // advances them (or, new, starts them from its own).
    const double pickup = mds::resume_speed(last_draw_time_ - resume_time_);
    if (target.effect != 0) {
        const auto found = backdrop_clocks_.find(backdrop_clock_key(target));
        BackdropClock* clock = nullptr;
        if (found != backdrop_clocks_.end()) {
            clock = &found->second;
        } else {
            clock = &backdrop_clocks_[backdrop_clock_key(target)];
            clock->bg_t = layer.bg_t;
            clock->cloud_t = layer.cloud_t;
            clock->frame = frame_ - 1;
        }
        if (clock->frame != frame_) {
            clock->frame = frame_;
            clock->bg_t += dt * p[mds::backdrop_slot(0)] * pickup;
            clock->cloud_t += dt * p[mds::backdrop_slot(4)] * pickup;
        }
        layer.bg_t = clock->bg_t;
        layer.cloud_t = clock->cloud_t;
    }
    advance_clock(layer.fx, dt * s.fx_speed, p);
}

bool Renderer::needs_animation(double time) const {
    if (paused_ && time - pause_time_ < pause_horizon_ + 0.1) {
        return true;  // clocks on their way back to their start
    }
    for (const auto& entry : layers_) {
        // Pending images of off-screen slides are rendered one per frame: keep frames coming.
        if (animated(entry.second) || entry.second.anim_running || entry.second.easing ||
            (entry.second.dirty && entry.second.has_list) ||
            (entry.second.fade_start >= 0.0 && time < entry.second.fade_start + reload_fade_ + 0.05)) {
            return true;
        }
    }
    for (const auto& entry : transitions_) {
        if (time < entry.second.start + entry.second.spec.duration) {
            return true;
        }
    }
    return false;
}

void Renderer::ensure_targets(Layer& layer, int w, int h, bool mipmaps) {
    if (layer.color_tex != 0 && layer.tex_w == w && layer.tex_h == h) {
        return;
    }
    destroy_layer(layer);
    layer.content_tex = gpu_->create_render_texture(w, h, mipmaps ? Sampling::Mipmapped : Sampling::Linear);
    layer.color_tex = gpu_->create_render_texture(w, h, mipmaps ? Sampling::Anisotropic : Sampling::Linear);
    layer.chrome_tex = gpu_->create_render_texture(w, h, Sampling::Linear);
    if (!mipmaps) {
        gpu_->set_target(layer.chrome_tex, w, h);  // the overlay has no chrome: nothing on top
        gpu_->clear(0.0f, 0.0f, 0.0f, 0.0f);
    }
    layer.tex_w = w;
    layer.tex_h = h;
}

namespace {

void push_vertex(std::vector<float>& v, float x, float y, float lx, float ly, const float color[4], const float color2[4],
                 const float rect[4], float kind, float w = 1.0f) {
    const float head[4] = {x, y, lx, ly};
    v.insert(v.end(), head, head + 4);
    v.insert(v.end(), color, color + 4);
    v.insert(v.end(), color2, color2 + 4);
    v.insert(v.end(), rect, rect + 4);
    v.push_back(kind);
    v.push_back(w);
}

// A quad on the crawl plane: corners p (screen x, y) with depths w, in the order top-left,
// top-right, bottom-left, bottom-right; local coordinates (lx0, ly0) - (lx1, ly1); colours for its
// top edge (ct, ct2) and its bottom edge (cb, cb2), so it can fade along its length.
void push_trapezoid(std::vector<float>& v, const float p[8], const float w[4], float lx0, float ly0, float lx1,
                    float ly1, const float ct[4], const float ct2[4], const float cb[4], const float cb2[4],
                    const float rect[4], float kind) {
    push_vertex(v, p[0], p[1], lx0, ly0, ct, ct2, rect, kind, w[0]);
    push_vertex(v, p[2], p[3], lx1, ly0, ct, ct2, rect, kind, w[1]);
    push_vertex(v, p[4], p[5], lx0, ly1, cb, cb2, rect, kind, w[2]);
    push_vertex(v, p[2], p[3], lx1, ly0, ct, ct2, rect, kind, w[1]);
    push_vertex(v, p[6], p[7], lx1, ly1, cb, cb2, rect, kind, w[3]);
    push_vertex(v, p[4], p[5], lx0, ly1, cb, cb2, rect, kind, w[2]);
}

// Two triangles covering x0..x1, y0..y1; `l*` are the matching local coordinates.
void push_quad(std::vector<float>& v, float x0, float y0, float x1, float y1, float lx0, float ly0, float lx1, float ly1,
               const float color[4], const float color2[4], const float rect[4], float kind) {
    push_vertex(v, x0, y0, lx0, ly0, color, color2, rect, kind);
    push_vertex(v, x1, y0, lx1, ly0, color, color2, rect, kind);
    push_vertex(v, x0, y1, lx0, ly1, color, color2, rect, kind);
    push_vertex(v, x1, y0, lx1, ly0, color, color2, rect, kind);
    push_vertex(v, x1, y1, lx1, ly1, color, color2, rect, kind);
    push_vertex(v, x0, y1, lx0, ly1, color, color2, rect, kind);
}

void unpack(std::uint32_t c, float out[4]) {
    out[0] = static_cast<float>(c & 0xFFu) / 255.0f;
    out[1] = static_cast<float>((c >> 8) & 0xFFu) / 255.0f;
    out[2] = static_cast<float>((c >> 16) & 0xFFu) / 255.0f;
    out[3] = static_cast<float>(c >> 24) / 255.0f;
}

// One op's content animation at a moment of its timeline (see mds::proto::OpAnim).
struct OpState {
    float dx = 0.0f;
    float dy = 0.0f;
    float alpha = 1.0f;
    float flash = 0.0f;  // whitening, 0..1
    bool noise = false;  // show a random glyph instead
    float grow = 1.0f;   // eased progress, for rects that grow (OpAnim::w_from)
    float scale = 1.0f;  // pulse: scale around (cx, cy)
    float cx = 0.0f;
    float cy = 0.0f;
};

// A point of an op, after its pulse scaling.
float pulse_x(const OpState& st, float x) {
    return st.cx + (x - st.cx) * st.scale;
}

float pulse_y(const OpState& st, float y) {
    return st.cy + (y - st.cy) * st.scale;
}

float ease_value(mds::proto::Ease ease, float e) {
    if (ease == mds::proto::Ease::Out) {
        const float k = 1.0f - e;
        return 1.0f - k * k * k;
    }
    if (ease == mds::proto::Ease::Bounce) {
        if (e < 1.0f / 2.75f) {
            return 7.5625f * e * e;
        }
        if (e < 2.0f / 2.75f) {
            e -= 1.5f / 2.75f;
            return 7.5625f * e * e + 0.75f;
        }
        if (e < 2.5f / 2.75f) {
            e -= 2.25f / 2.75f;
            return 7.5625f * e * e + 0.9375f;
        }
        e -= 2.625f / 2.75f;
        return 7.5625f * e * e + 0.984375f;
    }
    if (ease == mds::proto::Ease::InOut) {
        return e < 0.5f ? 4.0f * e * e * e : 1.0f - 4.0f * (1.0f - e) * (1.0f - e) * (1.0f - e);
    }
    return e;
}

void op_state(const mds::proto::OpAnim& a, double t, OpState& st) {
    const float tf = static_cast<float>(t);
    float e = 0.0f;
    if (a.duration > 0.0f) {
        e = std::clamp((tf - a.delay) / a.duration, 0.0f, 1.0f);
    } else {
        e = tf >= a.delay ? 1.0f : 0.0f;
    }
    const float move = 1.0f - ease_value(a.ease, e);
    st.grow = ease_value(a.ease, e);
    st.dx = move * a.dx;
    st.dy = move * a.dy;
    st.alpha = a.alpha_from + (a.alpha_to - a.alpha_from) * std::clamp(e * a.alpha_rate, 0.0f, 1.0f);
    st.scale = a.scale_from + (1.0f - a.scale_from) * st.grow;  // about the op's origin (see draw)
    if (a.flash_w > 0.0f) {
        const float z = (tf - a.flash_at) / a.flash_w;
        st.flash = 0.85f * std::exp(-z * z);
    }
    // Only scramble has noise (noise_until > 0). The clock is negative while a transition still
    // runs, so without that check every animated slide would show noise during its transition.
    st.noise = a.noise_until > 0.0f && tf < a.noise_until;
}

std::uint32_t scale_alpha(std::uint32_t rgba, float k) {
    const float a = static_cast<float>(rgba >> 24) * std::clamp(k, 0.0f, 1.0f);
    return (rgba & 0x00FFFFFFu) | (static_cast<std::uint32_t>(std::lround(a)) << 24);
}

std::uint32_t whiten(std::uint32_t rgba, float k) {
    std::uint32_t out = rgba & 0xFF000000u;
    for (int s = 0; s < 24; s += 8) {
        const float v = static_cast<float>((rgba >> s) & 0xFFu);
        out |= static_cast<std::uint32_t>(std::lround(v + (255.0f - v) * std::clamp(k, 0.0f, 1.0f))) << s;
    }
    return out;
}

std::uint32_t noise_hash(std::uint32_t a, std::uint32_t b) {
    std::uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    return h;
}

// `margin`: room for anti-aliasing around it, in layer pixels (a pixel and a half of the target).
void push_rect(std::vector<float>& v, float x, float y, float w, float h, float radius, std::uint32_t fill,
               std::uint32_t stroke, float stroke_w, float margin) {
    if (w <= 0.0f || h <= 0.0f) {
        return;
    }
    float c1[4];
    float c2[4];
    unpack(fill, c1);
    unpack(stroke, c2);
    const float hw = w * 0.5f;
    const float hh = h * 0.5f;
    const float rect[4] = {hw, hh, std::min(radius, std::min(hw, hh)), (stroke >> 24) != 0 ? stroke_w : 0.0f};
    const float m = margin;
    push_quad(v, x - m, y - m, x + w + m, y + h + m, -hw - m, -hh - m, hw + m, hh + m, c1, c2, rect, 0.0f);
}

}  // namespace

namespace {

// The crawl's plane. The slide lays the crawl out flat, like any other content, in a column whose
// top is at `top`; the column rises along a plane that leans back from the bottom edge of the
// slide. A point of the column at layer height y has risen d = risen - (y - top) past the bottom
// edge; there its depth is z = 1 + k d (z < 1: still below the edge), and it shows at
// x' = cx + (x - cx) / z, y' = horizon + (height - horizon) / z.
}  // namespace
// Where the crawl's plane meets the horizon: a fraction of the slide's height from the top.
constexpr float kCrawlHorizon = 0.08f;
namespace {

struct CrawlPlane {
    float cx = 0.0f;
    float height = 0.0f;
    float top = 0.0f;
    float risen = 0.0f;
    float k = 0.0f;
    float far = 0.12f;  // scale (1 / z) at which it has faded out
    float horizon = 0.0f;
    float alpha = 1.0f;
    float res = 1.0f;  // target pixels per layer pixel
};

constexpr float kCrawlNear = 0.5f;  // shapes reaching further below the edge are cut off here

float plane_z(const CrawlPlane& c, float y) {
    return 1.0f + c.k * (c.risen - (y - c.top));
}

float plane_fade(const CrawlPlane& c, float z) {
    return std::clamp((1.0f / z - c.far) / (2.0f * c.far), 0.0f, 1.0f);
}

// Pushes the flat column's box x0..x1, y0..y1 (local coordinates lx0..lx1, ly0..ly1) onto the
// plane: a trapezoid, cut off below the edge and faded with distance corner by corner.
void push_on_plane(std::vector<float>& v, const CrawlPlane& c, float x0, float y0, float x1, float y1, float lx0,
                   float ly0, float lx1, float ly1, std::uint32_t c1, std::uint32_t c2, const float rect[4],
                   float kind) {
    float zt = plane_z(c, y0);
    float zb = plane_z(c, y1);
    if (zt < 1.0f || zb * c.far > 1.0f || y1 <= y0) {
        return;  // all of it still below the edge, or gone into the distance
    }
    if (zb < kCrawlNear) {
        // The part below the near cut: off screen anyway, and past z = 0 it would fold over.
        const float y_cut = c.top + c.risen - (kCrawlNear - 1.0f) / c.k;
        ly1 = ly0 + (ly1 - ly0) * (y_cut - y0) / (y1 - y0);
        zb = kCrawlNear;
    }
    zt = std::max(zt, kCrawlNear);
    const float span = c.height - c.horizon;
    const float p[8] = {c.cx + (x0 - c.cx) / zt, c.horizon + span / zt, c.cx + (x1 - c.cx) / zt, c.horizon + span / zt,
                        c.cx + (x0 - c.cx) / zb, c.horizon + span / zb, c.cx + (x1 - c.cx) / zb, c.horizon + span / zb};
    const float w[4] = {zt, zt, zb, zb};
    float ct[4];
    float ct2[4];
    float cb[4];
    float cb2[4];
    unpack(scale_alpha(c1, c.alpha * plane_fade(c, zt)), ct);
    unpack(scale_alpha(c2, c.alpha * plane_fade(c, zt)), ct2);
    unpack(scale_alpha(c1, c.alpha * plane_fade(c, zb)), cb);
    unpack(scale_alpha(c2, c.alpha * plane_fade(c, zb)), cb2);
    if (ct[3] <= 0.0f && cb[3] <= 0.0f && ct2[3] <= 0.0f && cb2[3] <= 0.0f) {
        return;
    }
    push_trapezoid(v, p, w, lx0, ly0, lx1, ly1, ct, ct2, cb, cb2, rect, kind);
}

// A rounded rect on the plane (see push_rect).
void push_rect_on_plane(std::vector<float>& v, const CrawlPlane& c, float x, float y, float w, float h, float radius,
                        std::uint32_t fill, std::uint32_t stroke, float stroke_w) {
    if (w <= 0.0f || h <= 0.0f) {
        return;
    }
    const float hw = w * 0.5f;
    const float hh = h * 0.5f;
    const float rect[4] = {hw, hh, std::min(radius, std::min(hw, hh)), (stroke >> 24) != 0 ? stroke_w : 0.0f};
    // Room for anti-aliasing: a screen pixel or so, which far away is several layer pixels.
    const float m = 1.5f / c.res * std::clamp(plane_z(c, y), 1.0f, 1.0f / c.far);
    push_on_plane(v, c, x - m, y - m, x + w + m, y + h + m, -hw - m, -hh - m, hw + m, hh + m, fill, stroke, rect, 0.0f);
}

}  // namespace

namespace {

// A glyph's quad with its transparent border (TextAtlas::kQuadBorder), so its edges filter
// cleanly when it is scaled or placed between pixels: the corners in layer pixels around the pen
// position (x, y) at `f` layer pixels per atlas pixel, and the matching atlas coordinates.
struct GlyphQuad {
    float x0, y0, x1, y1;
    float u0, v0, u1, v1;
};

GlyphQuad glyph_quad(const TextAtlas::Glyph& g, float x, float y, float f) {
    const float bd = static_cast<float>(TextAtlas::kQuadBorder);
    const float inv = 1.0f / static_cast<float>(TextAtlas::kSize);
    GlyphQuad q;
    q.x0 = x + (g.left - bd) * f;
    q.y0 = y - (g.top + bd) * f;
    q.x1 = q.x0 + (static_cast<float>(g.w) + 2.0f * bd) * f;
    q.y1 = q.y0 + (static_cast<float>(g.h) + 2.0f * bd) * f;
    q.u0 = (static_cast<float>(g.x) - bd) * inv;
    q.v0 = (static_cast<float>(g.y) - bd) * inv;
    q.u1 = (static_cast<float>(g.x + g.w) + bd) * inv;
    q.v1 = (static_cast<float>(g.y + g.h) + bd) * inv;
    return q;
}

}  // namespace

bool Renderer::draw_crawl_op(std::vector<float>& v, const mds::proto::DrawOp& op, float alpha, float width,
                             float height, float top, float risen, float k, float far, float horizon) {
    // Every op of the crawl, laid out flat by the slide's layout like any other content, is
    // carried onto the plane corner by corner: text, its decorations, panels, pills, table rules.
    CrawlPlane c;
    c.cx = width * 0.5f;
    c.height = height;
    c.top = top;
    c.risen = risen;
    c.k = k;
    c.far = far;
    c.horizon = horizon;
    c.alpha = alpha;
    c.res = render_scale_;
    if (op.kind == mds::proto::OpKind::Rect) {
        push_rect_on_plane(v, c, op.x, op.y, op.w, op.h, op.radius, op.fill, op.stroke, op.stroke_w);
        return true;
    }
    const float z = plane_z(c, op.y);
    if (z < 1.0f - k * 2.0f * op.size || z * far > 1.0f) {
        return true;  // still below the bottom edge, or gone into the distance
    }
    const float rect[4] = {0, 0, 0, 0};
    // Glyphs come from the atlas at one of a few fixed sizes, each about 1.41 times the next: the
    // smallest one at least as large as the glyph on screen. A glyph keeps its image while it
    // shrinks through a step (only its corners move), so it does not wobble from frame to frame
    // the way re-rasterising at every pixel size made it.
    const float scale = 1.0f / std::max(z, kCrawlNear);
    const int level = scale >= 1.0f ? 0 : static_cast<int>(std::floor(-2.0f * std::log2(scale)));
    const int px = std::max(
        4, static_cast<int>(std::lround(op.size * render_scale_ * std::exp2(-0.5f * static_cast<float>(level)))));
    const float plane = op.size / static_cast<float>(px);  // layer pixels per atlas pixel
    for (std::size_t i = 0; i < op.text.size(); ++i) {
        TextAtlas::Glyph g;
        if (!atlas_.glyph(fonts_, op.font, op.text[i], px, g)) {
            return false;
        }
        if (g.w == 0) {
            continue;
        }
        const GlyphQuad q = glyph_quad(g, op.x + op.xs[i], op.y, plane);
        push_on_plane(v, c, q.x0, q.y0, q.x1, q.y1, q.u0, q.v0, q.u1, q.v1, op.color, 0, rect, g.color ? 2.0f : 1.0f);
    }
    const float th = std::max(1.0f, op.size * 0.06f);
    if ((op.deco & mds::proto::kDecoUnderline) != 0) {
        push_rect_on_plane(v, c, op.x, op.y + op.size * 0.12f, op.w, th, th * 0.5f, op.color, 0, 0.0f);
    }
    if ((op.deco & mds::proto::kDecoStrike) != 0) {
        push_rect_on_plane(v, c, op.x, op.y - op.size * 0.3f, op.w, th, th * 0.5f, op.color, 0, 0.0f);
    }
    return true;
}

bool Renderer::draw_list(const mds::proto::DrawList& list, std::size_t begin, std::size_t end, float width,
                         float height, double anim_t, double pulse_t, double crawl_t) {
    std::vector<float> v;
    end = std::min(end, list.ops.size());
    v.reserve((end > begin ? end - begin : 0) * 6 * kOpVertexFloats * 4);
    const float none[4] = {0, 0, 0, 0};
    const float margin = 1.5f / render_scale_;  // anti-aliasing room for rects, in layer pixels
    // Pulse groups: each swells around the centre of its bounds, all on one beat.
    std::vector<float> bounds;  // per group: min x, min y, max x, max y
    for (std::size_t k = begin; k < end; ++k) {
        const mds::proto::DrawOp& op = list.ops[k];
        if (op.pulse == 0) {
            continue;
        }
        const std::size_t g = 4 * (op.pulse - 1);
        if (bounds.size() < g + 4) {
            const std::size_t from = bounds.size();
            bounds.resize(g + 4);
            for (std::size_t i = from; i < bounds.size(); i += 4) {
                bounds[i] = bounds[i + 1] = 1e30f;
                bounds[i + 2] = bounds[i + 3] = -1e30f;
            }
        }
        const bool text = op.kind == mds::proto::OpKind::Text;
        const float top = text ? op.y - 0.85f * op.size : op.y;
        const float bottom = text ? op.y + 0.25f * op.size : op.y + op.h;
        bounds[g] = std::min(bounds[g], op.x);
        bounds[g + 1] = std::min(bounds[g + 1], top);
        bounds[g + 2] = std::max(bounds[g + 2], op.x + op.w);
        bounds[g + 3] = std::max(bounds[g + 3], bottom);
    }
    const double period = std::max(0.1, static_cast<double>(list.pulse_period));
    const float beat =
        static_cast<float>(0.5 - 0.5 * std::cos(2.0 * 3.14159265358979 * glide_clock(pulse_t) / period));
    const float grow = 0.06f * list.pulse_amount * beat;
    const float glow = std::min(0.6f, 0.22f * list.pulse_amount * beat);
    // The crawl: where its column starts and ends, and how far it has risen.
    float crawl_top = 1e30f;
    float crawl_bottom = -1e30f;
    for (std::size_t k = begin; k < end; ++k) {
        const mds::proto::DrawOp& op = list.ops[k];
        if (op.crawl) {
            crawl_top = std::min(crawl_top, op.kind == mds::proto::OpKind::Text ? op.y - op.size : op.y);
            crawl_bottom = std::max(crawl_bottom, op.kind == mds::proto::OpKind::Text ? op.y : op.y + op.h);
        }
    }
    const float crawl_k = 2.0f * std::sin(std::clamp(list.crawl_tilt, 10.0f, 80.0f) * 0.0174533f) / std::max(1.0f, height);
    const float crawl_far = 0.12f;  // scale at which the text has faded out
    const float crawl_horizon = kCrawlHorizon * height;
    float crawl_risen = static_cast<float>(std::max(0.0, crawl_t) * list.crawl_speed);
    if (list.crawl_loop && crawl_bottom > crawl_top) {
        const float total = crawl_bottom - crawl_top + (1.0f / crawl_far - 1.0f) / crawl_k + 0.1f * height;
        crawl_risen = std::fmod(crawl_risen, total);
    }
    for (std::size_t k = begin; k < end; ++k) {
        const mds::proto::DrawOp& src = list.ops[k];
        if (draw_group_ >= 0 && src.fx_group != draw_group_) {
            continue;  // another ::: effect section's (drawn in its own pass)
        }
        OpState st;
        if (src.animated) {
            op_state(src.anim, anim_t, st);
            if (st.alpha <= 0.0f) {
                continue;
            }
        }
        if (st.scale != 1.0f) {
            // Resizing (a morph): about its own origin, wherever it has moved to.
            st.cx = src.x + st.dx;
            st.cy = src.y + st.dy;
        }
        if (src.marquee != 0 && src.marquee <= list.marquees.size()) {
            // Marquees scroll left, a whole period at a time, on the viewer's clock.
            const mds::proto::Marquee& m = list.marquees[src.marquee - 1];
            st.dx -= static_cast<float>(
                std::fmod(glide_clock(pulse_t) * static_cast<double>(m.speed), static_cast<double>(m.period)));
        }
        if (src.pulse != 0 && 4 * src.pulse <= bounds.size()) {
            const std::size_t g = 4 * (src.pulse - 1);
            st.scale = 1.0f + grow;
            st.cx = 0.5f * (bounds[g] + bounds[g + 2]);
            st.cy = 0.5f * (bounds[g + 1] + bounds[g + 3]);
            st.flash = std::max(st.flash, glow);
        }
        const mds::proto::DrawOp& op = src;
        if (op.crawl) {
            if (!draw_crawl_op(v, op, st.alpha, width, height, crawl_top, crawl_risen, crawl_k, crawl_far,
                               crawl_horizon)) {
                return false;
            }
            continue;
        }
        if (op.kind == mds::proto::OpKind::Rect && snow_mask_) {
            continue;  // lines, rules, panels, bullets: snow does not settle on them
        }
        if (op.kind == mds::proto::OpKind::Rect) {
            std::uint32_t fill = scale_alpha(op.fill, st.alpha);
            std::uint32_t stroke = scale_alpha(op.stroke, st.alpha);
            if (op.pulse != 0) {
                fill = whiten(fill, st.flash * 0.4f);  // panels and bullets brighten less than text
                stroke = whiten(stroke, st.flash);
            }
            const float x = pulse_x(st, op.x + st.dx);
            const float y = pulse_y(st, op.y + st.dy);
            float w = op.w;
            if (op.animated && op.anim.w_from >= 0.0f) {
                w = op.anim.w_from + (op.w - op.anim.w_from) * st.grow;  // grows from its left edge
            }
            float h = op.h;
            if (op.animated && op.anim.h_from >= 0.0f) {
                h = op.anim.h_from + (op.h - op.anim.h_from) * st.grow;  // and from its top edge
            }
            push_rect(v, x, y, w * st.scale, h * st.scale, op.radius * st.scale, fill, stroke,
                      op.stroke_w * st.scale, margin);
            continue;
        }
        std::uint32_t packed = scale_alpha(op.color, st.alpha);
        if (st.flash > 0.0f) {
            packed = whiten(packed, st.flash);
        }
        if (st.noise) {
            packed = scale_alpha(whiten(packed, 0.25f), 0.75f);
        }
        float color[4];
        unpack(packed, color);
        if (color[3] <= 0.0f) {
            continue;
        }
        // Rasterised for the target's pixels (a slide drawn at a reduced scale gets smaller glyphs,
        // not shrunken ones); `f` is layer pixels per atlas pixel.
        // One atlas pixel is one target pixel, so still glyphs land on whole pixels exactly (drawn
        // at op.size / px instead, they were up to a few percent off and smeared at their edges).
        const int px = std::max(1, static_cast<int>(std::lround(op.size * render_scale_)));
        const float f = 1.0f / render_scale_;
        // Moving glyphs are placed at sub-pixel positions so the motion is smooth; still ones snap
        // to whole pixels (of the target) to stay crisp.
        const bool moving = st.dx != 0.0f || st.dy != 0.0f || st.scale != 1.0f;
        for (std::size_t i = 0; i < op.text.size(); ++i) {
            TextAtlas::Glyph g;
            char32_t ch = op.text[i];
            if (st.noise) {
                static constexpr char32_t kNoise[] = U"ABCDEFGHJKLMNPQRSTUVWXYZ0123456789#$%&*+=?<>";
                const std::uint32_t h = noise_hash(static_cast<std::uint32_t>(k * 131u + i),
                                                   static_cast<std::uint32_t>(std::max(0.0, anim_t) * 18.0));
                ch = kNoise[h % (std::size(kNoise) - 1)];
            }
            if (!atlas_.glyph(fonts_, op.font, ch, px, g)) {
                return false;
            }
            if (g.w == 0) {
                continue;
            }
            const float bx = op.x + op.xs[i] + st.dx;
            const float by = op.y + st.dy;
            GlyphQuad q = glyph_quad(g, moving ? bx : std::round(bx * render_scale_) / render_scale_,
                                     moving ? by : std::round(by * render_scale_) / render_scale_, f);
            if (st.scale != 1.0f) {
                q.x0 = pulse_x(st, q.x0);
                q.y0 = pulse_y(st, q.y0);
                q.x1 = pulse_x(st, q.x1);
                q.y1 = pulse_y(st, q.y1);
            }
            push_quad(v, q.x0, q.y0, q.x1, q.y1, q.u0, q.v0, q.u1, q.v1, color, none, none, g.color ? 2.0f : 1.0f);
        }
        // Decorations: thin bars under or through the run.
        const float th = std::max(1.0f, op.size * 0.06f);
        if ((op.deco & mds::proto::kDecoUnderline) != 0 && !snow_mask_) {
            push_rect(v, pulse_x(st, op.x + st.dx), pulse_y(st, op.y + st.dy + op.size * 0.12f), op.w * st.scale,
                      th * st.scale, th * 0.5f * st.scale, packed, 0, 0.0f, margin);
        }
        if ((op.deco & mds::proto::kDecoStrike) != 0 && !snow_mask_) {
            push_rect(v, pulse_x(st, op.x + st.dx), pulse_y(st, op.y + st.dy - op.size * 0.3f), op.w * st.scale,
                      th * st.scale, th * 0.5f * st.scale, packed, 0, 0.0f, margin);
        }
    }
    OpsPass pass;
    pass.vertices = v.data();
    pass.vertex_count = v.size() / kOpVertexFloats;
    pass.atlas = atlas_.texture();
    pass.layer_w = width;
    pass.layer_h = height;
    pass.res = render_scale_;
    gpu_->draw_ops(pass);
    return true;
}

void Renderer::update_snow(Layer& layer, double time, std::size_t chrome, double crawl_t, bool content_changed) {
    const mds::proto::BackdropSpec& bd = layer.shown;
    const float lw = layer.list.width;
    const float lh = layer.list.height;
    if (!layer.shown_valid || (bd.effects & kSnowBit) == 0 || lw <= 0.0f || lh <= 0.0f) {
        if (layer.snow.ready()) {
            layer.snow.reset(0.0f, 0.0f, 0);
        }
        layer.snow_time = -1.0;
        layer.snow_mask_set = false;
        return;
    }
    if (!layer.snow.ready()) {
        layer.snow.reset(lw, lh, 0x9E3779B9u * snow_seed_++);
        layer.snow_mask_set = false;
    } else if (layer.snow.width() != lw || layer.snow.height() != lh) {
        layer.snow.resize(lw, lh);  // the window was resized: the snow stays
        layer.snow_mask_set = false;
    }
    // Where the snow settles: the content without lines and panels, drawn small (two texels a
    // cell) and read back. While the content moves, at most five times a second.
    layer.snow_mask_stale = layer.snow_mask_stale || content_changed;
    if (!layer.snow_mask_set || (layer.snow_mask_stale && time - layer.snow_mask_time >= 0.2)) {
        const float texel = layer.snow.cell() * 0.5f;
        const int mw = std::max(1, static_cast<int>(std::lround(lw / texel)));
        const int mh = std::max(1, static_cast<int>(std::lround(lh / texel)));
        if (layer.snow_mask_tex == 0 || layer.snow_mask_w != mw || layer.snow_mask_h != mh) {
            if (layer.snow_mask_tex != 0) {
                gpu_->destroy_texture(layer.snow_mask_tex);
            }
            layer.snow_mask_tex = gpu_->create_render_texture(mw, mh, Sampling::Linear);
            layer.snow_mask_w = mw;
            layer.snow_mask_h = mh;
        }
        const float saved_scale = render_scale_;
        const int saved_group = draw_group_;
        render_scale_ = static_cast<float>(mw) / lw;
        draw_group_ = -1;
        snow_mask_ = true;
        draw_content(layer, layer.snow_mask_tex, mw, mh, 0, chrome, time, crawl_t);
        draw_graphics(layer, lw, lh);
        snow_mask_ = false;
        draw_group_ = saved_group;
        render_scale_ = saved_scale;
        int rw = 0;
        int rh = 0;
        gpu_->read_texture(layer.snow_mask_tex, snow_pixels_, rw, rh);
        layer.snow.set_mask(snow_pixels_.data(), rw, rh);
        layer.snow_mask_time = time;
        layer.snow_mask_set = true;
        layer.snow_mask_stale = false;
    }
    const double dt = layer.snow_time < 0.0 ? 0.0 : std::clamp(time - layer.snow_time, 0.0, 0.1);
    layer.snow_time = time;
    const mds::EffectParams& p = bd.params;
    SnowSettings s;
    s.density = p[static_cast<std::size_t>(mds::content_effect_slot(kSnowEffect, 0))];
    s.wind = p[static_cast<std::size_t>(mds::content_effect_slot(kSnowEffect, 3))];
    s.falling_in = !paused_;
    const double speed = static_cast<double>(p[static_cast<std::size_t>(mds::content_effect_slot(kSnowEffect, 2))]) *
                         static_cast<double>(bd.fx_speed);
    layer.snow.advance(dt * std::max(0.0, speed), s);
}

void Renderer::draw_snow(const Layer& layer) {
    const std::vector<Flake>& flakes = layer.snow.flakes();
    if (flakes.empty()) {
        return;
    }
    const mds::proto::BackdropSpec& bd = layer.shown;
    const float size = bd.params[static_cast<std::size_t>(mds::content_effect_slot(kSnowEffect, 1))];
    const float intensity = std::clamp(bd.fx_intensity, 0.0f, 1.0f);
    const float margin = 1.5f / render_scale_;
    const float smallest = 0.7f / render_scale_;  // never thinner than most of a target pixel
    std::vector<float>& v = snow_vertices_;
    v.clear();
    // The distant flakes first, behind the near ones.
    for (int pass = 0; pass < 2; ++pass) {
        for (const Flake& f : flakes) {
            if (f.far != (pass == 0)) {
                continue;
            }
            const float a = f.alpha * std::clamp(f.fade, 0.0f, 1.0f) * intensity;
            if (a <= 0.004f) {
                continue;
            }
            const float r = std::max(smallest, f.r * size);
            // Straight colour, packed 0xAABBGGRR: white, the distant ones a little blue.
            const std::uint32_t rgb = f.far ? 0x00FFEEDDu : 0x00FFFFFFu;
            const std::uint32_t core = rgb | (static_cast<std::uint32_t>(std::lround(a * 255.0f)) << 24);
            if (f.landed) {
                // Settled: the size of its cell and a little more, wider than tall, so neighbours
                // run together into a crust; a soft edge around it.
                const float cell = layer.snow.cell();
                const float w = std::max(smallest, 1.75f * cell);
                const float h = std::max(smallest, 1.3f * cell);
                const std::uint32_t edge = rgb | (static_cast<std::uint32_t>(std::lround(a * 0.3f * 255.0f)) << 24);
                push_rect(v, f.x - 0.75f * w, f.y - 0.7f * h, 1.5f * w, 1.4f * h, 0.7f * h, edge, 0, 0.0f, margin);
                push_rect(v, f.x - 0.5f * w, f.y - 0.5f * h, w, h, 0.5f * h, core, 0, 0.0f, margin);
                continue;
            }
            const float halo = 1.9f * r;
            const std::uint32_t soft = rgb | (static_cast<std::uint32_t>(std::lround(a * 0.16f * 255.0f)) << 24);
            push_rect(v, f.x - halo, f.y - halo, 2.0f * halo, 2.0f * halo, halo, soft, 0, 0.0f, margin);
            push_rect(v, f.x - r, f.y - r, 2.0f * r, 2.0f * r, r, core, 0, 0.0f, margin);
        }
    }
    OpsPass pass;
    pass.vertices = v.data();
    pass.vertex_count = v.size() / kOpVertexFloats;
    pass.atlas = atlas_.texture();
    pass.layer_w = layer.list.width;
    pass.layer_h = layer.list.height;
    pass.res = render_scale_;
    gpu_->draw_ops(pass);
}

void Renderer::timed_render(std::uint16_t id, Layer& layer, double time, bool overlay) {
    if (!profiling_) {
        render_layer(layer, time, overlay);
        return;
    }
    gpu_->finish();
    const auto start = std::chrono::steady_clock::now();
    const std::size_t ops = layer.list.ops.size();
    render_layer(layer, time, overlay);
    gpu_->finish();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    profile_ += std::format("{}{}: {:.1f} ms ({} ops, x{:g})", profile_.empty() ? "" : ", ", id, ms, ops, layer.res);
}

void Renderer::draw_content(Layer& layer, TextureId target, int w, int h, std::size_t begin, std::size_t end,
                            double time, double crawl_t) {
    gpu_->set_target(target, w, h);
    for (int attempt = 0; attempt < 2; ++attempt) {
        gpu_->clear(0.0f, 0.0f, 0.0f, 0.0f);
        if (draw_list(layer.list, begin, end, layer.list.width, layer.list.height, time - layer.anim_origin, time,
                      crawl_t)) {
            return;
        }
        atlas_.reset();
        invalidate_layers();
    }
}

void Renderer::set_effects(ComposePass& pass, const EffectClock& clock, int effects, float intensity,
                           const mds::EffectParams& params) const {
    pass.fx_t = static_cast<float>(clock.fx_t);
    pass.ripple_t = static_cast<float>(clock.ripple_t);
    pass.shine_t = static_cast<float>(clock.shine_t);
    pass.glitch_t = static_cast<float>(clock.glitch_t);
    pass.fire_t = static_cast<float>(clock.fire_t);
    pass.pause_fade = pause_fade();
    pass.fireworks_t = static_cast<float>(clock.fireworks_t);
    pass.effects = effects;
    pass.fx_intensity = intensity;
    pass.params = paused_params(params);
    // Fireworks: the stretch of their clock with no launches (a pause), in their unused slots.
    pass.params[static_cast<std::size_t>(mds::content_effect_slot(10, 2))] = static_cast<float>(clock.quiet_from);
    pass.params[static_cast<std::size_t>(mds::content_effect_slot(10, 3))] = static_cast<float>(clock.quiet_to);
}

float Renderer::marquee_velocity(const Layer& layer, std::size_t chrome, int group) const {
    const mds::proto::DrawList& list = layer.list;
    std::uint8_t marquee = 0;
    for (std::size_t k = 0; k < chrome && k < list.ops.size(); ++k) {
        const mds::proto::DrawOp& op = list.ops[k];
        if (group >= 0 && op.fx_group != group) {
            continue;
        }
        if (op.marquee == 0 || (marquee != 0 && op.marquee != marquee)) {
            return 0.0f;  // not all one marquee
        }
        marquee = op.marquee;
    }
    if (marquee == 0 || marquee > list.marquees.size() || list.width <= 0.0f) {
        return 0.0f;
    }
    return list.marquees[marquee - 1u].speed / list.width;
}

void Renderer::render_layer(Layer& layer, double time, bool overlay) {
    // The layer's own size (what its ops are laid out in), and the target's: smaller when the
    // slide is drawn at a reduced scale because it looks small on screen.
    const float lw = layer.list.width;
    const float lh = layer.list.height;
    render_scale_ = overlay ? 1.0f : layer.res;
    const int w = static_cast<int>(std::lround(lw * render_scale_));
    const int h = static_cast<int>(std::lround(lh * render_scale_));
    if (!layer.has_list || w <= 0 || h <= 0 || w > 16384 || h > 16384) {
        render_scale_ = 1.0f;
        return;
    }
    ensure_targets(layer, w, h, !overlay);

    // 1. Content over transparency (the overlay layer is drawn straight into its final texture).
    // Kept from the last time while nothing in it moves: then only the background and effects
    // are composed again.
    const std::size_t n_ops = layer.list.ops.size();
    const std::size_t chrome = overlay ? n_ops : std::min<std::size_t>(layer.list.chrome_from, n_ops);
    const bool sections = !overlay && !layer.list.fx_groups.empty();
    const double crawl_t = layer.crawl_origin < 0.0 ? -1.0 : layer.crawl_t;
    // Sections draw their own content into the content texture in turn: nothing is kept then.
    const bool moving = content_moving(layer);
    const bool redraw = overlay || sections || layer.dirty || !layer.content_valid || moving || layer.content_was_moving;
    layer.content_was_moving = moving;
    if (redraw) {
        draw_group_ = sections ? 0 : -1;  // ::: effect sections are drawn in passes of their own below
        draw_content(layer, overlay ? layer.color_tex : layer.content_tex, w, h, 0, chrome, time, crawl_t);
        draw_graphics(layer, lw, lh);
        layer.glow_valid = false;
    }

    if (!overlay) {
        if (redraw) {
            gpu_->generate_mipmaps(layer.content_tex);
        }
        update_snow(layer, time, chrome, crawl_t, redraw);

        // 2. Background and effects.
        const mds::proto::BackdropSpec& bd = layer.shown;  // eased towards layer.backdrop
        ComposePass pass;
        pass.content = layer.content_tex;
        float clear[4];
        unpack(layer.list.clear, clear);
        std::copy_n(clear, 3, pass.clear);
        pass.backdrop = bd.effect;
        for (int i = 0; i < 3; ++i) {
            for (int c = 0; c < 3; ++c) {
                pass.colors[i][c] = bd.rgb[i][c] / 255.0f;
            }
        }
        pass.bg_t = static_cast<float>(layer.bg_t);
        pass.cloud_t = static_cast<float>(layer.cloud_t);
        pass.crawl_horizon = layer.crawling ? kCrawlHorizon : -1.0f;
        pass.scale = bd.params[1];
        pass.intensity = bd.params[2];
        pass.res = render_scale_;
        set_effects(pass, layer.fx, bd.effects, bd.fx_intensity, bd.params);
        pass.flame_drift = marquee_velocity(layer, chrome, sections ? 0 : -1);
        // The glow's light only changes with the content and glow.radius: worked out at half size
        // into a texture of its own, and read from there while neither changes.
        const float radius = pass.params[5];
        if ((bd.effects & 1) != 0) {
            const int gw = (w + 1) / 2;
            const int gh = (h + 1) / 2;
            if (layer.glow_tex == 0) {
                layer.glow_tex = gpu_->create_render_texture(gw, gh, Sampling::LinearFloat);
                layer.glow_valid = false;
            }
            if (!layer.glow_valid || radius != layer.glow_radius) {
                ComposePass light = pass;
                light.glow_mode = 1;
                light.frag_scale = 2.0f;
                light.full_w = w;
                light.full_h = h;
                gpu_->set_target(layer.glow_tex, gw, gh);
                gpu_->compose(light);
                layer.glow_valid = true;
                layer.glow_radius = radius;
            }
            pass.glow_mode = 2;
            pass.glow = layer.glow_tex;
        }
        gpu_->set_target(layer.color_tex, w, h);
        gpu_->compose(pass);
        pass.glow_mode = 0;  // sections: their own content's glow, worked out as they are drawn
        pass.glow = 0;

        // 2b. Each ::: effect section: its content alone, with its own effects, over the picture
        // so far (which is its background: shadows fall on it, glass refracts it).
        if (sections) {
            ensure_spare(layer);
            for (std::size_t g = 0; g < layer.list.fx_groups.size(); ++g) {
                const mds::proto::FxGroup& fg = layer.list.fx_groups[g];
                bool used = false;
                for (const mds::proto::DrawOp& op : layer.list.ops) {
                    used = used || op.fx_group == g + 1;
                }
                for (const mds::proto::GraphicItem& item : layer.graphics) {
                    used = used || item.fx_group == g + 1;
                    for (const mds::proto::ShapeInstance& s : item.shapes) {
                        used = used || s.fx_group == g + 1;
                    }
                }
                if (!used) {
                    continue;
                }
                draw_group_ = static_cast<int>(g + 1);
                draw_content(layer, layer.content_tex, w, h, 0, chrome, time, crawl_t);
                draw_graphics(layer, lw, lh);
                gpu_->generate_mipmaps(layer.content_tex);
                // Compose into the spare picture, then make it the picture.
                set_effects(pass, g < layer.fx_clocks.size() ? layer.fx_clocks[g] : EffectClock{}, fg.effects,
                            fg.intensity, fg.params);
                pass.flame_drift = marquee_velocity(layer, chrome, static_cast<int>(g + 1));
                pass.under = layer.color_tex;
                int area[4] = {0, 0, 0, 0};
                const bool bounded = section_area(layer, g + 1, w, h, area);
                pass.glow_mode = 0;
                pass.glow = 0;
                if ((fg.effects & 1) != 0) {
                    // Its glow's light at half size, as for the slide (only where it can be seen).
                    const int gw = (w + 1) / 2;
                    const int gh = (h + 1) / 2;
                    if (layer.section_glow_tex == 0) {
                        layer.section_glow_tex = gpu_->create_render_texture(gw, gh, Sampling::LinearFloat);
                    }
                    ComposePass light = pass;
                    light.glow_mode = 1;
                    light.frag_scale = 2.0f;
                    light.full_w = w;
                    light.full_h = h;
                    if (bounded) {
                        light.scissor[0] = area[0] / 2;
                        light.scissor[1] = area[1] / 2;
                        light.scissor[2] = std::min(gw - light.scissor[0], (area[2] + 3) / 2 + 1);
                        light.scissor[3] = std::min(gh - light.scissor[1], (area[3] + 3) / 2 + 1);
                    }
                    gpu_->set_target(layer.section_glow_tex, gw, gh);
                    gpu_->compose(light);
                    pass.glow_mode = 2;
                    pass.glow = layer.section_glow_tex;
                }
                gpu_->set_target(layer.spare_tex, w, h);
                if (bounded) {
                    // Only where the section and its effects are: composed there into the spare
                    // picture, and copied back.
                    std::copy_n(area, 4, pass.scissor);
                    gpu_->compose(pass);
                    gpu_->copy_texture_rect(layer.spare_tex, layer.color_tex, area[0], area[1], area[2], area[3]);
                    pass.scissor[2] = 0;
                } else {
                    gpu_->compose(pass);
                    std::swap(layer.color_tex, layer.spare_tex);
                }
            }
            draw_group_ = -1;
        }
        // Snow, over it all (but under the chrome).
        if (layer.snow.ready()) {
            gpu_->set_target(layer.color_tex, w, h);
            draw_snow(layer);
        }
        gpu_->generate_mipmaps(layer.color_tex);

        // 3. Chrome (footer, progress bar), in a texture of its own. The quad shader puts it on top,
        // so neither effects nor flat transitions ever touch it.
        if (redraw) {
            draw_content(layer, layer.chrome_tex, w, h, chrome, n_ops, time, -1.0);
        }
        layer.content_valid = !sections;
    }
    render_scale_ = 1.0f;
    layer.dirty = false;
}

void Renderer::draw(const mds::Pose& camera, std::vector<LayerInstance> instances, std::uint16_t hud_id, int fb_w,
                    int fb_h, double time, bool resizing) {
    const double aspect = static_cast<double>(fb_w) / std::max(1, fb_h);
    const double fov = camera.height > 0.01 ? camera.height : 0.7;
    const double tan_half = std::tan(fov * 0.5);
    // A framed slide fills the window. When it differs from the window by an odd number of pixels,
    // shift the image by half a pixel so slide texels land on pixel centres.
    int grid_w = fb_w;
    int grid_h = fb_h;
    if (!instances.empty()) {
        grid_w = static_cast<int>(std::lround(instances.front().pose.width));
        grid_h = static_cast<int>(std::lround(instances.front().pose.height));
    }
    const double shift_x = ((fb_w - grid_w) % 2 != 0) ? 1.0 / fb_w : 0.0;
    const double shift_y = ((fb_h - grid_h) % 2 != 0) ? 1.0 / fb_h : 0.0;
    const double znear = std::max(1.0, fb_h * 0.02);
    const Mat4 proj = perspective(fov, aspect, znear, znear * 200000.0, shift_x, shift_y);
    const Mat4 view_proj = mul(proj, view_matrix(camera));

    profile_.clear();
    const double dt = last_draw_time_ < 0.0 ? 0.0 : std::clamp(time - last_draw_time_, 0.0, 0.25);
    last_draw_time_ = time;
    ++frame_;
    for (auto& entry : layers_) {
        advance_effects(entry.second, dt);
    }
    // Background clocks that no slide used this frame go (a background that comes back starts
    // from its slides' own clocks).
    for (auto it = backdrop_clocks_.begin(); it != backdrop_clocks_.end();) {
        it = it->second.frame == frame_ ? std::next(it) : backdrop_clocks_.erase(it);
    }

    // 1. Layer images. What can be seen (inside the view, the overlay, or the old slide of a
    // running flat transition) is brought up to date now. Off-screen slides keep their last
    // image; their pending updates are spread out, one per frame, so a burst of arriving slides
    // (after connecting or a reload) never stalls a frame, and text animations off screen wait.
    std::map<std::uint16_t, bool> visible;
    std::map<std::uint16_t, float> on_screen;  // how large each visible layer looks (see screen_scale)
    for (const LayerInstance& inst : instances) {
        bool& v = visible[inst.id];
        const Mat4 mvp = mul(view_proj, model_matrix(inst.pose));
        const bool seen = inst.pose.opacity > 0.0 && quad_on_screen(mvp);
        v = v || seen;
        const auto it = layers_.find(inst.id);
        if (seen && it != layers_.end()) {
            float& f = on_screen[inst.id];
            f = std::max(f, screen_scale(mvp, fb_w, fb_h, it->second.list.width, it->second.list.height));
        }
    }
    // A slide that fills the whole window hides every slide entirely behind it (slides are
    // opaque): those need no drawing, however large they would look.
    float cover_depth = -1.0f;  // the farthest point of the nearest window-filling slide
    for (const LayerInstance& inst : instances) {
        float nx[4];
        float ny[4];
        float depth[4];
        if (inst.id == hud_id || inst.pose.opacity < 0.999 ||
            !quad_corners(mul(view_proj, model_matrix(inst.pose)), nx, ny, depth) || !covers_window(nx, ny)) {
            continue;
        }
        const float far = std::max(std::max(depth[0], depth[1]), std::max(depth[2], depth[3]));
        cover_depth = cover_depth < 0.0f ? far : std::min(cover_depth, far);
    }
    if (cover_depth > 0.0f) {
        for (const LayerInstance& inst : instances) {
            float nx[4];
            float ny[4];
            float depth[4];
            if (inst.id == hud_id || !quad_corners(mul(view_proj, model_matrix(inst.pose)), nx, ny, depth)) {
                continue;
            }
            const float near = std::min(std::min(depth[0], depth[1]), std::min(depth[2], depth[3]));
            if (near > cover_depth * 1.001f) {
                bool other = false;  // another instance of the same layer may still be seen
                for (const LayerInstance& o : instances) {
                    other = other || (o.id == inst.id && &o != &inst);
                }
                if (!other) {
                    visible[inst.id] = false;
                }
            }
        }
    }
    for (const auto& tr : transitions_) {
        if (time < tr.second.start + tr.second.spec.duration) {
            visible[tr.second.spec.from] = true;
        }
    }
    visible[hud_id] = true;
    int background_budget = 1;
    for (int pass = 0; pass < 2; ++pass) {
        // The second pass only repeats renders that a full glyph atlas undid in this frame.
        for (auto& entry : layers_) {
            Layer& l = entry.second;
            const auto vis_it = visible.find(entry.first);
            const bool vis = vis_it != visible.end() && vis_it->second;
            if (pass == 0) {
                if (l.crawling) {
                    // The crawl runs while the slide can be seen, and starts over when it comes back.
                    if (vis && l.crawl_origin < 0.0) {
                        l.crawl_origin = time;
                        l.crawl_t = 0.0;
                    } else if (!vis && l.crawl_origin >= 0.0) {
                        l.crawl_origin = -1.0;
                        l.dirty = true;  // back to the start: the text waits below the edge
                    }
                }
                if (l.anim_running) {
                    // Text animations redraw the content every frame until the last op settles,
                    // and once more after that to leave it in its final state.
                    l.dirty = true;
                    l.anim_running = time - l.anim_origin < l.anim_end;
                }
                if (l.fade_ready) {
                    // Reloaded content is about to replace the old picture: keep a copy to fade
                    // from, if the slide can be seen at all.
                    l.fade_ready = false;
                    if (vis && time < reload_until_ && l.color_tex != 0) {
                        snapshot(l);
                        l.fade_start = time;
                    }
                }
            }
            // Slides that look small are drawn at about their size on screen: far cheaper for
            // animated ones in view at the side. Coming closer, a slide is drawn again larger at
            // once; it only gets smaller when it is drawn anyway.
            float want = 1.0f;
            const auto os = on_screen.find(entry.first);
            if (vis && entry.first != hud_id && os != on_screen.end()) {
                want = render_scale_for(os->second);
            }
            if (pass == 0 && vis && want > l.res) {
                l.res = want;
                l.dirty = true;
            }
            bool render = false;
            if (l.dirty) {
                if (vis) {
                    render = true;
                } else if (pass == 0 && background_budget > 0) {
                    render = true;  // an off-screen slide, so it is ready when it comes into view
                    --background_budget;
                }
            } else if (pass == 0 && vis && animated(l)) {
                render = true;  // animated background or effects
            }
            if (render) {
                l.res = vis ? want : 1.0f;  // drawn ahead of time off screen: at full size
                timed_render(entry.first, l, time, entry.first == hud_id);
            }
        }
    }

    // 2. The stage.
    gpu_->set_target(kFrameTarget, fb_w, fb_h);
    // Until a slide can be shown (the viewer has just started, or is waiting for its first slide),
    // the window is a plain dark grey like the default slide background: the space behind the
    // slides only belongs around slides.
    bool any_slide = false;
    for (const LayerInstance& inst : instances) {
        const auto it = layers_.find(inst.id);
        any_slide = any_slide || (inst.id != hud_id && it != layers_.end() && it->second.color_tex != 0);
    }
    if (!any_slide) {
        gpu_->clear(19.0f / 255.0f, 20.0f / 255.0f, 26.0f / 255.0f, 1.0f);
        return;
    }
    if (resizing) {
        // The window has outgrown the layout for a moment: fill the margin with the framed slide's
        // background, so the slide looks wider instead of the stage showing through.
        // Only that slide is drawn: neighbours on a 3D stage would show at the sides.
        float best = 1e30f;
        std::uint16_t framed = hud_id;
        float colour[3] = {19.0f / 255.0f, 20.0f / 255.0f, 26.0f / 255.0f};
        for (const LayerInstance& inst : instances) {
            const auto it = layers_.find(inst.id);
            if (inst.id == hud_id || it == layers_.end() || !it->second.has_list || inst.pose.opacity <= 0.0) {
                continue;
            }
            const float d = distance_from_centre(mul(view_proj, model_matrix(inst.pose)));
            if (d < best) {
                best = d;
                framed = inst.id;
                background_colour(it->second.backdrop, it->second.list.clear, colour);
            }
        }
        std::vector<LayerInstance> kept;
        for (const LayerInstance& inst : instances) {
            if (inst.id == framed || inst.id == hud_id) {
                kept.push_back(inst);
            }
        }
        instances = std::move(kept);
        gpu_->clear(colour[0], colour[1], colour[2], 1.0f);
    } else {
        gpu_->clear(0.0f, 0.0f, 0.0f, 1.0f);
    }

    const mds::Vec3 right = mds::rotate(camera.rotation, {1, 0, 0});
    const mds::Vec3 up = mds::rotate(camera.rotation, {0, 1, 0});
    const mds::Vec3 forward = mds::rotate(camera.rotation, {0, 0, -1});
    if (!resizing) {
        SkyPass sky;  // the space behind the slides
        const mds::Vec3* axes[3] = {&right, &up, &forward};
        float* out[3] = {sky.right, sky.up, sky.forward};
        for (int a = 0; a < 3; ++a) {
            out[a][0] = static_cast<float>(axes[a]->x);
            out[a][1] = static_cast<float>(axes[a]->y);
            out[a][2] = static_cast<float>(axes[a]->z);
        }
        sky.tan_half[0] = static_cast<float>(tan_half * aspect);
        sky.tan_half[1] = static_cast<float>(tan_half);
        gpu_->draw_sky(sky);
    }

    // Back to front, so fading slides blend over whatever is behind them.
    std::vector<std::pair<double, std::size_t>> order;
    for (std::size_t i = 0; i < instances.size(); ++i) {
        order.emplace_back(mds::length(instances[i].pose.position - camera.position), i);
    }
    std::sort(order.begin(), order.end());
    std::reverse(order.begin(), order.end());

    for (const auto& [distance, index] : order) {
        const LayerInstance& inst = instances[index];
        const auto it = layers_.find(inst.id);
        if (it == layers_.end() || it->second.color_tex == 0 || inst.pose.opacity <= 0.001) {
            continue;
        }
        LayerQuadPass quad;
        const Mat4 mvp = mul(view_proj, model_matrix(inst.pose));
        std::copy_n(mvp.m, 16, quad.mvp);
        quad.opacity = static_cast<float>(std::min(1.0, inst.pose.opacity));
        quad.picture = it->second.color_tex;
        quad.chrome = it->second.chrome_tex;
        quad.picture_px[0] = static_cast<float>(it->second.tex_w);
        quad.picture_px[1] = static_cast<float>(it->second.tex_h);
        const auto tr = transitions_.find(inst.id);
        if (tr != transitions_.end()) {
            const double p = (time - tr->second.start) / std::max(0.01f, tr->second.spec.duration);
            const auto from = layers_.find(tr->second.spec.from);
            if (p < 1.0 && from != layers_.end() && from->second.color_tex != 0) {
                quad.transition = static_cast<int>(tr->second.spec.kind);
                quad.seed = static_cast<float>(tr->second.spec.seed % 1000u);
                if (tr->second.spec.reverse) {
                    // Backwards: the forward transition from this slide to the one being left, its
                    // progress running down from 1 to 0; the picture it starts from goes on top.
                    quad.progress = static_cast<float>(std::clamp(1.0 - p, 0.0, 1.0));
                    quad.from = it->second.color_tex;
                    quad.picture = from->second.color_tex;
                } else {
                    quad.progress = static_cast<float>(std::max(0.0, p));
                    quad.from = from->second.color_tex;
                }
            }
        }
        if (quad.transition == 0 && it->second.fade_start >= 0.0) {
            // Reload: the old picture fades out over the new one.
            const double p = (time - it->second.fade_start) / std::max(0.01f, reload_fade_);
            if (p < 1.0 && it->second.snap_tex != 0) {
                quad.transition = static_cast<int>(mds::proto::FlatTransition::Fade);
                quad.progress = static_cast<float>(std::max(0.0, p));
                quad.from = it->second.snap_tex;
            } else {
                it->second.fade_start = -1.0;
            }
        }
        gpu_->draw_layer_quad(quad);
    }

    // 3. Overlay (help, go-to prompt): screen space, pixel exact, premultiplied.
    const auto hud = layers_.find(hud_id);
    if (hud != layers_.end() && hud->second.color_tex != 0) {
        const int hw = hud->second.tex_w;
        const int hh = hud->second.tex_h;
        gpu_->blit(hud->second.color_tex, (fb_w - hw + 1) / 2, (fb_h - hh + 1) / 2, hw, hh);
    }
}

void Renderer::set_bitmap(std::uint32_t id, int width, int height, const std::vector<std::uint8_t>& rgba) {
    Bitmap& b = bitmaps_[id];
    if (b.tex != 0) {
        gpu_->destroy_texture(b.tex);
    }
    b.tex = gpu_->create_texture(width, height, Sampling::Mipmapped, rgba.data());
    b.w = width;
    b.h = height;
    // Only layers showing this bitmap change (bitmaps normally arrive before their layers).
    for (auto& entry : layers_) {
        bool uses = false;
        for (const mds::proto::GraphicItem& g : entry.second.graphics) {
            uses = uses || g.bitmap == id;
            for (const mds::proto::ShapeInstance& sh : g.shapes) {
                uses = uses || sh.bitmap == id;
            }
        }
        if (uses) {
            entry.second.dirty = true;
        }
    }
}

void Renderer::set_backdrop(std::uint16_t id, const mds::proto::BackdropSpec& spec) {
    Layer& layer = layers_[id];
    layer.backdrop = spec;
    layer.backdrop_set = true;
    layer.dirty = true;
}

void Renderer::set_graphics(std::uint16_t id, std::vector<mds::proto::GraphicItem> items) {
    Layer& layer = layers_[id];
    layer.graphics = std::move(items);
    layer.dirty = true;
    update_fx_moving(layer);
    for (const mds::proto::GraphicItem& g : layer.graphics) {
        if (g.kind != mds::proto::GraphicKind::Scene) {
            continue;
        }
        layer.scene_speed = g.scene_speed;
        if (g.scene_epoch != layer.scene_epoch) {
            // The slide was entered: its scenes start over (standing still there, if paused).
            layer.scene_epoch = g.scene_epoch;
            layer.scene_t = 0.0;
            layer.pause_from.scene_t = 0.0;
            layer.pause_from.scene_rate = 0.0;
        }
        break;
    }
}

bool Renderer::scenes_moving(const Layer& layer) {
    if (layer.scene_speed == 0.0f) {
        return false;
    }
    for (const mds::proto::GraphicItem& g : layer.graphics) {
        for (const mds::proto::ShapeInstance& s : g.shapes) {
            if (mds::motion_is_live(s.motion, layer.scene_t)) {
                return true;
            }
        }
    }
    return false;
}

int Renderer::shape_group(const mds::proto::GraphicItem& g, const mds::proto::ShapeInstance& s, const Layer& layer) {
    const std::size_t n = layer.list.fx_groups.size();
    if (s.fx_group != 0 && s.fx_group <= n) {
        return s.fx_group;
    }
    return g.fx_group <= n ? g.fx_group : 0;
}

void Renderer::draw_graphics(const Layer& layer, float width, float height) {
    for (const mds::proto::GraphicItem& g : layer.graphics) {
        // In ::: effect passes, only the pictures of the section being drawn (one the list does
        // not have counts as the slide's own).
        const int group = g.fx_group <= layer.list.fx_groups.size() ? g.fx_group : 0;
        // Shapes with effects of their own are drawn in their group's pass instead.
        bool any_here = group == draw_group_ || draw_group_ < 0;
        for (const mds::proto::ShapeInstance& s : g.shapes) {
            any_here = any_here || shape_group(g, s, layer) == draw_group_;
        }
        if (!any_here) {
            continue;
        }
        // The area in layer pixels, and the picture fitted into it with its own proportions.
        const float ax = g.x * 1.0f;
        const float ay = g.y * 1.0f;
        const float aw = g.w * 1.0f;
        const float ah = g.h * 1.0f;
        float pw = 0.0f;
        float ph = 0.0f;
        const auto bm = bitmaps_.find(g.bitmap);
        if (g.kind == mds::proto::GraphicKind::Image) {
            if (bm == bitmaps_.end()) {
                continue;
            }
            pw = static_cast<float>(bm->second.w);
            ph = static_cast<float>(bm->second.h);
        } else {
            pw = g.scene_w;
            ph = g.scene_h;
        }
        if (pw <= 0.0f || ph <= 0.0f) {
            continue;
        }
        const float k = std::min(aw / pw, ah / ph);
        const float fw = pw * k;
        const float fh = ph * k;
        const float fx = ax + (aw - fw) * 0.5f;
        const float fy = ay + (ah - fh) * 0.5f;

        PicturePass picture;
        picture.layer_w = width;
        picture.layer_h = height;
        picture.rect[0] = fx;
        picture.rect[1] = fy;
        picture.rect[2] = fw;
        picture.rect[3] = fh;
        if (g.kind == mds::proto::GraphicKind::Image) {
            picture.texture = bm->second.tex;
            gpu_->draw_picture(picture);
            continue;
        }
        if ((g.background >> 24) != 0 && (draw_group_ < 0 || group == draw_group_) && !snow_mask_) {
            picture.solid = true;
            unpack(g.background | 0xFF000000u, picture.fill);
            gpu_->draw_picture(picture);
        }
        // Shapes: premultiplied output, clipped to the scene's frame. A scene without a background
        // has no visible frame, and a cut along an invisible line looks wrong: there shapes may
        // reach past its top and bottom (a ball bouncing above the drawing), by up to half its
        // height. The sides stay clipped: shapes that wrap around leave and return there.
        const float overflow = (g.background >> 24) != 0 ? 0.0f : 0.5f * g.scene_h;
        // The target's size against the layer's, per axis (render_layer rounds it to pixels).
        const float res_x = std::round(width * render_scale_) / width;
        const float res_y = std::round(height * render_scale_) / height;
        const float margin = 1.0f / std::min(res_x, res_y);  // one target pixel, in layer pixels
        ShapePass pass;
        pass.layer_w = width;
        pass.layer_h = height;
        pass.res[0] = res_x;
        pass.res[1] = res_y;
        pass.map[0] = fx;
        pass.map[1] = fy;
        pass.map[2] = k;
        for (std::size_t si = 0; si < g.shapes.size(); ++si) {
            const mds::proto::ShapeInstance& s = g.shapes[si];
            if (draw_group_ >= 0 && shape_group(g, s, layer) != draw_group_) {
                continue;  // drawn in another effect pass
            }
            if (snow_mask_ && s.kind == kShapeLine) {
                continue;  // axes, gridlines: snow does not settle on them
            }
            // Where the shape is now, on the layer's scene clock.
            const mds::MotionPose pose =
                mds::pose_motion(s.motion, g.scene_w, g.scene_h, layer.scene_t, static_cast<std::uint32_t>(si));
            float clip[4];
            for (int c = 0; c < 4; ++c) {
                clip[c] = static_cast<float>(std::clamp(pose.clip[c], -1e5, 1e5));
            }
            // Screen area the shape can touch: its bounds, within its clip and the scene frame.
            const float x0 = std::max({static_cast<float>(pose.bounds[0]), clip[0], 0.0f});
            const float y0 = std::max({static_cast<float>(pose.bounds[1]), clip[1], -overflow});
            const float x1 = std::min({static_cast<float>(pose.bounds[2]), clip[2], g.scene_w});
            const float y1 = std::min({static_cast<float>(pose.bounds[3]), clip[3], g.scene_h + overflow});
            if (x1 <= x0 || y1 <= y0) {
                continue;
            }
            const float rect[4] = {fx + x0 * k - margin, fy + y0 * k - margin, (x1 - x0) * k + 2.0f * margin,
                                   (y1 - y0) * k + 2.0f * margin};
            std::copy_n(rect, 4, pass.rect);
            pass.kind = s.kind;
            unpack(s.color, pass.color);
            unpack(s.color2, pass.color2);
            const float geo0[4] = {s.x, s.y, s.x2, s.y2};
            const float geo1[4] = {s.w, s.h, s.r, s.thickness};
            const float geo2[4] = {s.count, s.spacing, s.mark, static_cast<float>(pose.belt_offset)};
            const float pose0[4] = {static_cast<float>(pose.dx), static_cast<float>(pose.dy),
                                    static_cast<float>(pose.cos_a), static_cast<float>(pose.sin_a)};
            const float pose1[4] = {static_cast<float>(pose.pivot_x), static_cast<float>(pose.pivot_y),
                                    pose.sx != 0.0 ? static_cast<float>(pose.sx) : 1.0f,
                                    pose.sy != 0.0 ? static_cast<float>(pose.sy) : 1.0f};
            const float pose2[4] = {static_cast<float>(pose.anchor_x), static_cast<float>(pose.anchor_y),
                                    static_cast<float>(pose.alpha), static_cast<float>(pose.hue)};
            std::copy_n(geo0, 4, pass.geo0);
            std::copy_n(geo1, 4, pass.geo1);
            std::copy_n(geo2, 4, pass.geo2);
            std::copy_n(pose0, 4, pass.pose0);
            std::copy_n(pose1, 4, pass.pose1);
            std::copy_n(pose2, 4, pass.pose2);
            std::copy_n(clip, 4, pass.clip);
            pass.scale = s.scale > 0.0f ? s.scale : 1.0f;
            pass.points = s.points.data();
            pass.point_count = std::min<int>(64, static_cast<int>(s.points.size() / 2));
            const auto sb = bitmaps_.find(s.bitmap);
            pass.bitmap = sb != bitmaps_.end() ? sb->second.tex : 0;
            gpu_->draw_shape(pass);
        }
    }
}

}  // namespace mdsv
