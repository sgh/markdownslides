// Round-trip tests for the viewer protocol and the shared motion math.

#include "protocol.hpp"
#include "pause.hpp"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

bool near(double a, double b, double eps = 1e-3) {
    return std::fabs(a - b) <= eps;
}

// Feeds `stream` through a MessageReader one byte at a time; returns its messages' payloads.
bool read_stream(const std::string& stream, std::vector<mds::proto::MsgType>& types, std::vector<std::string>& payloads) {
    mds::proto::MessageReader reader;
    for (char c : stream) {
        reader.feed(&c, 1);
        mds::proto::MsgType type{};
        std::string payload;
        bool error = false;
        while (reader.next(type, payload, error)) {
            types.push_back(type);
            payloads.push_back(payload);
        }
        if (error) {
            return false;
        }
    }
    return true;
}

void test_draw_and_graphics() {
    mds::proto::DrawList list;
    list.width = 1280.0f;
    list.height = 800.0f;
    list.clear = 0xFF1A1410u;
    list.pulse_period = 1.2f;
    list.marquees.push_back(mds::proto::Marquee{40.0f, 900.0f});
    list.fx_groups.resize(1);
    list.fx_groups[0].effects = 5;
    list.fx_groups[0].params[3] = 0.25f;
    mds::proto::DrawOp text;
    text.kind = mds::proto::OpKind::Text;
    text.text = U"Hello, GPU! 🚀 漢字";
    for (std::size_t i = 0; i < text.text.size(); ++i) {
        text.xs.push_back(static_cast<float>(i) * 9.5f);
    }
    text.size = 32.0f;
    text.color = 0xFF00D7FFu;
    text.pulse = 3;
    text.marquee = 1;
    text.fx_group = 1;
    text.animated = true;
    text.anim.dx = -40.0f;
    text.anim.ease = mds::proto::Ease::Bounce;
    list.ops.push_back(text);
    mds::proto::DrawOp rect;
    rect.kind = mds::proto::OpKind::Rect;
    rect.w = 300.0f;
    rect.h = 4.0f;
    rect.radius = 2.0f;
    rect.fill = 0x80FFFFFFu;
    list.ops.push_back(rect);

    mds::proto::GraphicItem g;
    g.kind = mds::proto::GraphicKind::Scene;
    g.bitmap = 42;
    mds::proto::ShapeInstance shape;
    shape.kind = 3;
    shape.r = 12.0f;
    shape.points = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f};
    g.shapes.push_back(shape);

    std::vector<mds::proto::MsgType> types;
    std::vector<std::string> payloads;
    check(read_stream(mds::proto::draw(7, list) + mds::proto::graphics(7, {g}), types, payloads) && types.size() == 2 &&
              types[0] == mds::proto::MsgType::Draw && types[1] == mds::proto::MsgType::Graphics,
          "draw and graphics framed");
    if (types.size() != 2) {
        return;
    }
    std::uint16_t layer = 0;
    mds::proto::DrawList back;
    check(mds::proto::parse_draw(payloads[0], layer, back) && layer == 7, "draw parsed");
    check(back.ops.size() == 2 && back.ops[0].text == text.text && back.ops[0].xs == text.xs &&
              back.ops[0].pulse == 3 && back.ops[0].marquee == 1 && back.ops[0].fx_group == 1 &&
              back.ops[0].animated && back.ops[0].anim.ease == mds::proto::Ease::Bounce &&
              near(back.ops[0].anim.dx, -40.0) && back.ops[0].color == text.color,
          "text op round trip");
    check(back.ops.size() == 2 && back.ops[1].kind == mds::proto::OpKind::Rect && near(back.ops[1].w, 300.0) &&
              back.ops[1].fill == rect.fill && !back.ops[1].animated,
          "rect op round trip");
    check(back.clear == list.clear && back.marquees.size() == 1 && near(back.marquees[0].period, 900.0) &&
              back.fx_groups.size() == 1 && back.fx_groups[0].effects == 5 && near(back.fx_groups[0].params[3], 0.25),
          "draw list round trip");
    std::vector<mds::proto::GraphicItem> items;
    check(mds::proto::parse_graphics(payloads[1], layer, items) && items.size() == 1 &&
              items[0].kind == mds::proto::GraphicKind::Scene && items[0].bitmap == 42 && items[0].shapes.size() == 1 &&
              items[0].shapes[0].points == shape.points && near(items[0].shapes[0].r, 12.0),
          "graphics round trip");
    // A truncated draw list is rejected, not read past its end.
    check(!mds::proto::parse_draw(payloads[0].substr(0, payloads[0].size() - 3), layer, back), "truncated draw rejected");
}

void test_control_messages() {
    mds::proto::ViewSize v;
    v.text_px = 23;
    v.view_w = 1470;
    v.view_h = 950;
    mds::proto::MessageReader reader;
    const std::string bytes = mds::proto::hello(v) + mds::proto::key(mds::KeyEvent{mds::KeyCode::Char, U'é'}) +
                              mds::proto::ping(0xA1B2C3D4u) + mds::proto::pong(7);
    reader.feed(bytes.data(), bytes.size());
    mds::proto::MsgType type{};
    std::string payload;
    bool error = false;
    mds::proto::ViewSize back;
    check(reader.next(type, payload, error) && type == mds::proto::MsgType::Hello, "hello framed");
    check(mds::proto::parse_hello(payload, back) && back.text_px == 23 && back.view_w == 1470,
          "hello parsed");
    mds::KeyEvent ev;
    check(reader.next(type, payload, error) && mds::proto::parse_key(payload, ev) && ev.code == mds::KeyCode::Char &&
              ev.ch == U'é',
          "key parsed");
    std::uint32_t id = 0;
    check(reader.next(type, payload, error) && type == mds::proto::MsgType::Ping &&
              mds::proto::parse_ping_id(payload, id) && id == 0xA1B2C3D4u,
          "ping parsed");
    check(reader.next(type, payload, error) && type == mds::proto::MsgType::Pong &&
              mds::proto::parse_ping_id(payload, id) && id == 7,
          "pong parsed");
    check(!reader.next(type, payload, error) && !error, "stream drained");

    const std::string junk("\xff\xff\xff\xff\x01", 5);
    mds::proto::MessageReader bad;
    bad.feed(junk.data(), junk.size());
    check(!bad.next(type, payload, error) && error, "oversized message rejected");
}

void test_stage() {
    mds::Motion orbit;
    orbit.duration = 2.0;
    orbit.ease = mds::MotionEase::Smooth;
    orbit.path = mds::PathKind::Orbit;
    orbit.from.position = {0.0, 0.0, 1000.0};
    orbit.from.height = 0.7;
    orbit.to = orbit.from;
    orbit.aux = {0.0, 0.0, -400.0};
    orbit.axis = {0.0, 1.0, 0.0};
    orbit.angle = mds::kPi * 0.5;

    std::vector<mds::proto::TrackUpdate> tracks(1);
    tracks[0].id = mds::proto::kCameraTrack;
    tracks[0].motions.push_back(orbit);
    const std::string msg = mds::proto::stage(tracks);
    std::vector<mds::proto::TrackUpdate> back;
    check(mds::proto::parse_stage(std::string_view(msg).substr(5), back), "stage parses");
    check(back.size() == 1 && back[0].motions.size() == 1 && back[0].id == mds::proto::kCameraTrack, "stage shape");

    mds::Track track;
    track.set(back[0].motions, 0.0);
    const mds::Pose end = track.at(5.0);
    // A quarter turn about +y takes the camera from +z of the pivot to +x of it, looking along -x.
    check(near(end.position.x, 1400.0, 0.1) && near(end.position.z, -400.0, 0.1), "orbit end position");
    const mds::Vec3 look = mds::rotate(end.rotation, mds::Vec3{0.0, 0.0, -1.0});
    check(near(look.x, -1.0) && near(look.z, 0.0), "orbit end orientation");
    check(!track.busy(5.0) && track.busy(1.0), "track busy while moving");
}

void test_display_messages() {
    mds::proto::DrawList list;
    list.width = 1280.0f;
    list.height = 800.0f;
    list.clear = 0xFF1A1410u;
    mds::proto::DrawOp rect;
    rect.kind = mds::proto::OpKind::Rect;
    rect.x = 10.5f;
    rect.y = 20.0f;
    rect.w = 300.0f;
    rect.h = 40.0f;
    rect.radius = 8.0f;
    rect.fill = 0x80FFFFFFu;
    rect.stroke = 0xFF00FF00u;
    rect.stroke_w = 2.0f;
    mds::proto::DrawOp text;
    text.kind = mds::proto::OpKind::Text;
    text.font = 3;
    text.size = 33.5f;
    text.color = 0xFFEEDDCCu;
    text.x = 100.0f;
    text.y = 200.0f;
    text.w = 64.0f;
    text.deco = mds::proto::kDecoUnderline;
    text.text = U"Hi 🚀";
    text.xs = {0.0f, 20.0f, 30.0f, 40.0f};
    text.pulse = 3;
    text.animated = true;
    text.anim.delay = 0.25f;
    text.anim.ease = mds::proto::Ease::Bounce;
    text.anim.w_from = 12.5f;
    list.ops = {rect, text};
    list.chrome_from = 1;
    list.pulse_period = 0.8f;
    list.pulse_amount = 2.5f;
    list.crawl_speed = 90.0f;
    list.crawl_tilt = 55.0f;
    list.crawl_loop = true;
    list.ops[0].crawl = true;
    list.marquees = {mds::proto::Marquee{55.0f, 900.0f}, mds::proto::Marquee{30.0f, 400.0f}};
    list.ops[1].marquee = 2;
    mds::proto::FxGroup fg;
    fg.effects = 1u << 4;
    fg.intensity = 1.5f;
    fg.speed = -2.0f;
    fg.params[20] = 3.25f;
    list.fx_groups = {fg};
    list.ops[1].fx_group = 1;
    const std::string msg = mds::proto::draw(42, list);
    std::uint16_t layer = 0;
    mds::proto::DrawList back;
    check(mds::proto::parse_draw(std::string_view(msg).substr(5), layer, back), "draw list parses");
    check(layer == 42 && back.ops.size() == 2 && back.clear == list.clear && back.width == 1280.0f &&
              back.chrome_from == 1 && back.pulse_period == 0.8f && back.pulse_amount == 2.5f,
          "draw list header");
    check(back.ops[0].kind == mds::proto::OpKind::Rect && back.ops[0].radius == 8.0f && back.ops[0].stroke == rect.stroke,
          "rect op");
    check(back.ops[1].kind == mds::proto::OpKind::Text && back.ops[1].text == text.text && back.ops[1].xs == text.xs &&
              back.ops[1].font == 3 && back.ops[1].deco == mds::proto::kDecoUnderline,
          "text op");
    check(back.ops[0].pulse == 0 && back.ops[1].pulse == 3 && back.ops[1].animated && back.ops[1].anim.delay == 0.25f &&
              back.ops[1].anim.ease == mds::proto::Ease::Bounce && back.ops[1].anim.w_from == 12.5f,
          "pulse group and timeline together");
    check(back.crawl_speed == 90.0f && back.crawl_tilt == 55.0f && back.crawl_loop && back.ops[0].crawl &&
              !back.ops[1].crawl,
          "crawl");
    check(back.marquees.size() == 2 && back.marquees[1].speed == 30.0f && back.marquees[1].period == 400.0f &&
              back.ops[1].marquee == 2 && back.ops[0].marquee == 0 && back.ops[1].pulse == 3,
          "marquee (and pulse group after it)");
    check(back.fx_groups.size() == 1 && back.fx_groups[0].effects == (1u << 4) && back.fx_groups[0].intensity == 1.5f &&
              back.fx_groups[0].speed == -2.0f && back.fx_groups[0].params[20] == 3.25f && back.ops[1].fx_group == 1 &&
              back.ops[0].fx_group == 0 && back.ops[1].marquee == 2,
          "effect sections");

    const std::string fmsg = mds::proto::font(5, mds::proto::kFontBold, "Noto Sans", 2, std::string(5000, 'x'));
    std::uint8_t id = 0;
    std::uint8_t flags = 0;
    std::string family;
    int index = 0;
    std::string bytes;
    check(mds::proto::parse_font(std::string_view(fmsg).substr(5), id, flags, family, index, bytes) && id == 5 &&
              flags == mds::proto::kFontBold && family == "Noto Sans" && index == 2 && bytes == std::string(5000, 'x'),
          "font round trip");

    mds::proto::TransitionSpec spec;
    spec.from = 3;
    spec.to = 4;
    spec.kind = mds::proto::FlatTransition::Iris;
    spec.duration = 0.75f;
    spec.seed = 99;
    spec.reverse = true;
    mds::proto::TransitionSpec tback;
    check(mds::proto::parse_transition(std::string_view(mds::proto::transition(spec)).substr(5), tback) &&
              tback.from == 3 && tback.to == 4 && tback.kind == mds::proto::FlatTransition::Iris && tback.seed == 99 &&
              tback.reverse,
          "transition round trip");

    mds::proto::BackdropSpec bd;
    bd.effect = 2;
    bd.effects = 0x85;
    bd.fx_intensity = 1.5f;
    for (std::size_t i = 0; i < bd.params.size(); ++i) {
        bd.params[i] = 0.25f * static_cast<float>(i);
    }
    mds::proto::BackdropSpec bback;
    check(mds::proto::parse_backdrop(std::string_view(mds::proto::backdrop(9, bd)).substr(5), layer, bback) && layer == 9 &&
              bback.effect == 2 && bback.effects == 0x85 && bback.fx_intensity == 1.5f &&
              bback.params == bd.params,
          "backdrop round trip");

    mds::proto::ReloadSpec rl;
    rl.slides = 12;
    rl.fade = 0.25f;
    mds::proto::ReloadSpec rback;
    check(mds::proto::parse_reload(std::string_view(mds::proto::reload(rl)).substr(5), rback) && rback.slides == 12 &&
              rback.fade == 0.25f,
          "reload round trip");
    std::vector<std::uint32_t> ids = {3, 9, 4000000000u};
    std::vector<std::uint32_t> iback;
    check(mds::proto::parse_forget(std::string_view(mds::proto::forget(ids)).substr(5), iback) && iback == ids,
          "forget round trip");
}

void test_pause() {
    bool back = false;
    check(mds::proto::parse_pause(std::string_view(mds::proto::pause(true)).substr(5), back) && back, "pause round trip");
    check(mds::proto::parse_pause(std::string_view(mds::proto::pause(false)).substr(5), back) && !back, "play round trip");
    check(!mds::proto::parse_pause(std::string_view("\x02", 1), back), "pause rejects other values");

    // A repeating clock runs on to the end of its cycle and stays there.
    bool moving = false;
    check(std::abs(mds::paused_clock(2.5, 0.2, 2.0, 1.0, moving) - 2.7) < 1e-9 && moving, "cycle: runs on");
    moving = false;
    check(std::abs(mds::paused_clock(2.5, 5.0, 2.0, 1.0, moving) - 4.0) < 1e-9 && !moving, "cycle: stops at its end");
    check(std::abs(mds::pause_target(-2.5, 2.0, -1.0) + 4.0) < 1e-9, "cycle: backwards to the earlier end");
    check(std::abs(mds::pause_duration(2.5, 2.0, 0.5) - 3.0) < 1e-9, "cycle: time to its end");
    // Without a cycle it eases back to 0.
    moving = false;
    check(std::abs(mds::paused_clock(7.0, mds::kPauseRewindTime, 0.0, 1.0, moving)) < 1e-9 && !moving, "rewind: at 0");
    moving = false;
    const double half = mds::paused_clock(7.0, mds::kPauseRewindTime * 0.5, 0.0, 1.0, moving);
    check(half > 0.0 && half < 7.0 && moving, "rewind: on the way");
    // A background slows down and stops where it is: half the distance it would have gone.
    moving = false;
    const double stop = mds::paused_glide(10.0, 99.0, 2.0, moving);
    check(std::abs(stop - (10.0 + 2.0 * mds::kPauseGlideTime * 0.5)) < 1e-9 && !moving, "glide: stops");
    check(mds::resume_speed(0.0) == 0.0 && mds::resume_speed(99.0) == 1.0, "glide: picks up speed again");
}

}  // namespace

int main() {
    test_pause();
    test_display_messages();
    test_draw_and_graphics();
    test_control_messages();
    test_stage();
    if (g_failures == 0) {
        std::puts("protocol tests passed");
    }
    return g_failures == 0 ? 0 : 1;
}
