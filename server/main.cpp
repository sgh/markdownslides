#include "deck.hpp"
#include "deck_source.hpp"
#include "effect_params.hpp"
#include "effects.hpp"
#include "log.hpp"
#include "parse.hpp"
#include "slide_style.hpp"
#include "server.hpp"

#include <atomic>
#include <cerrno>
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
    mds::ServerOptions server;
    bool local = false;
    std::vector<std::string> viewer_args;  // after "--", passed to mdslides-view with --local
    bool check = false;
    bool still = false;        // --still: no motion at all (see mds::make_still)
    std::string export_dir;    // --export: every slide as a PNG, through a local viewer
    bool text = false;         // --text: still; only text, tables and colours (mds::make_text)
};

void print_usage() {
    std::println(
        "usage: mdslides-server [options] <deck.md | directory>\n"
        "\n"
        "Serves a Markdown slideshow to mdslides-view viewers. A directory is served as one deck:\n"
        "its .md, .markdown and .slides files in name order.\n"
        "\n"
        "options:\n"
        "  -p, --port PORT        port to listen on for viewers (default 2323)\n"
        "  -b, --bind ADDRESS     address to bind (default 0.0.0.0, use :: for IPv6)\n"
        "  -m, --max-clients N    maximum simultaneous viewers (default 64)\n"
        "  -s, --shared           every viewer shows the same slide: a key on any of them moves all\n"
        "                         (default: each viewer goes its own way)\n"
        "  -l, --local            preview: serve on this machine only and open the viewer;\n"
        "                         arguments after -- go to the viewer (e.g. -- --fullscreen)\n"
        "  -c, --check            parse the deck, list slides and warnings, then exit\n"
        "      --still            no motion: slides cut, with no transitions or text animations;\n"
        "                         backgrounds, effects, scenes, marquees and auto-steps stand still,\n"
        "                         crawls are shown flat\n"
        "      --export DIR       save every slide, fully built and still, as DIR/slide-01.png ... with\n"
        "                         the viewer, then exit; 1920x1200 unless viewer options after --\n"
        "                         say otherwise (e.g. -- --size 1920x1080)\n"
        "      --text             text, tables and colours only: like --still, without pictures, frame\n"
        "                         animations, scenes, backgrounds or effects\n"
        "  -h, --help             show this help\n"
        "\n"
        "transitions: {}\n"
        "animations:  {}\n"
        "themes:      {}\n"
        "layouts:     {}\n"
        "backgrounds: {}\n"
        "effects:     {}\n"
        "properties:  {}",
        mds::transition_names(), mds::animation_names(), mds::theme_names(), mds::layout_names(), mds::backdrop_names(),
        mds::content_effect_names(), mds::effect_param_names());
}

bool parse_args(int argc, char** argv, Options& o) {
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
        } else if ((a == "-b" || a == "--bind") && has_value) {
            o.server.bind_address = argv[++i];
        } else if ((a == "-m" || a == "--max-clients") && has_value) {
            if (!mds::parse_number_in(std::string_view(argv[++i]), 1, 100000, o.server.max_clients)) {
                return false;
            }
        } else if (a == "-s" || a == "--shared") {
            o.server.shared = true;
        } else if (a == "-l" || a == "--local") {
            o.local = true;
        } else if (a == "-c" || a == "--check") {
            o.check = true;
        } else if (a == "--text") {
            o.text = true;
        } else if (a == "--still") {
            o.still = true;
        } else if (a == "--export" && has_value) {
            o.export_dir = argv[++i];
            o.still = true;
            o.local = true;
        } else if (!a.empty() && a.front() != '-' && o.file.empty()) {
            o.file = a;
        } else {
            std::println(stderr, "unknown or incomplete option: {}", a);
            return false;
        }
    }
    return !o.file.empty();
}

// The names of the content effects in `effects` (a bit per effect), comma separated.
std::string effect_names(std::uint16_t effects) {
    std::string names;
    for (int e = 1; e <= 16; ++e) {
        if ((effects & (1u << (e - 1))) != 0 && !mds::content_effect_name(e).empty()) {
            names += (names.empty() ? "" : ",") + std::string(mds::content_effect_name(e));
        }
    }
    return names;
}

int run_check(const mds::Deck& deck) {
    std::println("{} slide(s){}{}  (layout: {})", deck.slides.size(), deck.title.empty() ? "" : " — ",
                 mds::utf8_encode(deck.title), deck.layout);
    for (std::size_t i = 0; i < deck.slides.size(); ++i) {
        const mds::Slide& s = deck.slides[i];
        std::println("  {:>3}. {:<40} transition={} animation={} steps={} theme={}{}", i + 1,
                     mds::utf8_encode(s.title.empty() ? U"(untitled)" : s.title), s.settings.transition,
                     s.settings.animation, s.steps + 1, s.settings.theme,
                     s.settings.auto_step > 0.0 && s.steps > 0 ? std::format(" auto-step={}s", s.settings.auto_step)
                                                              : std::string{});
        std::string fx;
        if (!s.settings.backdrop.empty()) {
            fx += " background=" + s.settings.backdrop;
        }
        const std::string names = effect_names(s.settings.effects);
        if (!names.empty()) {
            fx += " effect=" + names;
        }
        if (!s.effect_sections.empty()) {
            fx += std::format(" effect-sections={} (", s.effect_sections.size());
            for (std::size_t k = 0; k < s.effect_sections.size(); ++k) {
                const std::string section = effect_names(s.effect_sections[k].effects);
                fx += (k == 0 ? "" : "; ") + (section.empty() ? std::string("none") : section);
            }
            fx += ")";
        }
        if (!fx.empty()) {
            std::println("       {:<40}{}", "", fx);
        }
    }
    for (const std::string& w : deck.warnings) {
        std::println("warning: {}", w);
    }
    return deck.warnings.empty() ? 0 : 2;
}

// Path of mdslides-view: next to this executable, else found on PATH.
std::string viewer_path() {
    std::error_code ec;
    const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (!ec) {
        const std::filesystem::path candidate = self.parent_path() / "mdslides-view";
        if (std::filesystem::exists(candidate, ec)) {
            return candidate.string();
        }
    }
    return "mdslides-view";
}

// Local preview: the server serves viewers on loopback only (an ephemeral port), and the
// viewer is started against it. Closing the viewer stops the server.
int run_local(mds::DeckSource& source, const Options& options) {
    mds::ServerOptions server = options.server;
    server.bind_address = "127.0.0.1";
    server.port = "0";
    std::atomic<int> bound_port{0};
    server.bound_port = &bound_port;
    std::jthread serving(mds::run_server, std::ref(source), server, std::cref(g_shutdown));

    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (bound_port.load() == 0 && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (bound_port.load() <= 0) {
        std::println(stderr, "error: the server did not start");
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

    mds::DeckSource source(options.file, options.still, options.text);
    std::string error;
    if (!source.load(error)) {
        std::println(stderr, "error: {}", error);
        return 1;
    }
    std::uint64_t generation = 0;
    const std::shared_ptr<const mds::Deck> deck = source.current(generation);

    if (options.check) {
        return run_check(*deck);
    }
    std::signal(SIGPIPE, SIG_IGN);
    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);

    for (const std::string& w : deck->warnings) {
        mds::log_message("warning: " + w);
    }
    if (options.local) {
        return run_local(source, options);
    }
    return mds::run_server(source, options.server, g_shutdown);
}
