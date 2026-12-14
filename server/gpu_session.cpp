#include "gpu_session.hpp"

#include "log.hpp"
#include "slide_style.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <cerrno>
#include <filesystem>
#include <format>
#include <map>
#include <memory>
#include <mutex>
#include <cstdlib>
#include <fstream>
#include <iterator>

#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace mds {

namespace {

// Writes all of `data`, retrying on EINTR. False if the viewer is gone or stuck (the socket's
// send timeout).
bool send_all(int fd, std::string_view data) {
    std::size_t off = 0;
    while (off < data.size()) {
        const ssize_t n = ::send(fd, data.data() + off, data.size() - off, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        off += static_cast<std::size_t>(n);
    }
    return true;
}


std::uint32_t pack(Rgba c) {
    return static_cast<std::uint32_t>(c.r) | (static_cast<std::uint32_t>(c.g) << 8) |
           (static_cast<std::uint32_t>(c.b) << 16) | (static_cast<std::uint32_t>(c.a) << 24);
}

float f(double v) {
    return static_cast<float>(v);
}

bool read_file(const std::string& path, std::size_t limit, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    in.seekg(0, std::ios::end);
    const std::streamoff size = in.tellg();
    if (size <= 0 || static_cast<std::size_t>(size) > limit) {
        return false;
    }
    in.seekg(0);
    out.assign(static_cast<std::size_t>(size), '\0');
    in.read(out.data(), size);
    return static_cast<bool>(in);
}

// Font files, compressed once for the whole server: every viewer that connects gets the same
// bytes, and the first slide no longer waits for a large font to be compressed again.
struct CompressedFont {
    std::size_t raw_size = 0;
    std::shared_ptr<const std::string> data;
};

std::mutex g_font_cache_mutex;
std::map<std::string, CompressedFont> g_font_cache;  // key: path, size and modification time

bool compressed_font(const std::string& path, CompressedFont& out) {
    std::error_code ec;
    const std::uintmax_t size = std::filesystem::file_size(path, ec);
    if (ec || size == 0 || size > 40u * 1024u * 1024u) {
        return false;  // too large or unreadable: the viewer finds the family itself
    }
    const auto mtime = std::filesystem::last_write_time(path, ec);
    if (ec) {
        return false;
    }
    const std::string key =
        std::format("{}|{}|{}", path, size, static_cast<long long>(mtime.time_since_epoch().count()));
    {
        const std::lock_guard<std::mutex> lock(g_font_cache_mutex);
        const auto it = g_font_cache.find(key);
        if (it != g_font_cache.end()) {
            out = it->second;
            return true;
        }
    }
    std::string bytes;
    if (!read_file(path, 40u * 1024u * 1024u, bytes)) {
        return false;
    }
    CompressedFont font;
    font.raw_size = bytes.size();
    font.data = std::make_shared<const std::string>(proto::deflate_font_file(bytes));
    if (font.data->empty()) {
        return false;
    }
    const std::lock_guard<std::mutex> lock(g_font_cache_mutex);
    g_font_cache[key] = font;
    out = font;
    return true;
}

bool flat_kind(TransitionKind k, proto::FlatTransition& out) {
    switch (k) {
        case TransitionKind::WipeLeft: out = proto::FlatTransition::WipeLeft; return true;
        case TransitionKind::WipeRight: out = proto::FlatTransition::WipeRight; return true;
        case TransitionKind::WipeUp: out = proto::FlatTransition::WipeUp; return true;
        case TransitionKind::WipeDown: out = proto::FlatTransition::WipeDown; return true;
        case TransitionKind::SlideLeft: out = proto::FlatTransition::SlideLeft; return true;
        case TransitionKind::SlideRight: out = proto::FlatTransition::SlideRight; return true;
        case TransitionKind::SlideUp: out = proto::FlatTransition::SlideUp; return true;
        case TransitionKind::SlideDown: out = proto::FlatTransition::SlideDown; return true;
        case TransitionKind::Dissolve: out = proto::FlatTransition::Dissolve; return true;
        case TransitionKind::Fade: out = proto::FlatTransition::Fade; return true;
        case TransitionKind::Blinds: out = proto::FlatTransition::Blinds; return true;
        case TransitionKind::Iris: out = proto::FlatTransition::Iris; return true;
        case TransitionKind::Matrix: out = proto::FlatTransition::Matrix; return true;
        case TransitionKind::Explode: out = proto::FlatTransition::Explode; return true;
        case TransitionKind::Melt: out = proto::FlatTransition::Melt; return true;
        case TransitionKind::ZoomIn: out = proto::FlatTransition::ZoomIn; return true;
        case TransitionKind::ZoomOut: out = proto::FlatTransition::ZoomOut; return true;
        // The two layers show the same morphing content (see the frame loop): only their
        // backgrounds differ, and those blend.
        case TransitionKind::Morph: out = proto::FlatTransition::Fade; return true;
        default: return false;
    }
}

// Fits a w x h picture into an area, keeping its proportions.
void fit(double w, double h, double area_w, double area_h, double& out_w, double& out_h) {
    const double s = std::min(area_w / std::max(1e-6, w), area_h / std::max(1e-6, h));
    out_w = w * s;
    out_h = h * s;
}

}  // namespace

GpuSession::GpuSession(DeckSource& source, int fd, const std::atomic<bool>* shutdown, SharedPosition* shared)
    : fd_(fd), shutdown_(shutdown), shared_(shared), presenter_(source) {}

void GpuSession::sync_position() {
    if (shared_ == nullptr || presenter_.slide_count() == 0) {
        return;
    }
    const int index = presenter_.index();
    const int step = presenter_.step();
    if (synced_index_ < 0) {
        // Just started: where the others are (nowhere yet: the first slide, as started).
        synced_index_ = index;
        synced_step_ = step;
    } else if (index != synced_index_ || step != synced_step_) {
        // This viewer moved (a key, an auto-step): the others follow.
        shared_->publish(index, step, shared_seen_);
        synced_index_ = index;
        synced_step_ = step;
        return;
    }
    int to = 0;
    int to_step = 0;
    if (!shared_->fetch(shared_seen_, to, to_step)) {
        return;
    }
    to = std::clamp(to, 0, presenter_.slide_count() - 1);
    if (to != index || to_step != step) {
        const bool backward = to < index || (to == index && to_step < step);
        presenter_.go_to(to, to_step, backward);
    }
    synced_index_ = presenter_.index();
    synced_step_ = presenter_.step();
}

bool GpuSession::send(std::string_view data) {
    if (closed_) {
        return false;
    }
    out_.append(data);
    return true;
}

bool GpuSession::flush() {
    if (closed_ || out_.empty()) {
        out_.clear();
        return !closed_;
    }
    out_ += proto::message(proto::MsgType::Sync, {});
    const bool ok = send_all(fd_, out_);
    out_.clear();
    if (!ok) {
        closed_ = true;
    }
    return ok;
}

void GpuSession::apply_view(const proto::ViewSize& view) {
    const bool changed =
        view.text_px != view_.text_px || view.view_w != view_.view_w || view.view_h != view_.view_h;
    view_ = view;
    if (changed) {
        needs_rebuild_ = true;
    }
}

void GpuSession::handle_key(const KeyEvent& ev) {
    const double now = presenter_.now();
    std::vector<proto::TrackUpdate> tracks;
    if (ev.code == KeyCode::Char && (ev.ch == U'o' || ev.ch == U'O' || ev.ch == U'\t')) {
        stage_.set_overview(!stage_.overview(), presenter_.index(), now, tracks);
        send_stage(tracks);
        return;
    }
    if (stage_.overview()) {
        handle_overview_key(ev, now);
        return;
    }
    presenter_.handle_key(ev);
}

// The overview: Right / l, Space / n / PageDown and Left / h, PageUp / Backspace move the
// selection in deck order; Up / k and Down / j to the slide above or below it on screen; g / Home
// and G / End to the first / last.
// Enter flies into the selected slide; Esc (or o / Tab) back to the one shown before.
void GpuSession::handle_overview_key(const KeyEvent& ev, double now) {
    std::vector<proto::TrackUpdate> tracks;
    const int count = stage_.slide_count();
    const int sel = stage_.selected();
    int dy = 0;
    int to = -1;
    switch (ev.code) {
        case KeyCode::Enter:
            if (sel == presenter_.index()) {
                stage_.set_overview(false, sel, now, tracks);
                send_stage(tracks);
            } else {
                presenter_.go_to(sel, presenter_.deck().slides[static_cast<std::size_t>(sel)].steps,
                                 sel < presenter_.index(), true);
            }
            return;
        case KeyCode::Escape:
            stage_.set_overview(false, presenter_.index(), now, tracks);
            send_stage(tracks);
            return;
        // Right and left go through the deck in order, wherever the slides stand; up and down go
        // to the slide above or below on screen.
        case KeyCode::Right: to = sel + 1; break;
        case KeyCode::Left: to = sel - 1; break;
        case KeyCode::Up: dy = 1; break;
        case KeyCode::Down: dy = -1; break;
        case KeyCode::PageDown: to = sel + 1; break;
        case KeyCode::PageUp:
        case KeyCode::Backspace: to = sel - 1; break;
        case KeyCode::Home: to = 0; break;
        case KeyCode::End: to = count - 1; break;
        case KeyCode::Char:
            if (ev.ch == U'l') {
                to = sel + 1;
            } else if (ev.ch == U'h') {
                to = sel - 1;
            } else if (ev.ch == U'k') {
                dy = 1;
            } else if (ev.ch == U'j') {
                dy = -1;
            } else if (ev.ch == U'g') {
                to = 0;
            } else if (ev.ch == U'G') {
                to = count - 1;
            } else if (ev.ch == U' ' || ev.ch == U'n') {
                to = sel + 1;
            } else {
                presenter_.handle_key(ev);  // help, quit, key bindings, ...
                return;
            }
            break;
        default: presenter_.handle_key(ev); return;
    }
    if (dy != 0) {
        to = stage_.neighbour(0, dy);
    }
    if (to < 0 || to >= count || to == sel) {
        return;
    }
    stage_.select(to, 0.0, now, tracks);
    send_stage(tracks);
}

void GpuSession::handle_message(proto::MsgType type, const std::string& payload) {
    switch (type) {
        case proto::MsgType::Hello: {
            proto::ViewSize v;
            if (!proto::parse_hello(payload, v)) {
                log_message("viewer: bad hello (protocol version mismatch?)");
                closed_ = true;
                return;
            }
            apply_view(v);
            if (!ready_) {
                ready_ = true;
                send(proto::welcome(plain_text(presenter_.deck().title)));
                presenter_.start(0.0);
            }
            return;
        }
        case proto::MsgType::Resize: {
            proto::ViewSize v;
            if (ready_ && proto::parse_view_size(payload, v)) {
                apply_view(v);
            }
            return;
        }
        case proto::MsgType::Ping: {
            std::uint32_t id = 0;
            if (proto::parse_ping_id(payload, id)) {
                pongs_.push_back(id);
            }
            return;
        }
        case proto::MsgType::Key: {
            KeyEvent ev;
            if (ready_ && proto::parse_key(payload, ev)) {
                handle_key(ev);
            }
            return;
        }
        default: return;  // unknown messages are ignored, for forward compatibility
    }
}

void GpuSession::send_stage(const std::vector<proto::TrackUpdate>& tracks) {
    if (!tracks.empty()) {
        send(proto::stage(tracks));
    }
}

RichView GpuSession::rich_view() const {
    RichView v;
    v.width = std::max(64, view_.view_w);
    v.height = std::max(48, view_.view_h);
    v.text_scale = std::clamp(static_cast<double>(view_.text_px) / 18.0, 0.4, 4.0);
    return v;
}

void GpuSession::sync_fonts() {
    const Deck& deck = presenter_.deck();
    const std::string families = deck.font + "|" + deck.code_font;
    if (!fonts_ || families != font_families_) {
        std::unique_ptr<FontSet> fs = std::make_unique<FontSet>();
        std::string error;
        if (!fs->init(deck.font, deck.code_font, error)) {
            log_message("viewer: " + error);
            if (fonts_) {
                return;  // keep the fonts we have
            }
        }
        fonts_ = std::move(fs);
        font_families_ = families;
        fonts_sent_ = 0;
    }
    for (; fonts_sent_ < fonts_->count(); ++fonts_sent_) {
        const FontSet::Info& info = fonts_->info(fonts_sent_);
        std::uint8_t flags = 0;
        flags |= info.bold ? proto::kFontBold : 0;
        flags |= info.italic ? proto::kFontItalic : 0;
        flags |= info.synthetic_bold ? proto::kFontSyntheticBold : 0;
        flags |= info.synthetic_italic ? proto::kFontSyntheticItalic : 0;
        CompressedFont file;
        if (compressed_font(info.file, file)) {
            send(proto::font_precompressed(static_cast<std::uint8_t>(fonts_sent_), flags, info.family, info.index,
                                           file.raw_size, *file.data));
        } else {
            send(proto::font(static_cast<std::uint8_t>(fonts_sent_), flags, info.family, info.index, {}));
        }
    }
}

void GpuSession::send_draw(int index, const proto::DrawList& list) {
    sync_fonts();  // layout may have pulled in fallback faces
    // A running content animation plays in the viewer: the same list at a later point of its
    // timeline is not news, so compare without the clock.
    proto::DrawList timeless = list;
    timeless.anim_time = 0.0f;
    std::string key = proto::draw(static_cast<std::uint16_t>(index), timeless);
    const auto found = last_draw_.find(index);
    if (found == last_draw_.end() || found->second != key) {
        send(list.anim_time == 0.0f ? key : proto::draw(static_cast<std::uint16_t>(index), list));
        last_draw_[index] = std::move(key);
    }
    if (index >= 0 && static_cast<std::size_t>(index) < layer_sent_.size()) {
        layer_sent_[static_cast<std::size_t>(index)] = true;
    }
    send_backdrop(index);
}

void GpuSession::send_slide(int index, const RichOutput& out) {
    send_draw(index, out.list);
    send_graphics(index, out.graphics);
}

void GpuSession::send_backdrop(int index) {
    const Deck& deck = presenter_.deck();
    if (index < 0 || index >= static_cast<int>(deck.slides.size())) {
        return;
    }
    proto::BackdropSpec spec;
    Backdrop b;
    const SlideSettings& settings = deck.slides[static_cast<std::size_t>(index)].settings;
    spec.effects = settings.effects;
    spec.fx_intensity = static_cast<float>(settings.effect_intensity);
    spec.fx_speed = static_cast<float>(settings.effect_speed);
    spec.params = presenter_.effect_params(index);  // as tuned with bound keys
    if (backdrop_for(settings, b)) {
        spec.effect = static_cast<std::uint8_t>(b.effect);
        spec.key = b.key;
        for (std::size_t c = 0; c < 3; ++c) {
            for (std::size_t k = 0; k < 3; ++k) {
                spec.rgb[c][k] = static_cast<std::uint8_t>(std::clamp(b.colors[c][k], 0, 255));
            }
        }
        spec.speed = spec.params[backdrop_slot(0)];
        spec.scale = spec.params[backdrop_slot(1)];
        spec.intensity = spec.params[backdrop_slot(2)];
    }
    const auto found = last_backdrop_.find(index);
    if (spec.effect == 0 && spec.effects == 0 && found == last_backdrop_.end()) {
        return;  // the viewer starts without one
    }
    std::string msg = proto::backdrop(static_cast<std::uint16_t>(index), spec);
    if (found != last_backdrop_.end() && found->second == msg) {
        return;
    }
    send(msg);
    last_backdrop_[index] = std::move(msg);
}

void GpuSession::send_overlays() {
    sync_fonts();
    const proto::DrawList list = presenter_.overlays_rich(rich_view(), *fonts_);
    sync_fonts();
    std::string msg = proto::draw(proto::kHudLayer, list);
    if (msg != last_hud_) {
        send(msg);
        last_hud_ = std::move(msg);
    }
}

namespace {

std::uint64_t fnv1a(std::uint64_t h, const std::uint8_t* data, std::size_t n) {
    for (std::size_t i = 0; i < n; ++i) {
        h = (h ^ data[i]) * 0x100000001B3ull;
    }
    return h;
}

}  // namespace

std::uint64_t GpuSession::image_key(const Image& image) {
    // Hashed once per deck version: the deck's images are new objects after every reload.
    const auto found = content_keys_.find(&image);
    if (found != content_keys_.end()) {
        return found->second;
    }
    const std::uint32_t dims[3] = {static_cast<std::uint32_t>(image.width()), static_cast<std::uint32_t>(image.height()),
                                   image.is_vector() ? 1u : 0u};
    std::uint64_t h = fnv1a(0xCBF29CE484222325ull, reinterpret_cast<const std::uint8_t*>(dims), sizeof dims);
    h = fnv1a(h, image.rgba().data(), image.rgba().size());
    content_keys_[&image] = h;
    return h;
}

void GpuSession::prune_bitmaps() {
    std::vector<std::uint32_t> used;
    for (const auto& entry : layer_bitmaps_) {
        used.insert(used.end(), entry.second.begin(), entry.second.end());
    }
    std::vector<std::uint32_t> gone;
    for (auto it = bitmaps_.begin(); it != bitmaps_.end();) {
        if (std::find(used.begin(), used.end(), it->second) == used.end()) {
            gone.push_back(it->second);
            it = bitmaps_.erase(it);
        } else {
            ++it;
        }
    }
    if (!gone.empty()) {
        send(proto::forget(gone));
    }
}

std::uint32_t GpuSession::image_bitmap(const Image& image, int w, int h) {
    const bool vector = image.is_vector();
    w = std::clamp(w, 1, 4096);
    h = std::clamp(h, 1, 4096);
    const std::tuple<std::uint64_t, int, int> key{image_key(image), vector ? w : 0, vector ? h : 0};
    const auto it = bitmaps_.find(key);
    if (it != bitmaps_.end()) {
        return it->second;
    }
    const std::uint32_t id = next_bitmap_++;
    std::vector<std::uint8_t> rgba;
    if (vector && image.render_vector(w, h, rgba)) {
        send(proto::bitmap(id, w, h, rgba));
    } else {
        send(proto::bitmap(id, image.width(), image.height(), image.rgba()));
    }
    bitmaps_[key] = id;
    return id;
}

std::uint32_t GpuSession::text_bitmap(const SceneElement& e) {
    std::uint64_t hash = 0x84222325CBF29CE4ull;
    for (const std::u32string& row : e.glyphs) {
        hash = fnv1a(hash, reinterpret_cast<const std::uint8_t*>(row.data()), row.size() * sizeof(char32_t));
        hash = fnv1a(hash, reinterpret_cast<const std::uint8_t*>("\n"), 1);
    }
    const std::tuple<std::uint64_t, int, int> key{hash, -1, -1};
    const auto it = bitmaps_.find(key);
    if (it != bitmaps_.end()) {
        return it->second;
    }
    int cols = 1;
    for (const std::u32string& row : e.glyphs) {
        cols = std::max(cols, static_cast<int>(row.size()));
    }
    const int rows = std::max(1, static_cast<int>(e.glyphs.size()));
    std::vector<std::uint8_t> mask(static_cast<std::size_t>(cols) * static_cast<std::size_t>(rows) * 4, 0);
    for (int y = 0; y < static_cast<int>(e.glyphs.size()); ++y) {
        const std::u32string& row = e.glyphs[static_cast<std::size_t>(y)];
        for (int x = 0; x < static_cast<int>(row.size()); ++x) {
            if (row[static_cast<std::size_t>(x)] != U' ') {
                std::uint8_t* p = &mask[(static_cast<std::size_t>(y) * static_cast<std::size_t>(cols) + static_cast<std::size_t>(x)) * 4];
                p[0] = p[1] = p[2] = p[3] = 255;
            }
        }
    }
    const std::uint32_t id = next_bitmap_++;
    send(proto::bitmap(id, cols, rows, mask));
    bitmaps_[key] = id;
    return id;
}

void GpuSession::send_graphics(int index, const std::vector<Graphic>& graphics) {
    const std::string* last = nullptr;
    const auto found = last_graphics_.find(index);
    if (found != last_graphics_.end()) {
        last = &found->second;
    }
    if (graphics.empty() && last == nullptr) {
        return;
    }
    // Areas are in layer pixels.
    const double cell_px_w = 1.0;
    const double cell_px_h = 1.0;

    std::vector<proto::GraphicItem> items;
    std::vector<std::uint32_t> used;
    for (const Graphic& g : graphics) {
        proto::GraphicItem item;
        item.fx_group = static_cast<std::uint8_t>(g.block->fx);  // its effect section, if any
        item.x = f(g.x);
        item.y = f(g.y);
        item.w = f(g.w);
        item.h = f(g.h);
        if (g.kind == Graphic::Kind::Image) {
            if (!g.block->image) {
                continue;
            }
            const Image& img = *g.block->image;
            double pw = 0.0;
            double ph = 0.0;
            fit(img.width(), img.height(), g.w * cell_px_w, g.h * cell_px_h, pw, ph);
            item.kind = proto::GraphicKind::Image;
            item.bitmap = image_bitmap(img, static_cast<int>(std::lround(pw)), static_cast<int>(std::lround(ph)));
            used.push_back(item.bitmap);
            items.push_back(std::move(item));
            continue;
        }
        if (!g.block->scene) {
            continue;
        }
        const Scene& scene = *g.block->scene;
        item.kind = proto::GraphicKind::Scene;
        item.scene_w = f(scene.width);
        item.scene_h = f(scene.height);
        item.background = scene.has_background ? pack(Rgba{scene.background.r, scene.background.g, scene.background.b, 255}) : 0;
        double pw = 0.0;
        double ph = 0.0;
        fit(scene.width, scene.height, g.w * cell_px_w, g.h * cell_px_h, pw, ph);
        const double px_per_unit = pw / std::max(1, scene.width);
        Rgba ink{220, 220, 220, 255};
        int r = 0;
        int gg = 0;
        int b = 0;
        if (color_to_rgb(g.ink, r, gg, b)) {
            ink = Rgba{static_cast<std::uint8_t>(r), static_cast<std::uint8_t>(gg), static_cast<std::uint8_t>(b), 255};
        }
        // The scene starts over each time its slide is entered; the viewer runs its clock.
        if (index == presenter_.index()) {
            item.scene_epoch = presenter_.scene_epoch();
        }
        item.scene_speed = presenter_.deck().still ? 0.0f : 1.0f;
        for (std::size_t ei = 0; ei < scene.elements.size(); ++ei) {
            const SceneElement& e = scene.elements[ei];
            if (e.kind == ShapeKind::Image && !e.image) {
                continue;
            }
            proto::ShapeInstance s;
            s.kind = static_cast<std::uint8_t>(e.kind);
            s.fx_group = ei < g.element_groups.size() ? g.element_groups[ei] : 0;
            s.color = pack(element_color(e, ink));
            s.color2 = pack(element_color2(e, ink));
            s.x = f(e.x);
            s.y = f(e.y);
            s.x2 = f(e.x2);
            s.y2 = f(e.y2);
            s.w = f(e.w);
            s.h = f(e.h);
            s.r = f(e.r);
            s.thickness = f(e.thickness);
            s.count = static_cast<float>(e.count);
            s.spacing = f(e.spacing);
            s.mark = f(e.mark);
            s.scale = f(e.scale);
            if (e.kind == ShapeKind::Image && e.image) {
                // Shown about this large (before any pulse / squash).
                s.bitmap = image_bitmap(*e.image, static_cast<int>(std::lround(e.w * px_per_unit)),
                                        static_cast<int>(std::lround(e.h * px_per_unit)));
            } else if (e.kind == ShapeKind::Text) {
                s.bitmap = text_bitmap(e);
            }
            if (s.bitmap != 0) {
                used.push_back(s.bitmap);
            }
            s.motion = shape_motion(e);
            if (presenter_.deck().still || (index == presenter_.index() && presenter_.revealed())) {
                s.motion.grow_axes = kGrowNone;  // shown as it ends up
            } else if (index == presenter_.index()) {
                s.motion.grow_delay += presenter_.scene_entry_time();  // grows once the slide is in
            }
            for (const Point& p : e.points) {
                s.points.push_back(f(p.x));
                s.points.push_back(f(p.y));
            }
            item.shapes.push_back(std::move(s));
        }
        items.push_back(std::move(item));
    }
    layer_bitmaps_[index] = std::move(used);
    std::string msg = proto::graphics(static_cast<std::uint16_t>(index), items);
    if (last != nullptr && *last == msg) {
        return;
    }
    send(msg);
    last_graphics_[index] = std::move(msg);
}

void GpuSession::rebuild() {
    const Deck& deck = presenter_.deck();
    const std::size_t n = deck.slides.size();
    // The viewer keeps showing what it has. Every slide is laid out again, but only what changed
    // is sent (the last_* caches and content-keyed bitmaps): after an edit, usually one slide,
    // which the viewer crossfades to its new look. Fonts are only sent again if the deck's font
    // families changed.
    proto::ReloadSpec reload;
    reload.slides = static_cast<std::uint16_t>(std::min<std::size_t>(n, 0xFFF0));
    send(proto::reload(reload));
    layer_sent_.assign(n, false);
    for (auto it = layer_bitmaps_.begin(); it != layer_bitmaps_.end();) {
        it = it->first >= static_cast<int>(n) ? layer_bitmaps_.erase(it) : std::next(it);
    }
    for (std::map<int, std::string>* cache : {&last_draw_, &last_graphics_, &last_backdrop_}) {
        for (auto it = cache->begin(); it != cache->end();) {
            it = it->first >= static_cast<int>(n) ? cache->erase(it) : std::next(it);
        }
    }
    sync_fonts();
    content_keys_.clear();  // keyed by the old deck's objects
    prune_bitmaps_ = true;
    std::vector<proto::TrackUpdate> tracks;
    stage_.reset(deck, view_, presenter_.index(), presenter_.now(), tracks);
    send_stage(tracks);
    needs_rebuild_ = false;
}

bool GpuSession::send_next_background() {
    const int n = static_cast<int>(layer_sent_.size());
    const int cur = presenter_.index();
    for (int d = 1; d < n; ++d) {
        for (int s = 0; s < 2; ++s) {
            const int i = s == 0 ? cur + d : cur - d;
            if (i < 0 || i >= n || layer_sent_[static_cast<std::size_t>(i)]) {
                continue;
            }
            // Slides the viewer is not on are shown fully built, as they look once presented.
            const Deck& deck = presenter_.deck();
            sync_fonts();
            const RichOutput out = render_rich(deck, i, rich_view(), deck.slides[static_cast<std::size_t>(i)].steps, 0.0,
                                               RichAnimation{}, *fonts_);
            send_slide(i, out);
            return true;
        }
    }
    return false;
}

void GpuSession::run(std::stop_token stop) {
    // Everything that moves is animated by the viewer at the display's rate. The server only looks
    // this often for news while something it decides is under way (frame animation flips, the end
    // of a text animation, auto-steps, toasts).
    constexpr int frame_ms = 16;
    bool backlog = true;  // background slides still to send
    char buf[16384];
    while (!stop.stop_requested() && !presenter_.quit_requested() && !closed_) {
        // A Ping read in the previous pass is answered after everything that pass produced: the
        // keys before it have had their effect.
        for (std::uint32_t id : pongs_) {
            send(proto::pong(id));
        }
        pongs_.clear();
        flush();  // what the previous pass produced, as one batch
        if (shutdown_ != nullptr && shutdown_->load()) {
            break;
        }
        const bool active = ready_ && (presenter_.needs_frame() || backlog || needs_rebuild_);
        pollfd pfd{};
        pfd.fd = fd_;
        pfd.events = POLLIN;
        int timeout = active ? (backlog && !presenter_.needs_frame() ? 0 : frame_ms) : 250;
        const double auto_wait = ready_ ? presenter_.seconds_to_auto_step() : -1.0;
        if (auto_wait >= 0.0) {
            timeout = std::min(timeout, static_cast<int>(std::ceil(auto_wait * 1000.0)));
        }
        if (ready_ && !left_slides_.empty()) {
            const double left_wait = std::max(0.0, left_redraw_at_ - presenter_.now());
            timeout = std::min(timeout, static_cast<int>(std::ceil(left_wait * 1000.0)));
        }
        const double wake = ready_ ? presenter_.seconds_to_wake() : -1.0;
        if (wake >= 0.0) {
            timeout = std::min(timeout, static_cast<int>(std::ceil(wake * 1000.0)));
        }
        if (shared_ != nullptr && ready_) {
            timeout = std::min(timeout, 40);  // another viewer may move: follow it promptly
        }
        const int r = ::poll(&pfd, 1, timeout);
        if (r < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        if (r > 0) {
            if ((pfd.revents & POLLIN) != 0) {
                const ssize_t n = ::read(fd_, buf, sizeof buf);
                if (n <= 0) {
                    break;
                }
                reader_.feed(buf, static_cast<std::size_t>(n));
                proto::MsgType type{};
                std::string payload;
                bool error = false;
                while (!closed_ && reader_.next(type, payload, error)) {
                    handle_message(type, payload);
                }
                if (error) {
                    log_message("viewer: malformed message stream");
                    break;
                }
            } else if ((pfd.revents & (POLLHUP | POLLERR | POLLNVAL)) != 0) {
                break;
            }
        }
        if (!ready_) {
            continue;
        }
        if (presenter_.refresh_deck()) {
            needs_rebuild_ = true;
        }
        if (presenter_.take_repaint()) {
            needs_rebuild_ = true;
        }
        if (presenter_.quit_requested() || closed_) {
            break;
        }
        presenter_.tick();
        sync_position();
        Navigation nav;
        const bool navigated = presenter_.take_navigation(nav);
        if (needs_rebuild_) {
            rebuild();
            backlog = true;
        } else if (navigated) {
            std::vector<proto::TrackUpdate> tracks;
            const bool in_overview = stage_.overview();
            stage_.navigate(nav, presenter_.now(), tracks);
            send_stage(tracks);
            if (nav.from != nav.to && nav.from >= 0 && nav.from < presenter_.slide_count()) {
                left_slides_.push_back(nav.from);
                left_redraw_at_ = presenter_.now() + nav.duration + 0.05;
            }
            proto::TransitionSpec spec;
            if (!nav.cut && !in_overview && nav.duration > 0.0 && flat_kind(nav.kind, spec.kind) && nav.from >= 0 &&
                nav.from < presenter_.slide_count()) {
                spec.from = static_cast<std::uint16_t>(nav.from);
                spec.to = static_cast<std::uint16_t>(nav.to);
                spec.duration = static_cast<float>(nav.duration);
                spec.reverse = nav.reverse;
                spec.at = static_cast<float>(nav.retrace ? nav.at : 0.0);
                // The same seed as the forward transition it undoes (dissolve patterns match).
                spec.seed = nav.reverse ? static_cast<std::uint32_t>(nav.from * 7919 + nav.to)
                                        : static_cast<std::uint32_t>(nav.to * 7919 + nav.from);
                pending_transition_ = proto::transition(spec);  // sent once the target layer is
            }
        }
        if (presenter_.paused() != pause_sent_) {
            pause_sent_ = presenter_.paused();
            send(proto::pause(pause_sent_));  // the viewer settles its own clocks
        }
        // The overview names the selected slide at the bottom of the window.
        const std::u32string caption =
            stage_.overview() ? presenter_.slide_label(stage_.selected()) : std::u32string{};
        if (caption != caption_) {
            caption_ = caption;
            presenter_.set_caption(caption);
            send_overlays();
        }
        const bool current_missing =
            presenter_.slide_count() > 0 && !layer_sent_[static_cast<std::size_t>(presenter_.index())];
        if (presenter_.needs_frame() || current_missing) {
            sync_fonts();
            const RichOutput out = presenter_.compose_rich(rich_view(), *fonts_);
            if (presenter_.slide_count() > 0) {
                send_slide(presenter_.index(), out);
                const int morph = presenter_.morph_from();
                if (morph != morph_layer_ && morph_layer_ >= 0 && morph_layer_ < presenter_.slide_count()) {
                    // The morph is over (or another began): that slide's own content again.
                    const Deck& deck = presenter_.deck();
                    send_draw(morph_layer_, render_rich(deck, morph_layer_, rich_view(),
                                                        deck.slides[static_cast<std::size_t>(morph_layer_)].steps, 0.0,
                                                        RichAnimation{}, *fonts_)
                                                .list);
                }
                if (morph >= 0 && morph < presenter_.slide_count()) {
                    send_draw(morph, out.list);  // the same content over its own background
                }
                morph_layer_ = morph;
            } else {
                send_draw(0, out.list);
            }
            send_overlays();
        }
        if (!left_slides_.empty() && presenter_.now() >= left_redraw_at_) {
            const Deck& deck = presenter_.deck();
            for (std::size_t k = 0; k < left_slides_.size(); ++k) {
                const int i = left_slides_[k];
                bool seen = false;  // left more than once: once is enough
                for (std::size_t m = 0; m < k; ++m) {
                    seen = seen || left_slides_[m] == i;
                }
                if (seen || i == presenter_.index() || i == morph_layer_ || i >= presenter_.slide_count()) {
                    continue;
                }
                sync_fonts();
                send_slide(i, render_rich(deck, i, rich_view(), deck.slides[static_cast<std::size_t>(i)].steps, 0.0,
                                          RichAnimation{}, *fonts_));
            }
            left_slides_.clear();
        }
        int tuned = -1;
        if (presenter_.take_params_changed(tuned)) {
            send_backdrop(tuned);  // a bound key changed an effect property
        }
        if (!pending_transition_.empty()) {
            send(pending_transition_);
            pending_transition_.clear();
        }
        if (backlog) {
            // What can be seen goes out first, as its own batch: the slides off screen (and the
            // large fonts some of them need) must not hold it up.
            flush();
            backlog = send_next_background();
        }
        if (!backlog && prune_bitmaps_) {
            prune_bitmaps_ = false;  // every slide has been sent since the reload
            prune_bitmaps();
        }
    }
    if (presenter_.quit_requested() && !closed_) {
        send(proto::message(proto::MsgType::Bye, {}));
    }
    flush();
}

}  // namespace mds
