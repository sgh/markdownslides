#include "deck.hpp"
#include "deck_source.hpp"
#include "effect_params.hpp"
#include "effects.hpp"
#include "log.hpp"
#include "render.hpp"
#include "server.hpp"
#include "terminal.hpp"

#include <atomic>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <print>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

namespace {

std::atomic<bool> g_shutdown{false};

extern "C" void on_signal(int /*sig*/) {
    g_shutdown.store(true);
}

struct Options {
    std::string file;
    ts::ServerOptions server;
    bool local = false;
    std::vector<std::string> viewer_args;  // after "--", passed to telnetslides-view with --local
    bool check = false;
    bool still = false;        // --still: no motion at all (see ts::make_still)
    std::string export_dir;    // --export: every slide as a PNG, through a local GPU viewer
    int dump = 0;              // slide number
    bool text = false;         // --text: every slide's words as plain text
    bool ansi = false;
    double at = 0.0;
    int width = 80;
    int height = 24;
};

void print_usage() {
    std::println(
        "usage: telnetslides [options] <deck.md>\n"
        "\n"
        "Serves an animated text slideshow to telnet clients.\n"
        "\n"
        "options:\n"
        "  -p, --port PORT        telnet port to listen on (default 2323)\n"
        "  -g, --gpu-port PORT    port for GPU viewers, telnetslides-view (default: the telnet port, shared)\n"
        "      --no-gpu           do not accept GPU viewers\n"
        "  -b, --bind ADDRESS     address to bind (default 0.0.0.0, use :: for IPv6)\n"
        "  -m, --max-clients N    maximum simultaneous viewers (default 64)\n"
        "  -f, --fps N            animation frame rate (default 30)\n"
        "  -l, --local            preview: serve on this machine only and open the GPU viewer;\n"
        "                         arguments after -- go to the viewer (e.g. -- --fullscreen)\n"
        "  -c, --check            parse the deck, list slides and warnings, then exit\n"
        "      --still            no motion: slides cut, with no transitions or text animations;\n"
        "                         backgrounds, effects, scenes, marquees and auto-steps stand still,\n"
        "                         crawls are shown flat\n"
        "      --export DIR       save every slide, fully built and still, as DIR/slide-01.png ... with\n"
        "                         the GPU viewer, then exit; viewer options after -- (e.g. -- --size 1920x1080)\n"
        "      --text             print every slide's words as plain text (no layout or colours) and exit\n"
        "  -d, --dump N           print slide N (fully built) to stdout and exit\n"
        "      --ansi             with --dump: include colours\n"
        "      --size WxH         with --dump: canvas size (default 80x24)\n"
        "      --at SECONDS       with --dump: time since the slide appeared (previews scenes, marquees)\n"
        "  -h, --help             show this help\n"
        "\n"
        "transitions: {}\n"
        "animations:  {}\n"
        "themes:      {}\n"
        "layouts:     {}\n"
        "backgrounds: {}\n"
        "effects:     {}\n"
        "properties:  {}",
        ts::transition_names(), ts::animation_names(), ts::theme_names(), ts::layout_names(), ts::backdrop_names(),
        ts::content_effect_names(), ts::effect_param_names());
}

bool parse_int(std::string_view s, int& out) {
    const std::from_chars_result r = std::from_chars(s.data(), s.data() + s.size(), out);
    return r.ec == std::errc{} && r.ptr == s.data() + s.size();
}

bool parse_args(int argc, char** argv, Options& o) {
    bool gpu_port_given = false;
    for (int i = 1; i < argc; ++i) {
        const std::string_view a = argv[i];
        const bool has_value = i + 1 < argc;
        if (a == "--") {
            for (++i; i < argc; ++i) {
                o.viewer_args.emplace_back(argv[i]);
            }
            break;
        }
        if (a == "-h" || a == "--help") {
            print_usage();
            std::exit(0);
        } else if ((a == "-p" || a == "--port") && has_value) {
            o.server.port = argv[++i];
        } else if ((a == "-g" || a == "--gpu-port") && has_value) {
            o.server.gpu_port = argv[++i];
            gpu_port_given = true;
        } else if (a == "--no-gpu") {
            o.server.gpu_port.clear();
            gpu_port_given = true;
        } else if ((a == "-b" || a == "--bind") && has_value) {
            o.server.bind_address = argv[++i];
        } else if ((a == "-m" || a == "--max-clients") && has_value) {
            if (!parse_int(argv[++i], o.server.max_clients) || o.server.max_clients < 1) {
                return false;
            }
        } else if ((a == "-f" || a == "--fps") && has_value) {
            if (!parse_int(argv[++i], o.server.fps) || o.server.fps < 1 || o.server.fps > 120) {
                return false;
            }
        } else if (a == "-l" || a == "--local") {
            o.local = true;
        } else if (a == "-c" || a == "--check") {
            o.check = true;
        } else if ((a == "-d" || a == "--dump") && has_value) {
            if (!parse_int(argv[++i], o.dump) || o.dump < 1) {
                return false;
            }
        } else if (a == "--text") {
            o.text = true;
        } else if (a == "--still") {
            o.still = true;
        } else if (a == "--export" && has_value) {
            o.export_dir = argv[++i];
            o.still = true;
            o.local = true;
        } else if (a == "--at" && has_value) {
            const std::string_view v = argv[++i];
            const std::from_chars_result r = std::from_chars(v.data(), v.data() + v.size(), o.at);
            if (r.ec != std::errc{} || r.ptr != v.data() + v.size() || o.at < 0.0) {
                return false;
            }
        } else if (a == "--ansi") {
            o.ansi = true;
        } else if (a == "--size" && has_value) {
            const std::string_view v = argv[++i];
            const std::size_t x = v.find('x');
            if (x == std::string_view::npos || !parse_int(v.substr(0, x), o.width) ||
                !parse_int(v.substr(x + 1), o.height) || o.width < 20 || o.height < 8) {
                return false;
            }
        } else if (!a.empty() && a.front() != '-' && o.file.empty()) {
            o.file = a;
        } else {
            std::println(stderr, "unknown or incomplete option: {}", a);
            return false;
        }
    }
    if (!gpu_port_given) {
        o.server.gpu_port = o.server.port;  // GPU viewers share the telnet port unless told otherwise
    }
    return !o.file.empty();
}

int run_check(const ts::Deck& deck) {
    std::println("{} slide(s){}{}  (layout: {})", deck.slides.size(), deck.title.empty() ? "" : " — ",
                 ts::utf8_encode(deck.title), deck.layout);
    for (std::size_t i = 0; i < deck.slides.size(); ++i) {
        const ts::Slide& s = deck.slides[i];
        std::println("  {:>3}. {:<40} transition={} animation={} steps={} theme={}{}", i + 1,
                     ts::utf8_encode(s.title.empty() ? U"(untitled)" : s.title), s.settings.transition,
                     s.settings.animation, s.steps + 1, s.settings.theme,
                     s.settings.auto_step > 0.0 && s.steps > 0 ? std::format(" auto-step={}s", s.settings.auto_step)
                                                              : std::string{});
    }
    for (const std::string& w : deck.warnings) {
        std::println("warning: {}", w);
    }
    return deck.warnings.empty() ? 0 : 2;
}

// Path of telnetslides-view: next to this executable, else found on PATH.
std::string viewer_path() {
    std::error_code ec;
    const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (!ec) {
        const std::filesystem::path candidate = self.parent_path() / "telnetslides-view";
        if (std::filesystem::exists(candidate, ec)) {
            return candidate.string();
        }
    }
    return "telnetslides-view";
}

// Local preview: the backend serves GPU viewers on loopback only (an ephemeral port), and the
// viewer is started against it. Closing the viewer stops the backend.
int run_local(ts::DeckSource& source, const Options& options) {
    ts::ServerOptions server = options.server;
    server.bind_address = "127.0.0.1";
    server.port.clear();  // no telnet
    server.gpu_port = "0";
    std::atomic<int> bound_port{0};
    server.bound_gpu_port = &bound_port;
    std::jthread backend(ts::run_server, std::ref(source), server, std::cref(g_shutdown));

    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (bound_port.load() == 0 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (bound_port.load() <= 0) {
        std::println(stderr, "error: the backend did not start");
        g_shutdown.store(true);
        return 1;
    }

    const std::string program = viewer_path();
    const std::string port = std::to_string(bound_port.load());
    std::vector<std::string> args{program, "127.0.0.1", port};
    if (!options.export_dir.empty()) {
        args.emplace_back("--export");
        args.push_back(std::filesystem::absolute(options.export_dir).string());
    }
    args.insert(args.end(), options.viewer_args.begin(), options.viewer_args.end());
    std::vector<char*> argv;
    for (std::string& a : args) {
        argv.push_back(a.data());
    }
    argv.push_back(nullptr);
    pid_t pid = 0;
    const int rc = ::posix_spawnp(&pid, program.c_str(), nullptr, nullptr, argv.data(), environ);
    if (rc != 0) {
        std::println(stderr, "error: cannot start {}: {}", program, std::strerror(rc));
        g_shutdown.store(true);
        return 1;
    }
    int status = 0;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    g_shutdown.store(true);
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}

}  // namespace

int main(int argc, char** argv) {
    Options options;
    if (!parse_args(argc, argv, options)) {
        print_usage();
        return 64;
    }

    ts::DeckSource source(options.file, options.still);
    std::string error;
    if (!source.load(error)) {
        std::println(stderr, "error: {}", error);
        return 1;
    }
    std::uint64_t generation = 0;
    const std::shared_ptr<const ts::Deck> deck = source.current(generation);

    if (options.check) {
        return run_check(*deck);
    }
    if (options.text) {
        for (std::size_t i = 0; i < deck->slides.size(); ++i) {
            const ts::Slide& s = deck->slides[i];
            if (i > 0) {
                std::println("");
            }
            std::println("=== Slide {} / {}{}{} ===", i + 1, deck->slides.size(), s.title.empty() ? "" : ": ",
                         ts::utf8_encode(s.title));
            std::println("");
            std::print("{}", ts::utf8_encode(ts::slide_plain_text(s)));
        }
        return 0;
    }
    if (options.dump > 0) {
        const int index = options.dump - 1;
        if (index >= static_cast<int>(deck->slides.size())) {
            std::println(stderr, "error: deck has only {} slide(s)", deck->slides.size());
            return 1;
        }
        const ts::RenderOutput out = ts::render_slide(*deck, index, options.width, options.height,
                                                      deck->slides[static_cast<std::size_t>(index)].steps, options.at);
        std::print("{}", ts::canvas_to_text(out.frame, options.ansi));
        return 0;
    }

    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);

    for (const std::string& w : deck->warnings) {
        ts::log_message("warning: " + w);
    }
    if (options.local) {
        return run_local(source, options);
    }
    return ts::run_server(source, options.server, g_shutdown);
}
