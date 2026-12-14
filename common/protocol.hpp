#pragma once

// Binary protocol between mdslides-server and mdslides-view ("MDS").
//
// Every message is   u32 length | u8 type | payload   where length counts type + payload.
// All integers are little-endian, floats are IEEE-754 binary32.
//
// Viewer -> server
//   Hello   u32 magic 'MDS1', u16 version, ViewSize
//   Resize  ViewSize
//   Key     u8 KeyCode, u32 code point
// ViewSize = u16 view_w, u16 view_h (the window, in pixels), u16 text_px (the viewer's text size)
//
// Server -> viewer
//   Welcome u16 version, title (UTF-8, rest of payload)
//   Reset   (empty) forget every layer and track
//   Stage   u16 tracks; per track: u16 id, u8 motions; per motion: f32 delay, f32 duration,
//           u8 ease, u8 path, Pose from, Pose to, vec3 aux, vec3 axis, f32 angle
//           Pose = vec3 position, vec4 rotation (x y z w), f32 width, f32 height, f32 opacity
//   Bye     (empty) the presentation ended (viewer quit)
//   Bitmap  u32 id, u16 width, u16 height, u32 raw size, zlib(RGBA, straight alpha)
//   Graphics u16 layer, u16 items, GraphicItem*: pictures drawn on a layer (images, and vector
//           scenes re-sent every animation frame); see encode_graphics
//   Draw    u16 layer, u32 raw size, zlib(DrawList): what a slide (or the overlay layer) shows,
//           as vector text and shapes in layer pixels; see encode_draw_list
//   Font    u8 id, u8 flags, u16 family length, family, u32 raw size, zlib(font file); raw size 0
//           means "not sent: resolve the family locally"
//   Transition u16 from, u16 to, u8 FlatTransition, f32 duration, u32 seed: blend layer `from`
//           into layer `to` on to's quad (flat effects; 3D ones are camera tracks)
//   Backdrop u16 layer, u8 effect (0 = none), i32 key colour, 3 * (u8 r, u8 g, u8 b),
//           f32 speed, f32 scale, f32 intensity, u16 content effects, f32 intensity, f32 speed:
//           an animated background the viewer draws behind the slide, and shader effects
//           applied to the slide's content
//   Reload  u16 slides, f32 fade: the deck (or view) changed. Keep showing what you have; drop
//           layers and tracks >= slides (not the overlay or camera). The server sends only
//           what changed; crossfade each visible slide that gets new content over `fade` seconds
//   Forget  u32 n, n * u32 bitmap id: bitmaps no layer uses any more
//   Sync    (empty) ends a batch: the messages since the previous Sync belong together (a slide
//           change is camera motion + content + transition) and are applied in the same frame
//
// Layer ids: slide index, or kHudLayer for the screen-space overlay. Track ids: layer ids, or
// kCameraTrack.

#include "cells.hpp"
#include "effect_slots.hpp"
#include "keys.hpp"
#include "scene_motion.hpp"
#include "stage_math.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace mds::proto {

inline constexpr std::uint32_t kMagic = 0x3153444Du;  // "MDS1"
inline constexpr std::uint16_t kVersion = 24;
inline constexpr std::uint32_t kMaxMessage = 64u * 1024u * 1024u;
inline constexpr std::uint16_t kHudLayer = 0xFFFF;
inline constexpr std::uint16_t kCameraTrack = 0xFFFE;

enum class MsgType : std::uint8_t {
    Hello = 0x01,
    Resize = 0x02,
    Key = 0x03,
    // Viewer -> server: u32 id. The server answers with a Pong carrying the same id once
    // everything the messages before it caused has been sent (an older server ignores it).
    Ping = 0x04,
    Welcome = 0x81,
    Reset = 0x82,
    Stage = 0x84,
    Bye = 0x85,
    Bitmap = 0x86,
    Graphics = 0x87,
    Backdrop = 0x88,
    Draw = 0x89,
    Font = 0x8A,
    Transition = 0x8B,
    Reload = 0x8C,
    Forget = 0x8D,
    Sync = 0x8E,
    Pong = 0x8F,  // u32 id of the Ping it answers
    // u8: 1 paused, 0 playing (the p key). Paused, the viewer brings every animation back to its
    // start (common/pause.hpp) and holds it there; playing, they all run on from there.
    Pause = 0x90,
};

struct ViewSize {
    int view_w = 800;
    int view_h = 480;
    int text_px = 18;  // the viewer's text size: its font size times its zoom
};

// Little-endian writer for message payloads.
class Writer {
public:
    void u8(std::uint32_t v) { out_.push_back(static_cast<char>(v & 0xFF)); }
    void u16(std::uint32_t v);
    void u32(std::uint32_t v);
    void i32(std::int32_t v) { u32(static_cast<std::uint32_t>(v)); }
    void f32(double v);
    void bytes(std::string_view b) { out_.append(b); }
    // Field methods, the same as Reader's: a template in protocol.cpp lists a structure's fields
    // once, and with a Writer it writes them, with a Reader it reads into them.
    static constexpr bool kReading = false;
    template <class T> void v8(const T& v) { u8(static_cast<std::uint32_t>(v)); }
    template <class T> void v16(const T& v) { u16(static_cast<std::uint32_t>(v)); }
    template <class T> void v32(const T& v) { u32(static_cast<std::uint32_t>(v)); }
    template <class T> void vi32(const T& v) { i32(static_cast<std::int32_t>(v)); }
    template <class T> void vf(const T& v) { f32(static_cast<double>(v)); }
    template <class V> void sized(const V&, std::uint32_t) {}
    [[nodiscard]] bool ok() const { return true; }
    [[nodiscard]] const std::string& data() const { return out_; }
    std::string& data() { return out_; }

private:
    std::string out_;
};

// Bounds-checked reader; after any read past the end, ok() is false and reads return 0.
class Reader {
public:
    explicit Reader(std::string_view data) : data_(data) {}
    std::uint32_t u8();
    std::uint32_t u16();
    std::uint32_t u32();
    std::int32_t i32() { return static_cast<std::int32_t>(u32()); }
    double f32();
    std::string_view rest();
    std::string_view take(std::size_t n);
    [[nodiscard]] bool ok() const { return ok_; }
    [[nodiscard]] std::size_t remaining() const { return data_.size() - pos_; }
    // Field methods (see Writer).
    static constexpr bool kReading = true;
    template <class T> void v8(T& v) { v = static_cast<T>(u8()); }
    template <class T> void v16(T& v) { v = static_cast<T>(u16()); }
    template <class T> void v32(T& v) { v = static_cast<T>(u32()); }
    template <class T> void vi32(T& v) { v = static_cast<T>(i32()); }
    template <class T> void vf(T& v) { v = static_cast<T>(f32()); }
    // Gives `v` `n` elements; each takes at least a byte, so more than remain means bad data.
    template <class V> void sized(V& v, std::uint32_t n) {
        if (n > remaining()) {
            ok_ = false;
            n = 0;
        }
        v.resize(n);
    }

private:
    std::string_view data_;
    std::size_t pos_ = 0;
    bool ok_ = true;
};

// Frames a payload as a complete message.
std::string message(MsgType type, std::string_view payload);

// Splits a byte stream into messages.
class MessageReader {
public:
    void feed(const char* bytes, std::size_t n) { buf_.append(bytes, n); }
    // Returns true and the next complete message, if there is one. Sets `error` on a malformed
    // stream (oversized message); the connection should then be dropped.
    bool next(MsgType& type, std::string& payload, bool& error);

private:
    std::string buf_;
    std::size_t pos_ = 0;
};

// Viewer -> server messages.
std::string hello(const ViewSize& size);
std::string resize(const ViewSize& size);
std::string key(const KeyEvent& ev);
bool parse_hello(std::string_view payload, ViewSize& size);
bool parse_view_size(std::string_view payload, ViewSize& size);
bool parse_key(std::string_view payload, KeyEvent& ev);
std::string ping(std::uint32_t id);
std::string pong(std::uint32_t id);
std::string pause(bool paused);
bool parse_pause(std::string_view payload, bool& paused);
bool parse_ping_id(std::string_view payload, std::uint32_t& id);  // a Ping's or a Pong's

// Server -> viewer messages.
std::string welcome(std::u32string_view title);
bool parse_welcome(std::string_view payload, std::string& title);

// One track's motions in a Stage message. Motion starts are given relative to "now".
struct TrackUpdate {
    std::uint16_t id = 0;
    std::vector<Motion> motions;  // start = delay in seconds from when the message is applied
};
std::string stage(const std::vector<TrackUpdate>& tracks);
bool parse_stage(std::string_view payload, std::vector<TrackUpdate>& tracks);

// One shape of a vector scene at one moment: its rest-space geometry plus the pose the server
// computed for it (see scene.cpp). The viewer tests every pixel against the shape exactly as the
// server-side rasteriser does, at the viewer's resolution.
struct ShapeInstance {
    std::uint8_t kind = 0;    // mds::ShapeKind
    std::uint32_t color = 0;  // RGBA, resolved (no theme defaults left)
    std::uint32_t color2 = 0; // wheel hub, gear hole, belt marks
    float x = 0, y = 0, x2 = 0, y2 = 0, w = 0, h = 0, r = 0, thickness = 0;
    float count = 0;          // spokes / teeth
    float spacing = 0, mark = 0;  // belt marks
    float scale = 1;          // text
    std::uint32_t bitmap = 0; // image / text mask
    std::vector<float> points;  // poly: x0 y0 x1 y1 ...
    // Drawn in this effect group's pass (DrawList::fx_groups, 1-based; a bar on fire), 0: with
    // the rest of its scene (GraphicItem::fx_group).
    std::uint8_t fx_group = 0;
    // How it moves: the viewer poses it on every frame (mds::pose_motion).
    ShapeMotion motion;
};

enum class GraphicKind : std::uint8_t { Image = 1, Scene = 2 };

struct GraphicItem {
    GraphicKind kind = GraphicKind::Image;
    // Its effect section (the layer's DrawList::fx_groups, 1-based), drawn in that section's pass;
    // 0 (or one the list does not have): the slide's own effects.
    std::uint8_t fx_group = 0;
    float x = 0, y = 0, w = 0, h = 0;  // area in cells; the picture is fitted inside, centred
    std::uint32_t bitmap = 0;          // Image
    float scene_w = 0, scene_h = 0;    // Scene
    std::uint32_t background = 0;      // Scene: RGBA, alpha 0 = none
    std::vector<ShapeInstance> shapes;
    // Scene: its clock starts over at 0 whenever this changes (the slide was entered again), and
    // runs at this speed (0: a still deck, shown at time 0).
    std::uint32_t scene_epoch = 0;
    float scene_speed = 1;
};

std::string bitmap(std::uint32_t id, int width, int height, const std::vector<std::uint8_t>& rgba);
bool parse_bitmap(std::string_view payload, std::uint32_t& id, int& width, int& height, std::vector<std::uint8_t>& rgba);
std::string graphics(std::uint16_t layer, const std::vector<GraphicItem>& items);
bool parse_graphics(std::string_view payload, std::uint16_t& layer, std::vector<GraphicItem>& items);

struct BackdropSpec {
    std::uint8_t effect = 0;  // mds::backdrop_index(), 0 = none
    std::int32_t key = 0;     // Color
    std::uint8_t rgb[3][3] = {};
    float speed = 1, scale = 1, intensity = 1;
    // Content effects (fragment-shader passes over the slide's own text and shapes): bit
    // (1 << n) for mds::content_effect_index() == n + 1.
    std::uint16_t effects = 0;
    float fx_intensity = 1, fx_speed = 1;
    // Every property of the background and the content effects (layout: effect_params.hpp).
    EffectParams params{};
};
std::string backdrop(std::uint16_t layer, const BackdropSpec& spec);
bool parse_backdrop(std::string_view payload, std::uint16_t& layer, BackdropSpec& spec);

// Vector display lists. Coordinates are layer pixels, y down from the top-left corner.
enum class OpKind : std::uint8_t { Rect = 1, Text = 2 };
enum DecoFlags : std::uint8_t { kDecoUnderline = 1, kDecoStrike = 2 };

// A content animation for one op, evaluated by the viewer every frame. With the list's animation
// time t (seconds): e = clamp((t - delay) / duration) (a step at `delay` if duration is 0), the op
// is offset by (1 - ease(e)) * (dx, dy) and its alpha scaled by
// alpha_from + (alpha_to - alpha_from) * clamp(e * alpha_rate), and it is scaled about its
// origin (its top-left corner, or its baseline origin) by scale_from + (1 - scale_from) * ease(e).
// Text also whitens by
// 0.85 * exp(-((t - flash_at) / flash_w)^2) when flash_w > 0, and shows random noise glyphs
// while t < noise_until. A rect with w_from >= 0 grows from that width to its own, by the same
// eased e (its left edge stays put).
enum class Ease : std::uint8_t { Linear = 0, Out = 1, Bounce = 2, InOut = 3 };

struct OpAnim {
    float delay = 0, duration = 0, dx = 0, dy = 0;
    Ease ease = Ease::Linear;
    float alpha_from = 1, alpha_rate = 1;
    float flash_at = 0, flash_w = 0;
    float noise_until = 0;
    float w_from = -1;  // rects: starting width (negative: no growth)
    float alpha_to = 1;    // the alpha it ends at (below alpha_from: it fades out)
    float scale_from = 1;  // the size it starts at (morph: the old slide's size)
    float h_from = -1;     // rects: starting height, growing from the top edge (negative: none)
};

struct DrawOp {
    OpKind kind = OpKind::Rect;
    bool animated = false;
    OpAnim anim;
    // Rect: a rounded rectangle, filled and/or outlined (colours RGBA, alpha 0 = none).
    float x = 0, y = 0, w = 0, h = 0, radius = 0;
    std::uint32_t fill = 0;
    std::uint32_t stroke = 0;
    float stroke_w = 0;
    // Text: glyphs of one font, size and colour; (x, y) is the baseline origin and xs the pen
    // position of every glyph relative to it. `w` is the run's advance width (for decorations).
    std::uint8_t font = 0;
    float size = 0;
    std::uint32_t color = 0;
    std::uint8_t deco = 0;
    std::u32string text;
    std::vector<float> xs;
    // Pulse group (1, 2, ...; 0 = none): the ops of a group swell and brighten together around
    // the group's centre, without end (see DrawList::pulse_period). While a slide is laid out the
    // server uses wider private keys; on the wire it fits in 16 bits.
    std::uint32_t pulse = 0;
    bool crawl = false;  // part of the list's crawl (positions are in the flat column)
    std::uint8_t marquee = 0;  // part of DrawList::marquees[marquee - 1] (0 = none)
    std::uint8_t fx_group = 0;  // inside DrawList::fx_groups[fx_group - 1] (0 = none: the slide's effects)
};

// A `::: effect` section: content effects of its own, applied to its ops only (layered over the
// rest of the slide in order).
struct FxGroup {
    std::uint16_t effects = 0;  // as BackdropSpec::effects
    float intensity = 1;
    float speed = 1;
    EffectParams params{};      // the content effects' slots are used
};

// A marquee: ops that scroll left at `speed` layer pixels per second, repeating every `period`
// pixels; the server lays out enough copies to cover the slide plus one period.
struct Marquee {
    float speed = 0;
    float period = 1;
};

struct DrawList {
    float width = 0;
    float height = 0;
    std::uint32_t clear = 0;  // RGBA background (alpha 0: transparent, for the overlay layer)
    std::vector<DrawOp> ops;
    // ops[chrome_from..] are chrome (footer, progress bar): drawn after the slide's shader effects
    // and kept still during flat transitions. Values past the end mean "no chrome".
    std::uint32_t chrome_from = 0xFFFFFFFFu;
    // Seconds since the content animation started when this list was made (negative: it starts
    // later). The viewer runs the clock from there. `anim_serial` tells restarts apart.
    float anim_time = 0;
    std::uint32_t anim_serial = 0;
    // Pulse groups: seconds per beat, and strength (1 = grow by 6 %, brighten a little).
    float pulse_period = 1.2f;
    float pulse_amount = 1.0f;
    // Crawl ops (DrawOp::crawl) are a column of text that rises from the bottom edge into the
    // distance on a plane leaning back by crawl_tilt degrees, at crawl_speed layer pixels per
    // second, from when the slide comes into view; crawl_loop starts it over once it is gone.
    float crawl_speed = 0.0f;
    float crawl_tilt = 60.0f;
    bool crawl_loop = false;
    std::vector<Marquee> marquees;
    std::vector<FxGroup> fx_groups;
};

std::string draw(std::uint16_t layer, const DrawList& list);
bool parse_draw(std::string_view payload, std::uint16_t& layer, DrawList& list);

enum FontFlags : std::uint8_t { kFontBold = 1, kFontItalic = 2, kFontSyntheticBold = 4, kFontSyntheticItalic = 8 };
std::string font(std::uint8_t id, std::uint8_t flags, std::string_view family, int face_index, std::string_view file_bytes);
// The same message from a font file compressed beforehand with deflate_font_file (servers cache
// that: compressing a large font for every viewer would hold up its first slide).
std::string font_precompressed(std::uint8_t id, std::uint8_t flags, std::string_view family, int face_index,
                               std::size_t raw_size, std::string_view compressed);
std::string deflate_font_file(std::string_view file_bytes);
bool parse_font(std::string_view payload, std::uint8_t& id, std::uint8_t& flags, std::string& family, int& face_index,
                std::string& file_bytes);

enum class FlatTransition : std::uint8_t {
    WipeLeft = 1, WipeRight, WipeUp, WipeDown, SlideLeft, SlideRight, SlideUp, SlideDown,
    Dissolve, Fade, Blinds, Iris, Matrix, Explode, Melt, ZoomIn, ZoomOut,
};
struct TransitionSpec {
    std::uint16_t from = 0;
    std::uint16_t to = 0;
    FlatTransition kind = FlatTransition::Fade;
    float duration = 0.6f;
    std::uint32_t seed = 0;
    // Play backwards: show the transition from `to` into `from` with its progress running from 1
    // down to 0 (going back undoes the transition that brought `from` on screen).
    bool reverse = false;
    // How much of it has already run (0..1): a transition turned round half-way starts there.
    float at = 0.0f;
};
std::string transition(const TransitionSpec& spec);
bool parse_transition(std::string_view payload, TransitionSpec& spec);

struct ReloadSpec {
    std::uint16_t slides = 0;
    float fade = 0.3f;
};
std::string reload(const ReloadSpec& spec);
bool parse_reload(std::string_view payload, ReloadSpec& spec);

std::string forget(const std::vector<std::uint32_t>& bitmaps);
bool parse_forget(std::string_view payload, std::vector<std::uint32_t>& bitmaps);

}  // namespace mds::proto
