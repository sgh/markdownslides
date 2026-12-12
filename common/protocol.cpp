#include "protocol.hpp"

#include <algorithm>
#include <bit>
#include <cstring>

#include <zlib.h>

namespace ts::proto {

namespace {

constexpr std::uint32_t kFlagFull = 1;
constexpr std::uint32_t kFlagCompressed = 2;
constexpr std::size_t kCellBytes = 13;
constexpr std::size_t kCompressThreshold = 512;
constexpr int kMaxGrid = 4096;

void put_cell(Writer& w, const Cell& c) {
    w.u32(static_cast<std::uint32_t>(c.ch));
    w.i32(c.style.fg);
    w.i32(c.style.bg);
    w.u8(c.style.attr);
}

void put_view_size(Writer& w, const ViewSize& s) {
    w.u16(static_cast<std::uint32_t>(s.cols));
    w.u16(static_cast<std::uint32_t>(s.rows));
    w.u16(static_cast<std::uint32_t>(s.cell_w));
    w.u16(static_cast<std::uint32_t>(s.cell_h));
    w.u16(static_cast<std::uint32_t>(s.view_w));
    w.u16(static_cast<std::uint32_t>(s.view_h));
}

bool read_view_size(Reader& r, ViewSize& s) {
    ViewSize v;
    v.cols = static_cast<int>(r.u16());
    v.rows = static_cast<int>(r.u16());
    v.cell_w = static_cast<int>(r.u16());
    v.cell_h = static_cast<int>(r.u16());
    v.view_w = static_cast<int>(r.u16());
    v.view_h = static_cast<int>(r.u16());
    if (!r.ok() || v.cols < 1 || v.rows < 1 || v.cell_w < 1 || v.cell_h < 1 || v.view_w < 1 || v.view_h < 1) {
        return false;
    }
    s = v;
    return true;
}

void put_run(Writer& w, const Canvas& frame, int y, int x0, int x1) {
    w.u16(static_cast<std::uint32_t>(y));
    w.u16(static_cast<std::uint32_t>(x0));
    w.u16(static_cast<std::uint32_t>(x1 - x0));
    for (int x = x0; x < x1; ++x) {
        put_cell(w, frame.at(x, y));
    }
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

void Writer::vec3(Vec3 v) {
    f32(v.x);
    f32(v.y);
    f32(v.z);
}

void Writer::pose(const Pose& p) {
    vec3(p.position);
    f32(p.rotation.x);
    f32(p.rotation.y);
    f32(p.rotation.z);
    f32(p.rotation.w);
    f32(p.width);
    f32(p.height);
    f32(p.opacity);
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

Vec3 Reader::vec3() {
    Vec3 v;
    v.x = f32();
    v.y = f32();
    v.z = f32();
    return v;
}

Pose Reader::pose() {
    Pose p;
    p.position = vec3();
    p.rotation.x = f32();
    p.rotation.y = f32();
    p.rotation.z = f32();
    p.rotation.w = f32();
    p.rotation = quat_normalized(p.rotation);
    p.width = f32();
    p.height = f32();
    p.opacity = f32();
    return p;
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
    put_view_size(w, size);
    return message(MsgType::Hello, w.data());
}

std::string resize(const ViewSize& size) {
    Writer w;
    put_view_size(w, size);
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
    if (!r.ok() || code > static_cast<std::uint32_t>(KeyCode::Interrupt)) {  // SizeReport is internal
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

std::string stage(const std::vector<TrackUpdate>& tracks) {
    Writer w;
    w.u16(static_cast<std::uint32_t>(tracks.size()));
    for (const TrackUpdate& t : tracks) {
        w.u16(t.id);
        w.u8(static_cast<std::uint32_t>(t.motions.size()));
        for (const Motion& m : t.motions) {
            w.f32(m.start);
            w.f32(m.duration);
            w.u8(static_cast<std::uint32_t>(m.ease));
            w.u8(static_cast<std::uint32_t>(m.path));
            w.pose(m.from);
            w.pose(m.to);
            w.vec3(m.aux);
            w.vec3(m.axis);
            w.f32(m.angle);
        }
    }
    return message(MsgType::Stage, w.data());
}

bool parse_stage(std::string_view payload, std::vector<TrackUpdate>& tracks) {
    Reader r(payload);
    const std::uint32_t count = r.u16();
    tracks.clear();
    for (std::uint32_t i = 0; i < count && r.ok(); ++i) {
        TrackUpdate t;
        t.id = static_cast<std::uint16_t>(r.u16());
        const std::uint32_t n = r.u8();
        for (std::uint32_t k = 0; k < n && r.ok(); ++k) {
            Motion m;
            m.start = r.f32();
            m.duration = std::max(0.0, r.f32());
            m.ease = static_cast<MotionEase>(std::min<std::uint32_t>(r.u8(), 3));
            m.path = static_cast<PathKind>(std::min<std::uint32_t>(r.u8(), 2));
            m.from = r.pose();
            m.to = r.pose();
            m.aux = r.vec3();
            m.axis = r.vec3();
            m.angle = r.f32();
            t.motions.push_back(m);
        }
        tracks.push_back(std::move(t));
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

void put_shape(Writer& w, const ShapeInstance& s) {
    w.u8(s.kind);
    w.u32(s.color);
    w.u32(s.color2);
    const float geometry[] = {s.x, s.y, s.x2, s.y2, s.w, s.h, s.r, s.thickness, s.count, s.spacing, s.mark,
                              s.belt_offset, s.scale};
    for (float f : geometry) {
        w.f32(f);
    }
    w.u32(s.bitmap);
    const float pose[] = {s.dx, s.dy, s.cos_a, s.sin_a, s.pivot_x, s.pivot_y, s.sx, s.sy, s.anchor_x, s.anchor_y,
                          s.alpha, s.hue};
    for (float f : pose) {
        w.f32(f);
    }
    for (int i = 0; i < 4; ++i) {
        w.f32(s.clip[i]);
    }
    for (int i = 0; i < 4; ++i) {
        w.f32(s.bounds[i]);
    }
    w.u16(static_cast<std::uint32_t>(s.points.size() / 2));
    for (float f : s.points) {
        w.f32(f);
    }
}

void read_shape(Reader& r, ShapeInstance& s) {
    s.kind = static_cast<std::uint8_t>(r.u8());
    s.color = r.u32();
    s.color2 = r.u32();
    float* geometry[] = {&s.x, &s.y, &s.x2, &s.y2, &s.w, &s.h, &s.r, &s.thickness, &s.count, &s.spacing, &s.mark,
                         &s.belt_offset, &s.scale};
    for (float* f : geometry) {
        *f = static_cast<float>(r.f32());
    }
    s.bitmap = r.u32();
    float* pose[] = {&s.dx, &s.dy, &s.cos_a, &s.sin_a, &s.pivot_x, &s.pivot_y, &s.sx, &s.sy, &s.anchor_x,
                     &s.anchor_y, &s.alpha, &s.hue};
    for (float* f : pose) {
        *f = static_cast<float>(r.f32());
    }
    for (int i = 0; i < 4; ++i) {
        s.clip[i] = static_cast<float>(r.f32());
    }
    for (int i = 0; i < 4; ++i) {
        s.bounds[i] = static_cast<float>(r.f32());
    }
    const std::uint32_t n = r.u16();
    s.points.clear();
    for (std::uint32_t i = 0; i < n * 2 && r.ok(); ++i) {
        s.points.push_back(static_cast<float>(r.f32()));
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

std::string draw(std::uint16_t layer, const DrawList& list) {
    Writer body;
    body.f32(list.width);
    body.f32(list.height);
    body.u32(list.clear);
    body.u32(list.chrome_from);
    body.f32(list.anim_time);
    body.u32(list.anim_serial);
    body.f32(list.pulse_period);
    body.f32(list.pulse_amount);
    body.f32(list.crawl_speed);
    body.f32(list.crawl_tilt);
    body.u8(list.crawl_loop ? 1u : 0u);
    body.u8(static_cast<std::uint32_t>(std::min<std::size_t>(list.marquees.size(), 255)));
    for (std::size_t i = 0; i < list.marquees.size() && i < 255; ++i) {
        body.f32(list.marquees[i].speed);
        body.f32(list.marquees[i].period);
    }
    body.u8(static_cast<std::uint32_t>(std::min<std::size_t>(list.fx_groups.size(), 255)));
    for (std::size_t i = 0; i < list.fx_groups.size() && i < 255; ++i) {
        const FxGroup& g = list.fx_groups[i];
        body.u16(g.effects);
        body.f32(g.intensity);
        body.f32(g.speed);
        for (float p : g.params) {
            body.f32(p);
        }
    }
    body.u32(static_cast<std::uint32_t>(list.ops.size()));
    for (const DrawOp& op : list.ops) {
        // Flags in the kind byte: 0x80 a timeline follows, 0x40 a u16 pulse group follows,
        // 0x20 the op is part of the crawl, 0x10 a u8 marquee index follows, 0x08 a u8 effect
        // section follows.
        body.u8(static_cast<std::uint32_t>(op.kind) | (op.animated ? 0x80u : 0u) | (op.pulse != 0 ? 0x40u : 0u) |
                (op.crawl ? 0x20u : 0u) | (op.marquee != 0 ? 0x10u : 0u) | (op.fx_group != 0 ? 0x08u : 0u));
        if (op.fx_group != 0) {
            body.u8(op.fx_group);
        }
        if (op.marquee != 0) {
            body.u8(op.marquee);
        }
        if (op.pulse != 0) {
            body.u16(std::min<std::uint32_t>(op.pulse, 0xFFFFu));
        }
        if (op.animated) {
            const OpAnim& a = op.anim;
            const float fields[10] = {a.delay,      a.duration, a.dx,      a.dy,          a.alpha_from,
                                      a.alpha_rate, a.flash_at, a.flash_w, a.noise_until, a.w_from};
            for (float f : fields) {
                body.f32(f);
            }
            body.u8(static_cast<std::uint32_t>(a.ease));
        }
        if (op.kind == OpKind::Rect) {
            body.f32(op.x);
            body.f32(op.y);
            body.f32(op.w);
            body.f32(op.h);
            body.f32(op.radius);
            body.u32(op.fill);
            body.u32(op.stroke);
            body.f32(op.stroke_w);
        } else {
            body.u8(op.font);
            body.f32(op.size);
            body.u32(op.color);
            body.f32(op.x);
            body.f32(op.y);
            body.f32(op.w);
            body.u8(op.deco);
            body.u16(static_cast<std::uint32_t>(op.text.size()));
            for (std::size_t i = 0; i < op.text.size(); ++i) {
                body.u32(static_cast<std::uint32_t>(op.text[i]));
                body.f32(i < op.xs.size() ? op.xs[i] : 0.0f);
            }
        }
    }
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
    if (!head.ok() || raw_size > kMaxMessage) {
        return false;
    }
    std::string raw;
    if (!inflate(head.rest(), raw_size, raw)) {
        return false;
    }
    Reader r(raw);
    list = DrawList{};
    list.width = static_cast<float>(r.f32());
    list.height = static_cast<float>(r.f32());
    list.clear = r.u32();
    list.chrome_from = r.u32();
    list.anim_time = static_cast<float>(r.f32());
    list.anim_serial = r.u32();
    list.pulse_period = static_cast<float>(r.f32());
    list.pulse_amount = static_cast<float>(r.f32());
    list.crawl_speed = static_cast<float>(r.f32());
    list.crawl_tilt = static_cast<float>(r.f32());
    list.crawl_loop = r.u8() != 0;
    const std::uint32_t marquees = r.u8();
    for (std::uint32_t i = 0; i < marquees && r.ok(); ++i) {
        Marquee m;
        m.speed = static_cast<float>(r.f32());
        m.period = static_cast<float>(r.f32());
        if (!(m.period > 0.0f)) {
            return false;
        }
        list.marquees.push_back(m);
    }
    const std::uint32_t groups = r.u8();
    for (std::uint32_t i = 0; i < groups && r.ok(); ++i) {
        FxGroup g;
        g.effects = static_cast<std::uint16_t>(r.u16());
        g.intensity = static_cast<float>(r.f32());
        g.speed = static_cast<float>(r.f32());
        for (float& p : g.params) {
            p = static_cast<float>(r.f32());
        }
        list.fx_groups.push_back(g);
    }
    const std::uint32_t n = r.u32();
    if (!r.ok() || n > r.remaining()) {
        return false;
    }
    list.ops.reserve(n);
    for (std::uint32_t k = 0; k < n && r.ok(); ++k) {
        DrawOp op;
        std::uint32_t kind = r.u8();
        const bool animated = (kind & 0x80u) != 0;
        // In the order they were written: effect section, marquee index, then pulse group.
        if ((kind & 0x08u) != 0) {
            op.fx_group = static_cast<std::uint8_t>(r.u8());
            if (op.fx_group == 0 || op.fx_group > list.fx_groups.size()) {
                return false;
            }
        }
        if ((kind & 0x10u) != 0) {
            op.marquee = static_cast<std::uint8_t>(r.u8());
            if (op.marquee == 0 || op.marquee > list.marquees.size()) {
                return false;
            }
        }
        if ((kind & 0x40u) != 0) {
            op.pulse = r.u16();
        }
        op.crawl = (kind & 0x20u) != 0;
        kind &= 0x07u;
        if (animated) {
            op.animated = true;
            float* fields[10] = {&op.anim.delay,      &op.anim.duration, &op.anim.dx,          &op.anim.dy,
                                 &op.anim.alpha_from, &op.anim.alpha_rate, &op.anim.flash_at, &op.anim.flash_w,
                                 &op.anim.noise_until, &op.anim.w_from};
            for (float* f : fields) {
                *f = static_cast<float>(r.f32());
            }
            const std::uint32_t ease = r.u8();
            if (ease > 2) {
                return false;
            }
            op.anim.ease = static_cast<Ease>(ease);
        }
        if (kind == static_cast<std::uint32_t>(OpKind::Rect)) {
            op.kind = OpKind::Rect;
            op.x = static_cast<float>(r.f32());
            op.y = static_cast<float>(r.f32());
            op.w = static_cast<float>(r.f32());
            op.h = static_cast<float>(r.f32());
            op.radius = static_cast<float>(r.f32());
            op.fill = r.u32();
            op.stroke = r.u32();
            op.stroke_w = static_cast<float>(r.f32());
        } else if (kind == static_cast<std::uint32_t>(OpKind::Text)) {
            op.kind = OpKind::Text;
            op.font = static_cast<std::uint8_t>(r.u8());
            op.size = static_cast<float>(r.f32());
            op.color = r.u32();
            op.x = static_cast<float>(r.f32());
            op.y = static_cast<float>(r.f32());
            op.w = static_cast<float>(r.f32());
            op.deco = static_cast<std::uint8_t>(r.u8());
            const std::uint32_t len = r.u16();
            if (len * 8u > r.remaining()) {
                return false;
            }
            op.text.resize(len);
            op.xs.resize(len);
            for (std::uint32_t i = 0; i < len; ++i) {
                op.text[i] = static_cast<char32_t>(r.u32());
                op.xs[i] = static_cast<float>(r.f32());
            }
        } else {
            return false;
        }
        list.ops.push_back(std::move(op));
    }
    return r.ok() && r.remaining() == 0;
}

std::string font(std::uint8_t id, std::uint8_t flags, std::string_view family, int face_index, std::string_view file_bytes) {
    Writer w;
    w.u8(id);
    w.u8(flags);
    w.u16(static_cast<std::uint32_t>(std::min<std::size_t>(family.size(), 1000)));
    w.bytes(family.substr(0, 1000));
    w.u16(static_cast<std::uint32_t>(std::max(0, face_index)));
    w.u32(static_cast<std::uint32_t>(file_bytes.size()));
    if (!file_bytes.empty()) {
        w.bytes(deflate_font_file(file_bytes));
    }
    return message(MsgType::Font, w.data());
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

std::string transition(const TransitionSpec& spec) {
    Writer w;
    w.u16(spec.from);
    w.u16(spec.to);
    w.u8(static_cast<std::uint32_t>(spec.kind));
    w.f32(spec.duration);
    w.u32(spec.seed);
    w.u8(spec.reverse ? 1u : 0u);
    return message(MsgType::Transition, w.data());
}

bool parse_transition(std::string_view payload, TransitionSpec& spec) {
    Reader r(payload);
    spec.from = static_cast<std::uint16_t>(r.u16());
    spec.to = static_cast<std::uint16_t>(r.u16());
    const std::uint32_t kind = r.u8();
    spec.duration = static_cast<float>(r.f32());
    spec.seed = r.u32();
    spec.reverse = r.u8() != 0;
    if (!r.ok() || r.remaining() != 0 || kind < 1 || kind > static_cast<std::uint32_t>(FlatTransition::ZoomOut)) {
        return false;
    }
    spec.kind = static_cast<FlatTransition>(kind);
    return true;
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

std::string backdrop(std::uint16_t layer, const BackdropSpec& spec) {
    Writer w;
    w.u16(layer);
    w.u8(spec.effect);
    w.i32(spec.key);
    for (const auto& c : spec.rgb) {
        w.u8(c[0]);
        w.u8(c[1]);
        w.u8(c[2]);
    }
    w.f32(spec.speed);
    w.f32(spec.scale);
    w.f32(spec.intensity);
    w.u16(spec.effects);
    w.f32(spec.fx_intensity);
    w.f32(spec.fx_speed);
    for (float p : spec.params) {
        w.f32(p);
    }
    return message(MsgType::Backdrop, w.data());
}

bool parse_backdrop(std::string_view payload, std::uint16_t& layer, BackdropSpec& spec) {
    Reader r(payload);
    layer = static_cast<std::uint16_t>(r.u16());
    spec.effect = static_cast<std::uint8_t>(r.u8());
    spec.key = r.i32();
    for (auto& c : spec.rgb) {
        c[0] = static_cast<std::uint8_t>(r.u8());
        c[1] = static_cast<std::uint8_t>(r.u8());
        c[2] = static_cast<std::uint8_t>(r.u8());
    }
    spec.speed = static_cast<float>(r.f32());
    spec.scale = static_cast<float>(r.f32());
    spec.intensity = static_cast<float>(r.f32());
    spec.effects = static_cast<std::uint16_t>(r.u16());
    spec.fx_intensity = static_cast<float>(r.f32());
    spec.fx_speed = static_cast<float>(r.f32());
    for (float& p : spec.params) {
        p = static_cast<float>(r.f32());
    }
    return r.ok() && r.remaining() == 0;
}

std::string graphics(std::uint16_t layer, const std::vector<GraphicItem>& items) {
    Writer w;
    w.u16(layer);
    w.u16(static_cast<std::uint32_t>(items.size()));
    for (const GraphicItem& g : items) {
        w.u8(static_cast<std::uint32_t>(g.kind));
        w.f32(g.x);
        w.f32(g.y);
        w.f32(g.w);
        w.f32(g.h);
        w.u32(g.bitmap);
        w.f32(g.scene_w);
        w.f32(g.scene_h);
        w.u32(g.background);
        w.u16(static_cast<std::uint32_t>(g.shapes.size()));
        for (const ShapeInstance& s : g.shapes) {
            put_shape(w, s);
        }
    }
    return message(MsgType::Graphics, w.data());
}

bool parse_graphics(std::string_view payload, std::uint16_t& layer, std::vector<GraphicItem>& items) {
    Reader r(payload);
    layer = static_cast<std::uint16_t>(r.u16());
    const std::uint32_t n = r.u16();
    items.clear();
    for (std::uint32_t i = 0; i < n && r.ok(); ++i) {
        GraphicItem g;
        g.kind = r.u8() == 2 ? GraphicKind::Scene : GraphicKind::Image;
        g.x = static_cast<float>(r.f32());
        g.y = static_cast<float>(r.f32());
        g.w = static_cast<float>(r.f32());
        g.h = static_cast<float>(r.f32());
        g.bitmap = r.u32();
        g.scene_w = static_cast<float>(r.f32());
        g.scene_h = static_cast<float>(r.f32());
        g.background = r.u32();
        const std::uint32_t shapes = r.u16();
        for (std::uint32_t k = 0; k < shapes && r.ok(); ++k) {
            ShapeInstance s;
            read_shape(r, s);
            g.shapes.push_back(std::move(s));
        }
        items.push_back(std::move(g));
    }
    return r.ok() && r.remaining() == 0;
}

std::string LayerEncoder::encode(std::uint16_t id, const Canvas& input) {
    Canvas frame = input;
    frame.normalize_wide();
    const bool full = !valid_ || !prev_.same_size(frame);
    if (!full && prev_ == frame) {
        return {};
    }

    Writer runs;
    for (int y = 0; y < frame.height(); ++y) {
        if (full) {
            put_run(runs, frame, y, 0, frame.width());
            continue;
        }
        int x = 0;
        while (x < frame.width()) {
            if (prev_.at(x, y) == frame.at(x, y)) {
                ++x;
                continue;
            }
            int end = x + 1;
            while (end < frame.width() && prev_.at(end, y) != frame.at(end, y)) {
                ++end;
            }
            put_run(runs, frame, y, x, end);
            x = end;
        }
    }
    prev_ = std::move(frame);
    valid_ = true;

    const std::string& raw = runs.data();
    std::uint32_t flags = full ? kFlagFull : 0;
    std::string body;
    if (raw.size() >= kCompressThreshold) {
        uLongf bound = compressBound(static_cast<uLong>(raw.size()));
        body.resize(bound);
        if (compress2(reinterpret_cast<Bytef*>(body.data()), &bound, reinterpret_cast<const Bytef*>(raw.data()),
                      static_cast<uLong>(raw.size()), 1) == Z_OK &&
            bound < raw.size()) {
            body.resize(bound);
            flags |= kFlagCompressed;
        } else {
            body = raw;
        }
    } else {
        body = raw;
    }

    Writer w;
    w.u16(id);
    w.u8(flags);
    w.u16(static_cast<std::uint32_t>(prev_.width()));
    w.u16(static_cast<std::uint32_t>(prev_.height()));
    w.u32(static_cast<std::uint32_t>(raw.size()));
    w.bytes(body);
    return message(MsgType::Layer, w.data());
}

bool apply_layer(std::string_view payload, std::uint16_t& id, Canvas& canvas, std::string& error) {
    Reader r(payload);
    id = static_cast<std::uint16_t>(r.u16());
    const std::uint32_t flags = r.u8();
    const int cols = static_cast<int>(r.u16());
    const int rows = static_cast<int>(r.u16());
    const std::uint32_t raw_size = r.u32();
    if (!r.ok() || cols < 1 || rows < 1 || cols > kMaxGrid || rows > kMaxGrid || raw_size > kMaxMessage) {
        error = "bad layer header";
        return false;
    }
    std::string inflated;
    std::string_view data = r.rest();
    if ((flags & kFlagCompressed) != 0) {
        inflated.resize(raw_size);
        uLongf out_len = raw_size;
        if (uncompress(reinterpret_cast<Bytef*>(inflated.data()), &out_len, reinterpret_cast<const Bytef*>(data.data()),
                       static_cast<uLong>(data.size())) != Z_OK ||
            out_len != raw_size) {
            error = "corrupt compressed layer";
            return false;
        }
        data = inflated;
    }
    if ((flags & kFlagFull) != 0) {
        if (canvas.width() != cols || canvas.height() != rows) {
            canvas = Canvas(cols, rows);
        }
    } else if (canvas.width() != cols || canvas.height() != rows) {
        error = "delta for a layer of a different size";
        return false;
    }
    Reader runs(data);
    while (runs.remaining() > 0) {
        const int y = static_cast<int>(runs.u16());
        const int x = static_cast<int>(runs.u16());
        const int n = static_cast<int>(runs.u16());
        if (!runs.ok() || y >= rows || x + n > cols || runs.remaining() < static_cast<std::size_t>(n) * kCellBytes) {
            error = "bad layer run";
            return false;
        }
        for (int i = 0; i < n; ++i) {
            Cell c;
            c.ch = static_cast<char32_t>(runs.u32());
            c.style.fg = runs.i32();
            c.style.bg = runs.i32();
            c.style.attr = static_cast<std::uint8_t>(runs.u8());
            canvas.at(x + i, y) = c;
        }
    }
    return true;
}

}  // namespace ts::proto
