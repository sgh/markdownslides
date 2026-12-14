// mdslides-view: the viewer of markdownslides. It draws what mdslides-server sends it.
//
// It knows nothing about decks or layouts. It reports its window size and zoom, forwards key
// presses, and draws what the server sends: fonts, display lists, pictures, backgrounds, motion
// tracks and transitions.

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include "connection.hpp"
#include "gl/gl_device.hpp"
#include "parse.hpp"
#include "presentation.hpp"
#include "protocol.hpp"
#include "renderer.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <print>
#include <string>
#include <string_view>
#include <vector>

#include <zlib.h>

namespace {

// --export without --size: the images' size.
constexpr int kExportWidth = 1920;
constexpr int kExportHeight = 1200;

struct Options {
    std::string host = "localhost";
    std::string port = "2323";
    int font_size = 18;  // text zoom: 18 = as designed; scaled by the monitor's content scale
    bool fullscreen = false;
    int width = 1280;
    int height = 800;
    bool size_given = false;  // --size: else an export is kExportWidth x kExportHeight
    // Testing aids: send these keys once the first slide is shown, then save a screenshot.
    std::string keys;
    std::string screenshot;
    double shot_after = 1.0;
    double keys_delay = 0.5;  // seconds after start before --keys are sent
    std::string then_keys;    // --then: more keys, sent keys_delay seconds after --keys (testing)
    double key_gap = 0.0;     // --key-gap: the --then keys one at a time, this far apart (testing)
    int resize_w = 0;         // --resize: resize the window to this when the keys are sent (testing)
    int resize_h = 0;
    bool stats = false;  // print frame rate and frame times once a second (turns vsync off)
    bool timing = false; // at vsync: report every frame that is not smooth, and a summary
    std::string export_dir;  // --export: save every slide, fully built, as DIR/slide-NN.png, then exit
};

struct App {
    Options options;
    GLFWwindow* window = nullptr;
    mdsv::Connection connection;
    std::unique_ptr<mdsv::GpuDevice> gpu;  // before the renderer, which draws with it
    mdsv::Renderer renderer;
    std::set<std::uint16_t> layers;  // layers the server has sent
    std::map<std::uint16_t, mds::Track> tracks;
    mds::proto::ViewSize sent_view;
    bool drawing_allowed = false;  // the renderer is ready, and drawing from callbacks is safe
    double last_frame_at = -1.0;   // when a frame was last swapped
    // The display's refresh period, learned from the swaps of continuous animation (vsync).
    double frame_period = 1.0 / 60.0;
    // The time the last frame was drawn for: frames in a row at vsync are drawn for when they
    // will be shown, one period after the previous swap, rather than for whenever the loop got
    // round to them; that varies by several milliseconds, and moving things then stutter.
    double frame_t = -1.0;
    bool frame_paced = false;  // the last frame was one of such a run
    // --timing on Wayland: what the compositor reports about each frame (presentation.hpp).
    mdsv::PresentationClock presentation;
    bool presentation_on = false;
    std::uint64_t frame_number = 0;
    bool shown_before = false;            // a frame has been reported shown ...
    std::uint64_t last_refresh_count = 0; // ... at this refresh (0 if the compositor has no counter)
    double last_shown_at = 0.0;           // ... at this time
    int screen_late = 0;                  // since the last summary: frames a refresh late or more
    int screen_dropped = 0;               // frames never shown
    int screen_frames = 0;
    double screen_error = 0.0;            // largest |shown - drawn for|, seconds
    double last_applied_at = -1.0; // when a batch of messages from the server was last applied
    std::uint32_t pong = 0;          // id of the last Pong received (0: none yet)
    bool exporting = false;          // --export: keyboard input is ignored
    int offscreen_w = 0;             // --export: frames are drawn off screen at this size; 0: window
    int offscreen_h = 0;
    bool vsync = true;             // swap interval 1 (off while the window is being resized)
    bool relayout_pending = false;  // a new size was sent; the server's new layout has not come yet
    bool view_sent = false;
    double resize_at = -1.0;  // debounce: send Resize at this time
    double content_scale = 1.0;
    int font_size = 18;
    bool redraw = true;
    bool bye = false;
    bool got_layer = false;
    std::chrono::steady_clock::time_point epoch = std::chrono::steady_clock::now();
    // In full screen the mouse cursor hides once it has been still for kCursorIdle seconds.
    double cursor_moved_at = 0.0;
    double cursor_x = -1.0;
    double cursor_y = -1.0;
    bool cursor_hidden = false;
    // windowed geometry to return to from fullscreen
    int saved_x = 0;
    int saved_y = 0;
    int saved_w = 0;
    int saved_h = 0;

    [[nodiscard]] double now() const {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - epoch).count();
    }
};

void print_usage() {
    std::println(
        "usage: mdslides-view [options] [host [port]]\n"
        "\n"
        "Viewer for an mdslides-server (default localhost 2323).\n"
        "\n"
        "options:\n"
        "      --font-size N      text zoom, 18 = 100 % (default 18)\n"
        "      --size WxH         window size (default 1280x800; for --export 1920x1200)\n"
        "  -F, --fullscreen       start full screen (toggle with F11)\n"
        "      --keys KEYS        send these keys after the first slide arrives; \\n = Enter (testing)\n"
        "      --keys-delay S     wait S seconds before sending --keys (default 0.5; testing)\n"
        "      --then KEYS        send these keys --keys-delay seconds after --keys (testing)\n"
        "      --key-gap S        send the --then keys one at a time, S seconds apart (testing)\n"
        "      --resize WxH       resize the window when the keys are sent (testing)\n"
        "      --screenshot FILE  save a PPM screenshot and exit (testing)\n"
        "      --after SECONDS    when to take the screenshot, after --keys were sent (default 1)\n"
        "      --export DIR       save every slide, fully built, as DIR/slide-01.png ..., then exit\n"
        "                         drawn off screen at --size, default 1920x1200 (no window), with a\n"
        "                         server started with --still so nothing moves\n"
        "      --stats            print frames per second and frame times (vsync off)\n"
        "      --timing           at vsync, report every frame that is not smooth (and why)\n"
        "  -h, --help             show this help\n"
        "\n"
        "keys: ? shows them on screen; o / Tab for the 3D overview, Ctrl +/-/0 to zoom text,\n"
        "F11 or Alt+Enter for full screen.");
}

bool parse_args(int argc, char** argv, Options& o) {
    int positional = 0;
    for (int i = 1; i < argc; ++i) {
        const std::string_view a = argv[i];
        const bool has_value = i + 1 < argc;
        if (a == "-h" || a == "--help") {
            print_usage();
            std::exit(0);
        } else if (a == "--font-size" && has_value) {
            if (!mds::parse_number_in(argv[++i], 6, 200, o.font_size)) {
                return false;
            }
        } else if (a == "--size" && has_value) {
            if (!mds::parse_size(argv[++i], 200, 150, o.width, o.height)) {
                return false;
            }
            o.size_given = true;
        } else if (a == "-F" || a == "--fullscreen") {
            o.fullscreen = true;
        } else if (a == "--stats") {
            o.stats = true;
        } else if (a == "--timing") {
            o.timing = true;
        } else if (a == "--keys-delay" && has_value) {
            if (!mds::parse_number_in(argv[++i], 0.0, 3600.0, o.keys_delay)) {
                return false;
            }
        } else if (a == "--resize" && has_value) {
            if (!mds::parse_size(argv[++i], 100, 100, o.resize_w, o.resize_h)) {
                return false;
            }
        } else if (a == "--keys" && has_value) {
            o.keys = argv[++i];
        } else if (a == "--then" && has_value) {
            o.then_keys = argv[++i];
        } else if (a == "--key-gap" && has_value) {
            o.key_gap = std::atof(argv[++i]);
        } else if (a == "--screenshot" && has_value) {
            o.screenshot = argv[++i];
        } else if (a == "--export" && has_value) {
            o.export_dir = argv[++i];
        } else if (a == "--after" && has_value) {
            if (!mds::parse_number_in(argv[++i], 0.0, 3600.0, o.shot_after)) {
                return false;
            }
        } else if (!a.empty() && a.front() != '-' && positional < 2) {
            (positional == 0 ? o.host : o.port) = std::string(a);
            ++positional;
        } else {
            std::println(stderr, "unknown or incomplete option: {}", a);
            return false;
        }
    }
    if (!o.export_dir.empty() && !o.size_given) {
        o.width = kExportWidth;
        o.height = kExportHeight;
    }
    return true;
}

void wake_main_loop() {
    glfwPostEmptyEvent();
}

// The size frames are drawn at: the window's framebuffer, or the off-screen one of an export.
void frame_size(const App& app, int& w, int& h) {
    if (app.offscreen_w > 0) {
        w = app.offscreen_w;
        h = app.offscreen_h;
        return;
    }
    glfwGetFramebufferSize(app.window, &w, &h);
}

mds::proto::ViewSize current_view(const App& app) {
    int w = 0;
    int h = 0;
    frame_size(app, w, h);
    mds::proto::ViewSize v;
    // The zoom travels as the text size (18 = 100 %); the server scales its text by it.
    v.text_px = std::max(6, static_cast<int>(app.font_size * app.content_scale + 0.5));
    v.view_w = std::max(1, w);
    v.view_h = std::max(1, h);
    return v;
}

void send_key(App& app, mds::KeyCode code, char32_t ch = 0) {
    mds::KeyEvent ev;
    ev.code = code;
    ev.ch = ch;
    app.connection.send(mds::proto::key(ev));
}

bool load_font(App& app) {
    app.resize_at = app.now();  // new zoom: tell the server right away
    app.redraw = true;
    return true;
}

// Draws the stage as it is at time t into the back buffer (the caller swaps). Returns false if
// the window has no area (minimised).
bool render_frame(App& app, double t, int& fw, int& fh) {
    fw = 0;
    fh = 0;
    frame_size(app, fw, fh);
    if (fw <= 0 || fh <= 0) {
        return false;
    }
    std::vector<mdsv::LayerInstance> instances;
    for (const auto& [id, track] : app.tracks) {
        if (id == mds::proto::kCameraTrack || app.layers.find(id) == app.layers.end()) {
            continue;
        }
        mdsv::LayerInstance inst;
        inst.id = id;
        inst.pose = track.at(t);
        instances.push_back(inst);
    }
    mds::Pose camera;
    const auto cam = app.tracks.find(mds::proto::kCameraTrack);
    if (cam != app.tracks.end()) {
        camera = cam->second.at(t);
    }
    // While the window changes size the slides are still laid out for the old one: the margin
    // shows the slide's background, never the space behind the slides.
    const bool resizing = app.resize_at >= 0.0 || app.relayout_pending;
    app.renderer.draw(camera, std::move(instances), mds::proto::kHudLayer, fw, fh, t, resizing);
    return true;
}

// Testing aids: types `keys` (\n = Enter, ESC = Esc).
void send_keys(App& app, const std::string& keys) {
    for (char c : keys) {
        if (c == '\n') {
            send_key(app, mds::KeyCode::Enter);
        } else if (c == '\x1b') {
            send_key(app, mds::KeyCode::Escape);
        } else {
            send_key(app, mds::KeyCode::Char, static_cast<char32_t>(static_cast<unsigned char>(c)));
        }
    }
}

// --timing: what the compositor has said about the frames since the last call. A frame shown
// more than one refresh after the one before it left that one on screen longer: moving things
// stop for a refresh and then jump (it can look like going backwards). A dropped frame is never
// seen at all.
void report_presentation(App& app) {
    std::vector<mdsv::PresentationClock::Report> reports;
    app.presentation.collect(reports);
    for (const mdsv::PresentationClock::Report& r : reports) {
        ++app.screen_frames;
        if (!r.shown) {
            ++app.screen_dropped;
            std::println(stderr, "{:9.3f}  on screen: frame {} (drawn for {:.3f}) was dropped by the compositor",
                         app.now(), r.frame, r.draw_t);
            continue;
        }
        if (r.timed) {
            app.screen_error = std::max(app.screen_error, std::abs(r.shown_at - r.draw_t));
        }
        // How many refreshes after the frame before: from the display's counter, or (KWin has
        // none) from the times.
        std::uint64_t refreshes = 1;
        if (app.shown_before && r.refresh_count != 0 && app.last_refresh_count != 0) {
            refreshes = r.refresh_count - app.last_refresh_count;
        } else if (app.shown_before && r.timed && r.refresh > 0.0) {
            refreshes = static_cast<std::uint64_t>(std::max(0.0, std::round((r.shown_at - app.last_shown_at) / r.refresh)));
        }
        if (app.shown_before && refreshes > 1) {
            ++app.screen_late;
            std::println(stderr,
                         "{:9.3f}  on screen: frame {} came {} refreshes after the one before, which stayed on screen "
                         "that long; shown {:+.1f} ms from the time it was drawn for",
                         r.timed ? r.shown_at : app.now(), r.frame, refreshes,
                         r.timed ? 1000.0 * (r.shown_at - r.draw_t) : 0.0);
        }
        app.shown_before = true;
        app.last_refresh_count = r.refresh_count;
        app.last_shown_at = r.shown_at;
    }
}

// --export: shows slide `index` (0-based) fully built, wherever the presenter is: Home and
// PageUp for the first slide, else a jump to the slide before it and PageDown. Then a Ping, whose
// Pong says it has all arrived. Returns the Ping's id.
std::uint32_t export_show(App& app, int index, std::uint32_t last_ping) {
    if (index == 0) {
        send_key(app, mds::KeyCode::Home);
        send_key(app, mds::KeyCode::PageUp);
    } else {
        send_key(app, mds::KeyCode::Escape);  // drops a half-typed slide number
        send_keys(app, std::to_string(index) + "\n");
        send_key(app, mds::KeyCode::PageDown);
    }
    app.connection.send(mds::proto::ping(last_ping + 1));
    return last_ping + 1;
}

// A size or refresh event. Normally the main loop draws the next frame, once for however many
// events came in. Some platforms run their own event loop for the length of a resize drag, and
// ours stops: when no frame has been drawn for a while, draw straight from the callback, so the
// picture keeps following the window.
void redraw_now(App& app) {
    app.redraw = true;
    if (!app.drawing_allowed || app.now() - app.last_frame_at < 1.0 / 30.0) {
        return;
    }
    int fw = 0;
    int fh = 0;
    if (render_frame(app, app.now(), fw, fh) && app.offscreen_w == 0) {
        app.gpu->present();
        app.last_frame_at = app.now();
        app.redraw = false;
    }
}

constexpr double kCursorIdle = 1.0;  // seconds without mouse movement before it hides

void show_cursor(App& app, bool show) {
    if (app.cursor_hidden == !show) {
        return;
    }
    app.cursor_hidden = !show;
    glfwSetInputMode(app.window, GLFW_CURSOR, show ? GLFW_CURSOR_NORMAL : GLFW_CURSOR_HIDDEN);
}

void on_cursor_pos(GLFWwindow* window, double x, double y) {
    App& app = *static_cast<App*>(glfwGetWindowUserPointer(window));
    if (x == app.cursor_x && y == app.cursor_y) {
        return;  // reported without moving (the window changed under it)
    }
    app.cursor_x = x;
    app.cursor_y = y;
    app.cursor_moved_at = app.now();
    show_cursor(app, true);
}

// Hides the cursor in full screen once it has been still long enough, shows it otherwise.
// Returns the seconds until it is due to hide, or -1 if nothing is pending.
double update_cursor(App& app, double t) {
    if (glfwGetWindowMonitor(app.window) == nullptr) {
        show_cursor(app, true);
        return -1.0;
    }
    if (app.cursor_hidden) {
        return -1.0;
    }
    const double left = app.cursor_moved_at + kCursorIdle - t;
    if (left <= 0.0) {
        show_cursor(app, false);
        return -1.0;
    }
    return left;
}

void toggle_fullscreen(App& app) {
    app.cursor_moved_at = app.now();  // the cursor hides a moment after entering full screen
    GLFWmonitor* monitor = glfwGetWindowMonitor(app.window);
    if (monitor != nullptr) {
        glfwSetWindowMonitor(app.window, nullptr, app.saved_x, app.saved_y, app.saved_w, app.saved_h, 0);
        return;
    }
    glfwGetWindowPos(app.window, &app.saved_x, &app.saved_y);
    glfwGetWindowSize(app.window, &app.saved_w, &app.saved_h);
    monitor = glfwGetPrimaryMonitor();
    const GLFWvidmode* mode = glfwGetVideoMode(monitor);
    glfwSetWindowMonitor(app.window, monitor, 0, 0, mode->width, mode->height, mode->refreshRate);
}

void on_key(GLFWwindow* window, int key, int /*scancode*/, int action, int mods) {
    App& app = *static_cast<App*>(glfwGetWindowUserPointer(window));
    if (app.exporting || (action != GLFW_PRESS && action != GLFW_REPEAT)) {
        return;
    }
    const bool ctrl = (mods & GLFW_MOD_CONTROL) != 0;
    const bool alt = (mods & GLFW_MOD_ALT) != 0;
    if (key == GLFW_KEY_F11 || (alt && key == GLFW_KEY_ENTER)) {
        toggle_fullscreen(app);
        return;
    }
    if (ctrl) {
        if (key == GLFW_KEY_EQUAL || key == GLFW_KEY_KP_ADD) {
            app.font_size = std::min(200, app.font_size + 2);
            load_font(app);
        } else if (key == GLFW_KEY_MINUS || key == GLFW_KEY_KP_SUBTRACT) {
            app.font_size = std::max(6, app.font_size - 2);
            load_font(app);
        } else if (key == GLFW_KEY_0) {
            app.font_size = app.options.font_size;
            load_font(app);
        } else if (key == GLFW_KEY_C) {
            send_key(app, mds::KeyCode::Interrupt);
        } else if (key == GLFW_KEY_L) {
            send_key(app, mds::KeyCode::Char, U'\x0c');
        }
        return;
    }
    switch (key) {
        case GLFW_KEY_RIGHT: send_key(app, mds::KeyCode::Right); break;
        case GLFW_KEY_LEFT: send_key(app, mds::KeyCode::Left); break;
        case GLFW_KEY_UP: send_key(app, mds::KeyCode::Up); break;
        case GLFW_KEY_DOWN: send_key(app, mds::KeyCode::Down); break;
        case GLFW_KEY_PAGE_UP: send_key(app, mds::KeyCode::PageUp); break;
        case GLFW_KEY_PAGE_DOWN: send_key(app, mds::KeyCode::PageDown); break;
        case GLFW_KEY_HOME: send_key(app, mds::KeyCode::Home); break;
        case GLFW_KEY_END: send_key(app, mds::KeyCode::End); break;
        case GLFW_KEY_ENTER:
        case GLFW_KEY_KP_ENTER: send_key(app, mds::KeyCode::Enter); break;
        case GLFW_KEY_BACKSPACE: send_key(app, mds::KeyCode::Backspace); break;
        case GLFW_KEY_ESCAPE: send_key(app, mds::KeyCode::Escape); break;
        case GLFW_KEY_TAB: send_key(app, mds::KeyCode::Char, U'\t'); break;
        default: break;
    }
}

void on_char(GLFWwindow* window, unsigned int codepoint) {
    App& app = *static_cast<App*>(glfwGetWindowUserPointer(window));
    if (app.exporting) {
        return;
    }
    send_key(app, mds::KeyCode::Char, static_cast<char32_t>(codepoint));
}

void on_framebuffer_size(GLFWwindow* window, int /*w*/, int /*h*/) {
    App& app = *static_cast<App*>(glfwGetWindowUserPointer(window));
    app.resize_at = app.now() + 0.12;  // wait for the drag to settle before re-laying out the stage
    redraw_now(app);
}

void on_content_scale(GLFWwindow* window, float /*xscale*/, float yscale) {
    App& app = *static_cast<App*>(glfwGetWindowUserPointer(window));
    app.content_scale = std::max(0.5, static_cast<double>(yscale));
    load_font(app);
}

void on_refresh(GLFWwindow* window) {
    App& app = *static_cast<App*>(glfwGetWindowUserPointer(window));
    redraw_now(app);
}

// Applies one server message. Returns false if the connection should be dropped.
bool apply_message(App& app, const mdsv::Message& m) {
    switch (m.type) {
        case mds::proto::MsgType::Welcome: {
            std::string title;
            if (!mds::proto::parse_welcome(m.payload, title)) {
                std::println(stderr, "server speaks a different protocol version");
                return false;
            }
            glfwSetWindowTitle(app.window, title.empty() ? "markdownslides" : title.c_str());
            return true;
        }
        case mds::proto::MsgType::Reset:
            app.layers.clear();
            app.tracks.clear();
            app.renderer.clear_layers();
            return true;
        case mds::proto::MsgType::Reload: {
            app.relayout_pending = false;  // the new layout follows in this batch
            mds::proto::ReloadSpec spec;
            if (!mds::proto::parse_reload(m.payload, spec)) {
                std::println(stderr, "bad reload message from server");
                return false;
            }
            // Keep everything on screen; the new content replaces it as it arrives.
            for (auto it = app.layers.begin(); it != app.layers.end();) {
                it = (*it != mds::proto::kHudLayer && *it >= spec.slides) ? app.layers.erase(it) : std::next(it);
            }
            for (auto it = app.tracks.begin(); it != app.tracks.end();) {
                const bool slide = it->first != mds::proto::kHudLayer && it->first != mds::proto::kCameraTrack;
                it = (slide && it->first >= spec.slides) ? app.tracks.erase(it) : std::next(it);
            }
            app.renderer.begin_reload(spec, app.now());
            return true;
        }
        case mds::proto::MsgType::Forget: {
            std::vector<std::uint32_t> ids;
            if (!mds::proto::parse_forget(m.payload, ids)) {
                std::println(stderr, "bad forget message from server");
                return false;
            }
            app.renderer.forget_bitmaps(ids);
            return true;
        }
        case mds::proto::MsgType::Draw: {
            std::uint16_t id = 0;
            mds::proto::DrawList list;
            if (!mds::proto::parse_draw(m.payload, id, list)) {
                std::println(stderr, "bad display list from server");
                return false;
            }
            app.renderer.set_draw(id, std::move(list), app.now());
            app.layers.insert(id);
            if (id != mds::proto::kHudLayer) {
                app.got_layer = true;
            }
            return true;
        }
        case mds::proto::MsgType::Font: {
            std::uint8_t id = 0;
            std::uint8_t flags = 0;
            std::string family;
            int index = 0;
            std::string bytes;
            if (!mds::proto::parse_font(m.payload, id, flags, family, index, bytes)) {
                std::println(stderr, "bad font from server");
                return false;
            }
            const bool replaced = app.renderer.fonts().get(id) != nullptr;
            if (!app.renderer.fonts().add(id, flags, family, index, std::move(bytes))) {
                std::println(stderr, "cannot load font {} ({})", static_cast<int>(id), family);
            }
            if (replaced) {
                app.renderer.reset_glyphs();  // the deck changed its fonts: cached glyphs are stale
            }
            // A new font changes nothing drawn yet: the server sends fonts before the content
            // that uses them.
            return true;
        }
        case mds::proto::MsgType::Transition: {
            mds::proto::TransitionSpec spec;
            if (!mds::proto::parse_transition(m.payload, spec)) {
                std::println(stderr, "bad transition from server");
                return false;
            }
            app.renderer.start_transition(spec, app.now());
            return true;
        }
        case mds::proto::MsgType::Stage: {
            std::vector<mds::proto::TrackUpdate> updates;
            if (!mds::proto::parse_stage(m.payload, updates)) {
                std::println(stderr, "bad stage message from server");
                return false;
            }
            const double t = app.now();
            for (mds::proto::TrackUpdate& u : updates) {
                for (mds::Motion& motion : u.motions) {
                    motion.start += t;
                }
                app.tracks[u.id].set(u.motions, t);
            }
            return true;
        }
        case mds::proto::MsgType::Bitmap: {
            std::uint32_t id = 0;
            int w = 0;
            int h = 0;
            std::vector<std::uint8_t> rgba;
            if (!mds::proto::parse_bitmap(m.payload, id, w, h, rgba)) {
                std::println(stderr, "bad bitmap from server");
                return false;
            }
            app.renderer.set_bitmap(id, w, h, rgba);
            return true;
        }
        case mds::proto::MsgType::Graphics: {
            std::uint16_t layer = 0;
            std::vector<mds::proto::GraphicItem> items;
            if (!mds::proto::parse_graphics(m.payload, layer, items)) {
                std::println(stderr, "bad graphics from server");
                return false;
            }
            app.renderer.set_graphics(layer, std::move(items));
            return true;
        }
        case mds::proto::MsgType::Backdrop: {
            std::uint16_t layer = 0;
            mds::proto::BackdropSpec spec;
            if (!mds::proto::parse_backdrop(m.payload, layer, spec)) {
                std::println(stderr, "bad backdrop from server");
                return false;
            }
            app.renderer.set_backdrop(layer, spec);
            return true;
        }
        case mds::proto::MsgType::Bye: app.bye = true; return true;
        case mds::proto::MsgType::Sync: return true;
        case mds::proto::MsgType::Pause: {
            bool paused = false;
            if (mds::proto::parse_pause(m.payload, paused)) {
                app.renderer.set_paused(paused, app.now());
            }
            return true;
        }
        case mds::proto::MsgType::Pong: {
            std::uint32_t id = 0;
            if (mds::proto::parse_ping_id(m.payload, id)) {
                app.pong = id;
            }
            return true;
        }
        default: return true;  // newer message types are ignored
    }
}

bool write_ppm(const std::string& path, int w, int h, const std::vector<std::uint8_t>& rgb) {
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        return false;
    }
    out << "P6\n" << w << ' ' << h << "\n255\n";
    for (int y = h - 1; y >= 0; --y) {  // read_pixels rows are bottom-up
        out.write(reinterpret_cast<const char*>(rgb.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w) * 3),
                  static_cast<std::streamsize>(w) * 3);
    }
    return static_cast<bool>(out);
}

// PNG: 8-bit RGB, rows from the bottom-up read_pixels flipped. zlib does the compression and CRCs.
void put_u32(std::string& out, std::uint32_t v) {
    out.push_back(static_cast<char>((v >> 24) & 0xFF));
    out.push_back(static_cast<char>((v >> 16) & 0xFF));
    out.push_back(static_cast<char>((v >> 8) & 0xFF));
    out.push_back(static_cast<char>(v & 0xFF));
}

void put_chunk(std::string& out, const char* type, const std::string& data) {
    put_u32(out, static_cast<std::uint32_t>(data.size()));
    const std::string body = std::string(type, 4) + data;
    out += body;
    put_u32(out, static_cast<std::uint32_t>(
                     crc32(0L, reinterpret_cast<const Bytef*>(body.data()), static_cast<uInt>(body.size()))));
}

bool write_png(const std::string& path, int w, int h, const std::vector<std::uint8_t>& rgb) {
    const std::size_t row = static_cast<std::size_t>(w) * 3;
    std::vector<std::uint8_t> raw;
    raw.reserve((row + 1) * static_cast<std::size_t>(h));
    // Rows bottom-up (read_pixels order), each with the Up filter (the difference to the row above):
    // with zlib's fastest level, a slide packs about as small as unfiltered at level 6, and many
    // times faster.
    const std::uint8_t* above = nullptr;
    for (int y = h - 1; y >= 0; --y) {
        const std::uint8_t* src = rgb.data() + static_cast<std::size_t>(y) * row;
        raw.push_back(above == nullptr ? 0 : 2);
        for (std::size_t i = 0; i < row; ++i) {
            raw.push_back(above == nullptr ? src[i] : static_cast<std::uint8_t>(src[i] - above[i]));
        }
        above = src;
    }
    uLongf packed_size = compressBound(static_cast<uLong>(raw.size()));
    std::vector<std::uint8_t> packed(packed_size);
    if (compress2(packed.data(), &packed_size, raw.data(), static_cast<uLong>(raw.size()), 1) != Z_OK) {
        return false;
    }
    std::string png("\x89PNG\r\n\x1a\n", 8);
    std::string ihdr;
    put_u32(ihdr, static_cast<std::uint32_t>(w));
    put_u32(ihdr, static_cast<std::uint32_t>(h));
    ihdr += std::string("\x08\x02\x00\x00\x00", 5);  // 8 bits, RGB, deflate, adaptive filters, no interlace
    put_chunk(png, "IHDR", ihdr);
    put_chunk(png, "IDAT", std::string(reinterpret_cast<const char*>(packed.data()), packed_size));
    put_chunk(png, "IEND", std::string());
    std::ofstream out(path, std::ios::binary);
    out.write(png.data(), static_cast<std::streamsize>(png.size()));
    return static_cast<bool>(out);
}

// The number of slides: every slide has a track on the stage.
int slide_count(const App& app) {
    int n = 0;
    for (const auto& [id, track] : app.tracks) {
        n += (id != mds::proto::kHudLayer && id != mds::proto::kCameraTrack) ? 1 : 0;
    }
    return n;
}

int run(App& app) {
    const Options& o = app.options;
    if (!o.export_dir.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(o.export_dir, ec);
        if (!std::filesystem::is_directory(o.export_dir, ec)) {
            std::println(stderr, "cannot create {}", o.export_dir);
            return 1;
        }
    }
    if (glfwInit() == GLFW_FALSE) {
        std::println(stderr, "cannot initialise GLFW");
        return 1;
    }
    mdsv::gl_window_hints();  // the graphics backend: OpenGL (gl/gl_device.hpp)
    glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_TRUE);
    if (!o.export_dir.empty()) {
        // An export draws off screen: its window only carries the graphics context, never shown.
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    }
    app.window = glfwCreateWindow(o.width, o.height, "markdownslides", nullptr, nullptr);
    if (app.window == nullptr) {
        std::println(stderr, "cannot create a window (OpenGL 3.3)");
        glfwTerminate();
        return 1;
    }
    glfwSetWindowUserPointer(app.window, &app);
    // A first guess at the refresh period (frames at vsync refine it): the main monitor's rate.
    GLFWmonitor* monitor = glfwGetPrimaryMonitor();
    const GLFWvidmode* mode = monitor != nullptr ? glfwGetVideoMode(monitor) : nullptr;
    if (mode != nullptr && mode->refreshRate >= 20 && mode->refreshRate <= 500) {
        app.frame_period = 1.0 / mode->refreshRate;
    }
    app.gpu = mdsv::make_gl_device(app.window);
    app.gpu->set_vsync(!o.stats);
    app.renderer.attach(*app.gpu);
    // (Not for --timing: waiting for the GPU after every layer changes the timing it watches.)
    app.renderer.set_profiling(o.stats);
    if (o.timing) {
        timespec mono{};
        clock_gettime(CLOCK_MONOTONIC, &mono);
        const double offset = static_cast<double>(mono.tv_sec) + static_cast<double>(mono.tv_nsec) * 1e-9 - app.now();
        app.presentation_on = app.presentation.attach(app.window, offset);
        std::println(stderr, "--timing: {}", app.presentation_on
                                                  ? "the compositor reports when each frame is shown"
                                                  : "frames as the viewer sees them (no presentation feedback here)");
    }
    float sx = 1.0f;
    float sy = 1.0f;
    glfwGetWindowContentScale(app.window, &sx, &sy);
    app.content_scale = std::max(0.5, static_cast<double>(sy));
    if (!o.export_dir.empty()) {
        app.offscreen_w = o.width;  // the images are exactly --size, text at 100 %
        app.offscreen_h = o.height;
        app.content_scale = 1.0;
    }
    app.font_size = o.font_size;

    int code = 0;
    {
        std::string error;
        if (!app.gpu->init(error) ||
            (app.offscreen_w > 0 && !app.gpu->set_offscreen(app.offscreen_w, app.offscreen_h, 4, error))) {
            std::println(stderr, "{}", error);
            code = 1;
        } else if (!load_font(app)) {
            code = 1;
        } else if (!app.connection.open(o.host, o.port, error)) {
            std::println(stderr, "{}", error);
            code = 1;
        }
    }
    if (code != 0) {
        app.gpu->release();
        glfwDestroyWindow(app.window);
        glfwTerminate();
        return code;
    }

    glfwSetKeyCallback(app.window, on_key);
    glfwSetCharCallback(app.window, on_char);
    glfwSetFramebufferSizeCallback(app.window, on_framebuffer_size);
    glfwSetWindowContentScaleCallback(app.window, on_content_scale);
    glfwSetWindowRefreshCallback(app.window, on_refresh);
    glfwSetCursorPosCallback(app.window, on_cursor_pos);
    if (o.fullscreen) {
        toggle_fullscreen(app);
    }

    app.sent_view = current_view(app);
    app.connection.send(mds::proto::hello(app.sent_view));
    app.view_sent = true;
    app.resize_at = -1.0;
    app.connection.start(wake_main_loop);
    app.drawing_allowed = true;

    double keys_sent_at = -1.0;
    double then_sent_at = -1.0;
    std::size_t then_count = 0;  // --key-gap: --then keys sent so far
    const bool exporting = !o.export_dir.empty();
    app.exporting = exporting;
    int export_index = -1;  // the slide being exported; -1: not started
    double export_key_at = -1.0;
    std::uint32_t export_ping = 0;  // the Ping sent after the key; its Pong says the slide is in
    int export_frames = 0;          // frames drawn since then with nothing left to arrive

    double shot_base = -1.0;
    // --timing: frames since the last summary, and how many of them were not smooth.
    double timing_since = app.now();
    int timing_frames = 0;
    int timing_rough = 0;
    std::size_t timing_messages = 0;  // messages applied since the last frame
    double stats_since = app.now();
    int stats_frames = 0;
    double stats_total = 0.0;
    double stats_worst = 0.0;
    std::vector<mdsv::Message> inbox;
    std::vector<mdsv::Message> batch;  // received, waiting for the Sync that completes its batch
    double batch_since = -1.0;
    while (glfwWindowShouldClose(app.window) == GLFW_FALSE && !app.bye) {
        std::string error;
        inbox.clear();
        const bool open = app.connection.take(inbox, error);
        for (mdsv::Message& m : inbox) {
            batch.push_back(std::move(m));
        }
        // Apply whole batches only: a slide change (camera, content, transition) must land in
        // one frame. A batch still incomplete after a quarter of a second is applied anyway.
        std::size_t ready = 0;
        for (std::size_t i = 0; i < batch.size(); ++i) {
            if (batch[i].type == mds::proto::MsgType::Sync) {
                ready = i + 1;
            }
        }
        if (!batch.empty() && batch_since < 0.0) {
            batch_since = app.now();
        }
        if (ready == 0 && !batch.empty() && (app.now() - batch_since > 0.25 || !open)) {
            ready = batch.size();
        }
        timing_messages += ready;
        for (std::size_t i = 0; i < ready; ++i) {
            if (!apply_message(app, batch[i])) {
                code = 1;
                glfwSetWindowShouldClose(app.window, GLFW_TRUE);
                break;
            }
            app.redraw = true;
        }
        if (ready > 0) {
            app.last_applied_at = app.now();
            batch.erase(batch.begin(), batch.begin() + static_cast<std::ptrdiff_t>(ready));
            batch_since = batch.empty() ? -1.0 : app.now();
        }
        if (!open) {
            if (!app.bye) {
                std::println(stderr, "connection closed{}{}", error.empty() ? "" : ": ", error);
                code = error.empty() ? 0 : 1;
            }
            break;
        }

        const double t = app.now();
        if (app.resize_at >= 0.0 && t >= app.resize_at) {
            app.resize_at = -1.0;
            const mds::proto::ViewSize v = current_view(app);
            if (v.text_px != app.sent_view.text_px || v.view_w != app.sent_view.view_w ||
                v.view_h != app.sent_view.view_h) {
                app.sent_view = v;
                app.relayout_pending = true;
                app.connection.send(mds::proto::resize(v));
            }
        }
        if ((!o.keys.empty() || o.resize_w > 0) && keys_sent_at < 0.0 && app.got_layer && t > o.keys_delay) {
            if (o.resize_w > 0) {
                glfwSetWindowSize(app.window, o.resize_w, o.resize_h);
            }
            send_keys(app, o.keys);
            keys_sent_at = t;
        }
        if (!o.then_keys.empty() && keys_sent_at >= 0.0 && then_sent_at < 0.0 &&
            t > keys_sent_at + o.keys_delay + o.key_gap * static_cast<double>(then_count)) {
            if (o.key_gap > 0.0) {
                send_keys(app, o.then_keys.substr(then_count, 1));  // like a person pressing them
                ++then_count;
            }
            if (o.key_gap <= 0.0) {
                send_keys(app, o.then_keys);
            }
            if (o.key_gap <= 0.0 || then_count >= o.then_keys.size()) {
                then_sent_at = t;
            }
        }

        bool moving = false;
        for (const auto& [id, track] : app.tracks) {
            if (track.busy(t)) {
                moving = true;
                break;
            }
        }
        // --export: each slide is shown fully built (export_show) and saved once its updates
        // have all arrived and nothing moves.
        bool export_now = false;
        if (exporting) {
            app.redraw = true;
            if (export_index < 0 && app.got_layer) {
                export_ping = export_show(app, 0, export_ping);
                export_index = 0;
                export_key_at = t;
                export_frames = 0;
            }
            if (export_index >= 0 && !moving && batch.empty() && app.pong == export_ping) {
                ++export_frames;  // the server has sent all the key caused, and it is applied
            }
            // Two frames once the slide is in (the first may still upload what arrived); a server
            // that does not answer Pings gets the slide when it has been quiet for a while.
            const bool quiet = app.pong == 0 && !moving && t - export_key_at > 0.4 && t - app.last_applied_at > 0.3;
            export_now = export_index >= 0 && (export_frames >= 2 || quiet);
        }
        if (app.redraw || moving || app.renderer.needs_animation(t)) {
            int fw = 0;
            int fh = 0;
            // At vsync, right after a swap: this frame is shown one refresh after it (see
            // App::frame_t). The time never goes back, nor more than a period ahead of the clock.
            double draw_t = t;
            const bool paced = app.vsync && !o.stats && app.last_frame_at >= 0.0 &&
                               t - app.last_frame_at < 1.5 * app.frame_period;
            if (paced) {
                double next = app.last_frame_at + app.frame_period;
                if (app.frame_paced) {
                    // In a run: whole periods after the last frame, so one swap that came back a
                    // little early or late does not shift the picture.
                    // A tenth of the difference is taken back each frame, so the two cannot drift
                    // apart (the period is only an estimate).
                    const double steps = std::max(1.0, std::round((next - app.frame_t) / app.frame_period));
                    const double even = app.frame_t + steps * app.frame_period;
                    next = even + (next - even) * 0.1;
                }
                draw_t = std::clamp(next, std::max(app.frame_t, t - app.frame_period), t + app.frame_period);
            }
            const double previous_draw_t = app.frame_t;
            if (render_frame(app, draw_t, fw, fh)) {
                app.frame_t = draw_t;
                const double built = app.now();
                if (!o.screenshot.empty() && shot_base < 0.0 && app.got_layer && ((o.keys.empty() && o.resize_w == 0) || keys_sent_at >= 0.0) &&
                    (o.then_keys.empty() || then_sent_at >= 0.0)) {
                    shot_base = t;  // the first slide is in (and the keys were sent)
                }
                if (export_now) {
                    std::vector<std::uint8_t> rgb;
                    app.gpu->read_pixels(fw, fh, rgb);
                    const int count = slide_count(app);
                    const std::string file = std::format("{}/slide-{:0{}}.png", o.export_dir, export_index + 1,
                                                         count >= 100 ? 3 : 2);
                    if (!write_png(file, fw, fh, rgb)) {
                        std::println(stderr, "cannot write {}", file);
                        code = 1;
                        break;
                    }
                    if (export_index + 1 >= count) {
                        std::println("exported {} slide(s) to {}", count, o.export_dir);
                        break;
                    }
                    ++export_index;
                    export_ping = export_show(app, export_index, export_ping);
                    export_key_at = app.now();
                    export_frames = 0;
                }
                if (shot_base >= 0.0 && t >= shot_base + o.shot_after) {
                    std::vector<std::uint8_t> rgb;
                    app.gpu->read_pixels(fw, fh, rgb);
                    if (!write_ppm(o.screenshot, fw, fh, rgb)) {
                        std::println(stderr, "cannot write {}", o.screenshot);
                        code = 1;
                    }
                    break;
                }
                if (o.stats) {
                    app.gpu->finish();  // count the GPU's work in the frame time
                    const double spent = app.now() - t;
                    ++stats_frames;
                    stats_total += spent;
                    stats_worst = std::max(stats_worst, spent);
                    if (spent > 0.008 && t > 1.0) {
                        std::println(stderr, "  slow frame {:.1f} ms: {}", 1000.0 * spent, app.renderer.profile());
                    }
                    if (t - stats_since >= 1.0) {
                        std::println(stderr, "{:5.0f} fps  frame {:6.2f} ms avg {:6.2f} ms worst",
                                     stats_frames / (t - stats_since), 1000.0 * stats_total / stats_frames,
                                     1000.0 * stats_worst);
                        stats_since = t;
                        stats_frames = 0;
                        stats_total = 0.0;
                        stats_worst = 0.0;
                    }
                }
                if (app.presentation_on) {
                    app.presentation.before_swap(++app.frame_number, draw_t);
                }
                app.gpu->present();
                const double swapped = app.now();
                // Learn the refresh period from back-to-back swaps (a slow frame is left out).
                const double interval = swapped - app.last_frame_at;
                if (paced && app.frame_paced && interval > 0.003 && interval < 1.3 * app.frame_period) {
                    app.frame_period += (interval - app.frame_period) * 0.05;
                }
                if (o.timing) {
                    // Smooth: shown one refresh after the last frame, and drawn for a moment one
                    // refresh after the last one's. Anything else is reported with what it cost.
                    ++timing_frames;
                    const double step = draw_t - previous_draw_t;
                    const double period = app.frame_period;
                    if (app.frame_paced && (interval > 1.4 * period || std::abs(step - period) > 0.25 * period)) {
                        ++timing_rough;
                        std::println(stderr,
                                     "{:9.3f}  not smooth: shown {:.1f} ms after the last frame, moved {:.1f} ms "
                                     "(refresh {:.2f} ms); waited {:.1f} ms before drawing, built in {:.1f} ms, "
                                     "{} message(s) in",
                                     swapped, 1000.0 * interval, 1000.0 * step, 1000.0 * period,
                                     1000.0 * (t - app.last_frame_at), 1000.0 * (built - t), timing_messages);
                    } else if (!paced && app.frame_paced) {
                        ++timing_rough;
                        std::println(stderr, "{:9.3f}  not smooth: no frame for {:.1f} ms (the loop was busy or idle)",
                                     swapped, 1000.0 * (t - app.last_frame_at));
                    }
                    if (app.presentation_on) {
                        report_presentation(app);
                    }
                    if (swapped - timing_since >= 5.0) {
                        std::println(stderr, "{:9.3f}  {} frames in {:.1f} s, {} not smooth, refresh {:.2f} ms", swapped,
                                     timing_frames, swapped - timing_since, timing_rough, 1000.0 * period);
                        if (app.presentation_on) {
                            std::println(stderr,
                                         "           on screen: {} frames, {} a refresh late or more, {} dropped; "
                                         "shown within {:.1f} ms of the time drawn for",
                                         app.screen_frames, app.screen_late, app.screen_dropped,
                                         1000.0 * app.screen_error);
                            app.screen_frames = 0;
                            app.screen_late = 0;
                            app.screen_dropped = 0;
                            app.screen_error = 0.0;
                        }
                        timing_since = swapped;
                        timing_frames = 0;
                        timing_rough = 0;
                    }
                    timing_messages = 0;
                }
                app.frame_paced = paced;
                app.last_frame_at = swapped;
            }
            app.redraw = false;
        }
        const double cursor_due = update_cursor(app, app.now());
        // While the window is being resized, frames must not wait for the display: a drag sends
        // many size events, and the picture falls behind the mouse if each one waits for vsync.
        const bool resizing = app.resize_at >= 0.0 || app.relayout_pending;
        // An export does not wait for the display either.
        if (!o.stats && (resizing || exporting) == app.vsync) {
            app.vsync = !(resizing || exporting);
            app.gpu->set_vsync(app.vsync);
        }

        if (moving || app.renderer.needs_animation(t) || !o.screenshot.empty() || exporting) {
            glfwPollEvents();  // swap interval paces the loop
            if ((!o.screenshot.empty() || exporting) && !moving) {
                glfwWaitEventsTimeout(0.01);
                app.redraw = true;
            }
        } else if (app.resize_at >= 0.0) {
            glfwWaitEventsTimeout(std::max(0.0, app.resize_at - t));
        } else {
            double wait = batch.empty() ? 0.5 : 0.05;  // a partial batch has a deadline
            if (cursor_due >= 0.0) {
                wait = std::min(wait, cursor_due + 0.01);  // wake to hide the cursor on time
            }
            glfwWaitEventsTimeout(wait);
        }
    }

    app.drawing_allowed = false;
    app.renderer.release();
    app.gpu->release();
    glfwDestroyWindow(app.window);
    glfwTerminate();
    return code;
}

}  // namespace

int main(int argc, char** argv) {
    App app;
    if (!parse_args(argc, argv, app.options)) {
        print_usage();
        return 64;
    }
    return run(app);
}
