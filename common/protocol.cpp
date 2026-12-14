#include "protocol.hpp"

#include <algorithm>
#include <bit>
#include <cstring>

#include <zlib.h>

namespace mds::proto {

namespace {

// Each *_fields template lists a structure's fields once: with a Writer it writes them, with a
// Reader it reads into them (protocol.hpp). Checks on what was read follow in the parse_*.

// A count of `v`'s elements as a u8, u16 or u32 (by `max`); reading, `v` gets that many.
template <class IO, class V>
std::uint32_t count_fields(IO& io, V& v, std::uint32_t max) {
    std::uint32_t n = static_cast<std::uint32_t>(std::min<std::size_t>(v.size(), max));
    if (max <= 0xFFu) {
        io.v8(n);
    } else if (max <= 0xFFFFu) {
        io.v16(n);
    } else {
        io.v32(n);
    }
    io.sized(v, n);
    return static_cast<std::uint32_t>(std::min<std::size_t>(n, v.size()));
}

template <class IO, class S>
void view_size_fields(IO& io, S& s) {
    io.v16(s.view_w);
    io.v16(s.view_h);
    io.v16(s.text_px);
}

bool read_view_size(Reader& r, ViewSize& s) {
    ViewSize v;
    view_size_fields(r, v);
    if (!r.ok() || v.view_w < 1 || v.view_h < 1 || v.text_px < 1) {
        return false;
    }
    s = v;
    return true;
}

}  // namespace

void Writer::u16(std::uint32_t v) {
    u8(v);
    u8(v >> 8);
}

void Writer::u32(std::uint32_t v) {
    u16(v & 0xFFFF);
    u16(v >> 16);
}

void Writer::f32(double v) {
    u32(std::bit_cast<std::uint32_t>(static_cast<float>(v)));
}

std::uint32_t Reader::u8() {
    if (pos_ + 1 > data_.size()) {
        ok_ = false;
        return 0;
    }
    return static_cast<unsigned char>(data_[pos_++]);
}

std::uint32_t Reader::u16() {
    const std::uint32_t lo = u8();
    const std::uint32_t hi = u8();
    return lo | (hi << 8);
}

std::uint32_t Reader::u32() {
    const std::uint32_t lo = u16();
    const std::uint32_t hi = u16();
    return lo | (hi << 16);
}

double Reader::f32() {
    return static_cast<double>(std::bit_cast<float>(u32()));
}

std::string_view Reader::rest() {
    const std::string_view r = data_.substr(pos_);
    pos_ = data_.size();
    return r;
}

std::string_view Reader::take(std::size_t n) {
    if (n > remaining()) {
        ok_ = false;
        pos_ = data_.size();
        return {};
    }
    const std::string_view r = data_.substr(pos_, n);
    pos_ += n;
    return r;
}

std::string message(MsgType type, std::string_view payload) {
    Writer w;
    w.u32(static_cast<std::uint32_t>(payload.size() + 1));
    w.u8(static_cast<std::uint32_t>(type));
    w.bytes(payload);
    return std::move(w.data());
}

bool MessageReader::next(MsgType& type, std::string& payload, bool& error) {
    error = false;
    if (buf_.size() - pos_ < 4) {
        return false;
    }
    Reader r(std::string_view(buf_).substr(pos_, 4));
    const std::uint32_t len = r.u32();
    if (len < 1 || len > kMaxMessage) {
        error = true;
        return false;
    }
    if (buf_.size() - pos_ < 4 + static_cast<std::size_t>(len)) {
        return false;
    }
    type = static_cast<MsgType>(static_cast<unsigned char>(buf_[pos_ + 4]));
    payload.assign(buf_, pos_ + 5, len - 1);
    pos_ += 4 + len;
    if (pos_ == buf_.size()) {
        buf_.clear();
        pos_ = 0;
    } else if (pos_ > 1u << 20) {
        buf_.erase(0, pos_);
        pos_ = 0;
    }
    return true;
}

std::string hello(const ViewSize& size) {
    Writer w;
    w.u32(kMagic);
    w.u16(kVersion);
    view_size_fields(w, size);
    return message(MsgType::Hello, w.data());
}

std::string resize(const ViewSize& size) {
    Writer w;
    view_size_fields(w, size);
    return message(MsgType::Resize, w.data());
}

std::string key(const KeyEvent& ev) {
    Writer w;
    w.u8(static_cast<std::uint32_t>(ev.code));
    w.u32(static_cast<std::uint32_t>(ev.ch));
    return message(MsgType::Key, w.data());
}

bool parse_hello(std::string_view payload, ViewSize& size) {
    Reader r(payload);
    if (r.u32() != kMagic || r.u16() != kVersion) {
        return false;
    }
    return read_view_size(r, size);
}

bool parse_view_size(std::string_view payload, ViewSize& size) {
    Reader r(payload);
    return read_view_size(r, size);
}

std::string ping(std::uint32_t id) {
    Writer w;
    w.u32(id);
    return message(MsgType::Ping, w.data());
}

std::string pong(std::uint32_t id) {
    Writer w;
    w.u32(id);
    return message(MsgType::Pong, w.data());
}

std::string pause(bool paused) {
    Writer w;
    w.u8(paused ? 1 : 0);
    return message(MsgType::Pause, w.data());
}

bool parse_pause(std::string_view payload, bool& paused) {
    Reader r(payload);
    const std::uint32_t v = r.u8();
    paused = v != 0;
    return r.ok() && r.remaining() == 0 && v <= 1;
}

bool parse_ping_id(std::string_view payload, std::uint32_t& id) {
    Reader r(payload);
    id = r.u32();
    return r.ok();
}

bool parse_key(std::string_view payload, KeyEvent& ev) {
    Reader r(payload);
    const std::uint32_t code = r.u8();
    const std::uint32_t ch = r.u32();
    if (!r.ok() || code > static_cast<std::uint32_t>(KeyCode::Interrupt)) {
        return false;
    }
    ev = KeyEvent{};
    ev.code = static_cast<KeyCode>(code);
    ev.ch = static_cast<char32_t>(ch);
    return true;
}

std::string welcome(std::u32string_view title) {
    Writer w;
    w.u16(kVersion);
    w.bytes(utf8_encode(title));
    return message(MsgType::Welcome, w.data());
}

bool parse_welcome(std::string_view payload, std::string& title) {
    Reader r(payload);
    if (r.u16() != kVersion || !r.ok()) {
        return false;
    }
    title = std::string(r.rest());
    return true;
}

template <class IO, class V>
void vec3_fields(IO& io, V& v) {
    io.vf(v.x);
    io.vf(v.y);
    io.vf(v.z);
}

template <class IO, class P>
void pose_fields(IO& io, P& p) {
    vec3_fields(io, p.position);
    io.vf(p.rotation.x);
    io.vf(p.rotation.y);
    io.vf(p.rotation.z);
    io.vf(p.rotation.w);
    io.vf(p.width);
    io.vf(p.height);
    io.vf(p.opacity);
}

template <class IO, class T>
void track_fields(IO& io, T& t) {
    io.v16(t.id);
    const std::uint32_t n = count_fields(io, t.motions, 0xFF);
    for (std::uint32_t k = 0; k < n && io.ok(); ++k) {
        auto& m = t.motions[k];
        io.vf(m.start);
        io.vf(m.duration);
        io.v8(m.ease);
        io.v8(m.path);
        pose_fields(io, m.from);
        pose_fields(io, m.to);
        vec3_fields(io, m.aux);
        vec3_fields(io, m.axis);
        io.vf(m.angle);
    }
}

std::string stage(const std::vector<TrackUpdate>& tracks) {
    Writer w;
    const std::uint32_t n = count_fields(w, tracks, 0xFFFF);
    for (std::uint32_t i = 0; i < n; ++i) {
        track_fields(w, tracks[i]);
    }
    return message(MsgType::Stage, w.data());
}

bool parse_stage(std::string_view payload, std::vector<TrackUpdate>& tracks) {
    Reader r(payload);
    tracks.clear();
    const std::uint32_t n = count_fields(r, tracks, 0xFFFF);
    for (std::uint32_t i = 0; i < n && r.ok(); ++i) {
        track_fields(r, tracks[i]);
        for (Motion& m : tracks[i].motions) {
            m.duration = std::max(0.0, m.duration);
            m.ease = static_cast<MotionEase>(std::min<std::uint32_t>(static_cast<std::uint32_t>(m.ease), 3));
            m.path = static_cast<PathKind>(std::min<std::uint32_t>(static_cast<std::uint32_t>(m.path), 2));
            m.from.rotation = quat_normalized(m.from.rotation);
            m.to.rotation = quat_normalized(m.to.rotation);
        }
    }
    return r.ok() && r.remaining() == 0;
}

namespace {

std::string deflate(std::string_view raw, int level = 6) {
    uLongf bound = compressBound(static_cast<uLong>(raw.size()));
    std::string out(bound, '\0');
    if (compress2(reinterpret_cast<Bytef*>(out.data()), &bound, reinterpret_cast<const Bytef*>(raw.data()),
                  static_cast<uLong>(raw.size()), level) != Z_OK) {
        return {};
    }
    out.resize(bound);
    return out;
}

bool inflate(std::string_view data, std::size_t raw_size, std::string& out) {
    out.resize(raw_size);
    uLongf len = static_cast<uLongf>(raw_size);
    return uncompress(reinterpret_cast<Bytef*>(out.data()), &len, reinterpret_cast<const Bytef*>(data.data()),
                      static_cast<uLong>(data.size())) == Z_OK &&
           len == raw_size;
}

template <class IO, class M>
void motion_fields(IO& io, M& m) {
    for (auto& v : m.rest) {
        io.vf(v);
    }
    io.vf(m.x);
    io.vf(m.y);
    io.v8(m.has_pivot);
    io.vf(m.pivot_x);
    io.vf(m.pivot_y);
    io.vf(m.angle);
    io.vf(m.spin);
    io.v8(m.swinging);
    io.vf(m.swing_from);
    io.vf(m.swing_to);
    io.vf(m.vx);
    io.vf(m.vy);
    io.v8(m.has_wrap);
    io.vf(m.wrap_from);
    io.vf(m.wrap_to);
    std::uint32_t n = static_cast<std::uint32_t>(std::min<std::size_t>(m.path.size(), 0xFFFF));
    io.v16(n);
    io.sized(m.path, n);
    for (std::uint32_t i = 0; i < n && io.ok(); ++i) {
        io.vf(m.path[i].x);
        io.vf(m.path[i].y);
    }
    io.v8(m.mode);
    io.v8(m.ease);
    io.vf(m.period);
    io.vf(m.delay);
    io.vf(m.phase);
    io.vf(m.jump);
    io.vf(m.squash);
    io.vf(m.pulse);
    io.vf(m.orbit);
    io.vf(m.wave);
    io.vf(m.shake);
    io.v8(m.fading);
    io.vf(m.fade_min);
    io.vf(m.hue);
    io.vf(m.belt_speed);
    io.v8(m.grow_axes);
    io.vf(m.grow_x);
    io.vf(m.grow_y);
    io.vf(m.grow_time);
    io.vf(m.grow_delay);
}

template <class IO, class S>
void shape_fields(IO& io, S& s) {
    io.v8(s.kind);
    io.v32(s.color);
    io.v32(s.color2);
    io.vf(s.x);
    io.vf(s.y);
    io.vf(s.x2);
    io.vf(s.y2);
    io.vf(s.w);
    io.vf(s.h);
    io.vf(s.r);
    io.vf(s.thickness);
    io.vf(s.count);
    io.vf(s.spacing);
    io.vf(s.mark);
    io.vf(s.scale);
    io.v32(s.bitmap);
    io.v8(s.fx_group);
    motion_fields(io, s.motion);
    std::uint32_t pairs = static_cast<std::uint32_t>(std::min<std::size_t>(s.points.size() / 2, 0xFFFF));
    io.v16(pairs);
    io.sized(s.points, pairs * 2);
    for (std::uint32_t i = 0; i < pairs * 2 && io.ok(); ++i) {
        io.vf(s.points[i]);
    }
}

}  // namespace

std::string bitmap(std::uint32_t id, int width, int height, const std::vector<std::uint8_t>& rgba) {
    const std::string raw(reinterpret_cast<const char*>(rgba.data()), rgba.size());
    Writer w;
    w.u32(id);
    w.u16(static_cast<std::uint32_t>(width));
    w.u16(static_cast<std::uint32_t>(height));
    w.u32(static_cast<std::uint32_t>(raw.size()));
    w.bytes(deflate(raw));
    return message(MsgType::Bitmap, w.data());
}

bool parse_bitmap(std::string_view payload, std::uint32_t& id, int& width, int& height, std::vector<std::uint8_t>& rgba) {
    Reader r(payload);
    id = r.u32();
    width = static_cast<int>(r.u16());
    height = static_cast<int>(r.u16());
    const std::uint32_t raw_size = r.u32();
    if (!r.ok() || width < 1 || height < 1 ||
        static_cast<std::size_t>(raw_size) != static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4) {
        return false;
    }
    std::string raw;
    if (!inflate(r.rest(), raw_size, raw)) {
        return false;
    }
    rgba.assign(raw.begin(), raw.end());
    return true;
}

// One op. Flags in the kind byte: 0x80 a timeline follows, 0x40 a u16 pulse group follows, 0x20
// the op is part of the crawl, 0x10 a u8 marquee index follows, 0x08 a u8 effect section follows.
// False for an op of no known kind.
template <class IO, class O>
bool op_fields(IO& io, O& op) {
    std::uint32_t kind = static_cast<std::uint32_t>(op.kind) | (op.animated ? 0x80u : 0u) |
                         (op.pulse != 0 ? 0x40u : 0u) | (op.crawl ? 0x20u : 0u) | (op.marquee != 0 ? 0x10u : 0u) |
                         (op.fx_group != 0 ? 0x08u : 0u);
    io.v8(kind);
    if constexpr (IO::kReading) {
        op.animated = (kind & 0x80u) != 0;
        op.crawl = (kind & 0x20u) != 0;
        op.kind = static_cast<OpKind>(kind & 0x07u);
    }
    if ((kind & 0x08u) != 0) {
        io.v8(op.fx_group);
    }
    if ((kind & 0x10u) != 0) {
        io.v8(op.marquee);
    }
    if ((kind & 0x40u) != 0) {
        std::uint32_t pulse = std::min<std::uint32_t>(op.pulse, 0xFFFFu);
        io.v16(pulse);
        if constexpr (IO::kReading) {
            op.pulse = pulse;
        }
    }
    if (op.animated) {
        io.vf(op.anim.delay);
        io.vf(op.anim.duration);
        io.vf(op.anim.dx);
        io.vf(op.anim.dy);
        io.vf(op.anim.alpha_from);
        io.vf(op.anim.alpha_rate);
        io.vf(op.anim.flash_at);
        io.vf(op.anim.flash_w);
        io.vf(op.anim.noise_until);
        io.vf(op.anim.w_from);
        io.vf(op.anim.alpha_to);
        io.vf(op.anim.scale_from);
        io.vf(op.anim.h_from);
        io.v8(op.anim.ease);
    }
    if (op.kind == OpKind::Rect) {
        io.vf(op.x);
        io.vf(op.y);
        io.vf(op.w);
        io.vf(op.h);
        io.vf(op.radius);
        io.v32(op.fill);
        io.v32(op.stroke);
        io.vf(op.stroke_w);
        return true;
    }
    if (op.kind != OpKind::Text) {
        return false;
    }
    io.v8(op.font);
    io.vf(op.size);
    io.v32(op.color);
    io.vf(op.x);
    io.vf(op.y);
    io.vf(op.w);
    io.v8(op.deco);
    const std::uint32_t len = count_fields(io, op.text, 0xFFFF);
    io.sized(op.xs, len);
    for (std::uint32_t i = 0; i < len && io.ok(); ++i) {
        io.v32(op.text[i]);
        if constexpr (IO::kReading) {
            io.vf(op.xs[i]);
        } else {
            io.vf(i < op.xs.size() ? op.xs[i] : 0.0f);
        }
    }
    return true;
}

template <class IO, class L>
bool draw_list_fields(IO& io, L& list) {
    io.vf(list.width);
    io.vf(list.height);
    io.v32(list.clear);
    io.v32(list.chrome_from);
    io.vf(list.anim_time);
    io.v32(list.anim_serial);
    io.vf(list.pulse_period);
    io.vf(list.pulse_amount);
    io.vf(list.crawl_speed);
    io.vf(list.crawl_tilt);
    io.v8(list.crawl_loop);
    std::uint32_t n = count_fields(io, list.marquees, 0xFF);
    for (std::uint32_t i = 0; i < n && io.ok(); ++i) {
        io.vf(list.marquees[i].speed);
        io.vf(list.marquees[i].period);
    }
    n = count_fields(io, list.fx_groups, 0xFF);
    for (std::uint32_t i = 0; i < n && io.ok(); ++i) {
        auto& g = list.fx_groups[i];
        io.v16(g.effects);
        io.vf(g.intensity);
        io.vf(g.speed);
        for (auto& p : g.params) {
            io.vf(p);
        }
    }
    n = count_fields(io, list.ops, 0xFFFFFFFFu);
    for (std::uint32_t k = 0; k < n && io.ok(); ++k) {
        if (!op_fields(io, list.ops[k])) {
            return false;
        }
    }
    return io.ok();
}

std::string draw(std::uint16_t layer, const DrawList& list) {
    Writer body;
    draw_list_fields(body, list);
    Writer w;
    w.u16(layer);
    w.u32(static_cast<std::uint32_t>(body.data().size()));
    w.bytes(deflate(body.data()));
    return message(MsgType::Draw, w.data());
}

bool parse_draw(std::string_view payload, std::uint16_t& layer, DrawList& list) {
    Reader head(payload);
    layer = static_cast<std::uint16_t>(head.u16());
    const std::uint32_t raw_size = head.u32();
    std::string raw;
    if (!head.ok() || raw_size > kMaxMessage || !inflate(head.rest(), raw_size, raw)) {
        return false;
    }
    Reader r(raw);
    list = DrawList{};
    if (!draw_list_fields(r, list) || r.remaining() != 0) {
        return false;
    }
    for (const Marquee& m : list.marquees) {
        if (!(m.period > 0.0f)) {
            return false;
        }
    }
    for (const DrawOp& op : list.ops) {
        if (op.fx_group > list.fx_groups.size() || op.marquee > list.marquees.size() ||
            static_cast<std::uint32_t>(op.anim.ease) > 3 || !(op.anim.scale_from > 0.0f)) {
            return false;
        }
    }
    return true;
}

std::string font(std::uint8_t id, std::uint8_t flags, std::string_view family, int face_index, std::string_view file_bytes) {
    return font_precompressed(id, flags, family, face_index, file_bytes.size(),
                              file_bytes.empty() ? std::string() : deflate_font_file(file_bytes));
}

std::string deflate_font_file(std::string_view file_bytes) {
    // The fastest level: font files shrink nearly as much as at the default level (colour emoji
    // fonts hardly at all), in a fraction of the time a viewer would otherwise wait for its
    // first slide.
    return deflate(file_bytes, 1);
}

std::string font_precompressed(std::uint8_t id, std::uint8_t flags, std::string_view family, int face_index,
                               std::size_t raw_size, std::string_view compressed) {
    Writer w;
    w.u8(id);
    w.u8(flags);
    w.u16(static_cast<std::uint32_t>(std::min<std::size_t>(family.size(), 1000)));
    w.bytes(family.substr(0, 1000));
    w.u16(static_cast<std::uint32_t>(std::max(0, face_index)));
    w.u32(static_cast<std::uint32_t>(compressed.empty() ? 0 : raw_size));
    if (!compressed.empty()) {
        w.bytes(compressed);
    }
    return message(MsgType::Font, w.data());
}

bool parse_font(std::string_view payload, std::uint8_t& id, std::uint8_t& flags, std::string& family, int& face_index,
                std::string& file_bytes) {
    Reader r(payload);
    id = static_cast<std::uint8_t>(r.u8());
    flags = static_cast<std::uint8_t>(r.u8());
    const std::uint32_t flen = r.u16();
    family = std::string(r.take(flen));
    face_index = static_cast<int>(r.u16());
    const std::uint32_t raw_size = r.u32();
    if (!r.ok() || raw_size > kMaxMessage) {
        return false;
    }
    file_bytes.clear();
    if (raw_size == 0) {
        return r.remaining() == 0;
    }
    return inflate(r.rest(), raw_size, file_bytes);
}

template <class IO, class T>
void transition_fields(IO& io, T& spec) {
    io.v16(spec.from);
    io.v16(spec.to);
    io.v8(spec.kind);
    io.vf(spec.duration);
    io.v32(spec.seed);
    io.v8(spec.reverse);
    io.vf(spec.at);
}

std::string transition(const TransitionSpec& spec) {
    Writer w;
    transition_fields(w, spec);
    return message(MsgType::Transition, w.data());
}

bool parse_transition(std::string_view payload, TransitionSpec& spec) {
    Reader r(payload);
    transition_fields(r, spec);
    const std::uint32_t kind = static_cast<std::uint32_t>(spec.kind);
    return r.ok() && r.remaining() == 0 && kind >= 1 && kind <= static_cast<std::uint32_t>(FlatTransition::ZoomOut);
}

std::string reload(const ReloadSpec& spec) {
    Writer w;
    w.u16(spec.slides);
    w.f32(spec.fade);
    return message(MsgType::Reload, w.data());
}

std::string forget(const std::vector<std::uint32_t>& bitmaps) {
    Writer w;
    w.u32(static_cast<std::uint32_t>(bitmaps.size()));
    for (std::uint32_t id : bitmaps) {
        w.u32(id);
    }
    return message(MsgType::Forget, w.data());
}

bool parse_forget(std::string_view payload, std::vector<std::uint32_t>& bitmaps) {
    Reader r(payload);
    const std::uint32_t n = r.u32();
    if (!r.ok() || n > r.remaining() / 4) {
        return false;
    }
    bitmaps.clear();
    for (std::uint32_t i = 0; i < n; ++i) {
        bitmaps.push_back(r.u32());
    }
    return r.ok() && r.remaining() == 0;
}

bool parse_reload(std::string_view payload, ReloadSpec& spec) {
    Reader r(payload);
    spec.slides = static_cast<std::uint16_t>(r.u16());
    spec.fade = static_cast<float>(r.f32());
    return r.ok() && r.remaining() == 0 && spec.fade >= 0.0f && spec.fade <= 10.0f;
}

template <class IO, class B>
void backdrop_fields(IO& io, B& spec) {
    io.v8(spec.effect);
    io.vi32(spec.key);
    for (auto& c : spec.rgb) {
        io.v8(c[0]);
        io.v8(c[1]);
        io.v8(c[2]);
    }
    io.vf(spec.speed);
    io.vf(spec.scale);
    io.vf(spec.intensity);
    io.v16(spec.effects);
    io.vf(spec.fx_intensity);
    io.vf(spec.fx_speed);
    for (auto& p : spec.params) {
        io.vf(p);
    }
}

std::string backdrop(std::uint16_t layer, const BackdropSpec& spec) {
    Writer w;
    w.u16(layer);
    backdrop_fields(w, spec);
    return message(MsgType::Backdrop, w.data());
}

bool parse_backdrop(std::string_view payload, std::uint16_t& layer, BackdropSpec& spec) {
    Reader r(payload);
    layer = static_cast<std::uint16_t>(r.u16());
    backdrop_fields(r, spec);
    return r.ok() && r.remaining() == 0;
}

template <class IO, class G>
void graphic_fields(IO& io, G& g) {
    io.v8(g.kind);
    io.v8(g.fx_group);
    io.vf(g.x);
    io.vf(g.y);
    io.vf(g.w);
    io.vf(g.h);
    io.v32(g.bitmap);
    io.vf(g.scene_w);
    io.vf(g.scene_h);
    io.v32(g.background);
    const std::uint32_t n = count_fields(io, g.shapes, 0xFFFF);
    for (std::uint32_t k = 0; k < n && io.ok(); ++k) {
        shape_fields(io, g.shapes[k]);
    }
    io.v32(g.scene_epoch);
    io.vf(g.scene_speed);
}

std::string graphics(std::uint16_t layer, const std::vector<GraphicItem>& items) {
    Writer w;
    w.u16(layer);
    const std::uint32_t n = count_fields(w, items, 0xFFFF);
    for (std::uint32_t i = 0; i < n; ++i) {
        graphic_fields(w, items[i]);
    }
    return message(MsgType::Graphics, w.data());
}

bool parse_graphics(std::string_view payload, std::uint16_t& layer, std::vector<GraphicItem>& items) {
    Reader r(payload);
    layer = static_cast<std::uint16_t>(r.u16());
    items.clear();
    const std::uint32_t n = count_fields(r, items, 0xFFFF);
    for (std::uint32_t i = 0; i < n && r.ok(); ++i) {
        graphic_fields(r, items[i]);
        if (items[i].kind != GraphicKind::Scene) {
            items[i].kind = GraphicKind::Image;
        }
    }
    return r.ok() && r.remaining() == 0;
}

}  // namespace mds::proto
