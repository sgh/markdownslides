#include "theme.hpp"

#include "deck.hpp"

#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>

namespace mds {

namespace {

constexpr int kMaxBaseDepth = 8;  // base: chains longer than this are taken to be a loop

std::string_view trim_view(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) {
        s.remove_suffix(1);
    }
    return s;
}

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

// The colour a key sets, or nullptr for an unknown key.
Color* theme_field(ThemeColors& t, std::string_view key) {
    if (key == "text" || key == "foreground") {
        return &t.text;
    }
    if (key == "background") {
        return &t.background;
    }
    if (key == "h1") {
        return &t.h1;
    }
    if (key == "h2") {
        return &t.h2;
    }
    if (key == "h3") {
        return &t.h3;
    }
    if (key == "bullet") {
        return &t.bullet;
    }
    if (key == "accent") {
        return &t.accent;
    }
    if (key == "dim") {
        return &t.dim;
    }
    if (key == "code") {
        return &t.code;
    }
    if (key == "code-background") {
        return &t.code_bg;
    }
    if (key == "art") {
        return &t.art;
    }
    return nullptr;
}

// One line of a theme file: key and value, comments and blanks dropped. False for a line that
// holds nothing.
bool theme_line(std::string_view line, std::string& key, std::string& value) {
    const std::size_t comment = line.find("//");
    if (comment != std::string_view::npos) {
        line = line.substr(0, comment);
    }
    line = trim_view(line);
    if (line.empty()) {
        return false;
    }
    const std::size_t colon = line.find(':');
    key = lower(trim_view(line.substr(0, colon)));
    value = colon == std::string_view::npos ? std::string{} : lower(trim_view(line.substr(colon + 1)));
    return true;
}

std::string config_theme_dir() {
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    if (xdg != nullptr && xdg[0] != '\0') {
        return (std::filesystem::path(xdg) / "markdownslides" / "themes").string();
    }
    const char* home = std::getenv("HOME");
    if (home != nullptr && home[0] != '\0') {
        return (std::filesystem::path(home) / ".config" / "markdownslides" / "themes").string();
    }
    return {};
}

// Where theme `name` of a deck in `deck_dir` is kept as a file, if it is one (see theme.hpp).
bool find_theme_file(const std::string& name, const std::string& deck_dir, std::string& path) {
    std::error_code ec;
    if (name.find('/') != std::string::npos || name.ends_with(".theme")) {
        std::filesystem::path p(name);
        if (p.is_relative() && !deck_dir.empty()) {
            p = std::filesystem::path(deck_dir) / p;
        }
        path = p.lexically_normal().string();
        return true;  // named as a file: it must be this one
    }
    std::vector<std::filesystem::path> candidates;
    candidates.push_back(std::filesystem::path(deck_dir.empty() ? "." : deck_dir) / "themes" / (name + ".theme"));
    const std::string config = config_theme_dir();
    if (!config.empty()) {
        candidates.push_back(std::filesystem::path(config) / (name + ".theme"));
    }
    for (const std::filesystem::path& p : candidates) {
        if (std::filesystem::is_regular_file(p, ec)) {
            path = p.lexically_normal().string();
            return true;
        }
    }
    return false;
}

bool load_theme_at(const std::string& name, const std::string& deck_dir, bool builtin_only, int depth,
                   ThemeColors& out, std::vector<std::string>& files, std::vector<std::string>& warnings,
                   std::string& error);

// Reads one theme's text: its base first, then its own colours over it. `own` is the theme's
// name (a base of the same name means the built-in one, so a file can adjust a built-in theme).
bool apply_theme_text(std::string_view text, const std::string& label, const std::string& own, bool builtin,
                      const std::string& deck_dir, int depth, ThemeColors& out, std::vector<std::string>& files,
                      std::vector<std::string>& warnings, std::string& error) {
    std::vector<std::string_view> lines;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t nl = text.find('\n', start);
        lines.push_back(text.substr(start, nl == std::string_view::npos ? std::string_view::npos : nl - start));
        if (nl == std::string_view::npos) {
            break;
        }
        start = nl + 1;
    }
    // The base: as written, or else the built-in default theme (all but that one itself), so a
    // theme only has to name the colours it changes.
    std::string base = builtin && own == "default" ? std::string{} : std::string("default");
    bool base_from_builtin = true;
    for (std::string_view line : lines) {
        std::string key;
        std::string value;
        if (theme_line(line, key, value) && key == "base") {
            base = value;
            base_from_builtin = builtin || value == own;
        }
    }
    if (!base.empty()) {
        if (depth >= kMaxBaseDepth) {
            error = std::format("{}: base themes nest too deeply (a loop?)", label);
            return false;
        }
        if (!load_theme_at(base, deck_dir, base_from_builtin, depth + 1, out, files, warnings, error)) {
            error = std::format("{}: base '{}': {}", label, base, error);
            return false;
        }
    }
    for (std::size_t i = 0; i < lines.size(); ++i) {
        std::string key;
        std::string value;
        if (!theme_line(lines[i], key, value) || key == "base") {
            continue;
        }
        Color* field = theme_field(out, key);
        if (field == nullptr) {
            warnings.push_back(std::format("{} line {}: unknown colour '{}'", label, i + 1, key));
            continue;
        }
        Color c = kDefaultColor;
        if (value != "default" && !color_by_name(value, c)) {
            warnings.push_back(std::format("{} line {}: invalid colour '{}' for '{}'", label, i + 1, value, key));
            continue;
        }
        *field = c;
    }
    return true;
}

bool load_theme_at(const std::string& name, const std::string& deck_dir, bool builtin_only, int depth,
                   ThemeColors& out, std::vector<std::string>& files, std::vector<std::string>& warnings,
                   std::string& error) {
    std::string path;
    if (!builtin_only && find_theme_file(name, deck_dir, path)) {
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            error = std::format("cannot open '{}'", path);
            files.push_back(path);  // watched: it may appear
            return false;
        }
        std::ostringstream buffer;
        buffer << in.rdbuf();
        files.push_back(path);
        const std::string own = std::filesystem::path(path).stem().string();
        return apply_theme_text(buffer.str(), std::filesystem::path(path).filename().string(), own, false, deck_dir,
                                depth, out, files, warnings, error);
    }
    for (const BuiltinTheme& b : builtin_themes()) {
        if (b.name == name) {
            return apply_theme_text(b.text, std::format("{}.theme", b.name), std::string(b.name), true, deck_dir,
                                    depth, out, files, warnings, error);
        }
    }
    error = std::format("no theme '{}' (built in: {}; or a themes/{}.theme file next to the deck)", name,
                        theme_names(), name);
    return false;
}

}  // namespace

bool is_builtin_theme(std::string_view name) {
    for (const BuiltinTheme& b : builtin_themes()) {
        if (b.name == name) {
            return true;
        }
    }
    return false;
}

std::string theme_names() {
    std::string out = "default";
    for (const BuiltinTheme& b : builtin_themes()) {
        if (b.name != "default") {
            out += ", ";
            out += b.name;
        }
    }
    return out;
}

bool builtin_theme_colors(std::string_view name, ThemeColors& out) {
    std::vector<std::string> files;
    std::vector<std::string> warnings;
    std::string error;
    ThemeColors t;
    if (!is_builtin_theme(name) || !load_theme_at(std::string(name), {}, true, 0, t, files, warnings, error)) {
        return false;
    }
    out = t;
    return true;
}

bool load_theme(const std::string& name, const std::string& deck_dir, ThemeColors& out,
                std::vector<std::string>& files, std::vector<std::string>& warnings, std::string& error) {
    ThemeColors t;
    if (!load_theme_at(name, deck_dir, false, 0, t, files, warnings, error)) {
        return false;
    }
    out = t;
    return true;
}

}  // namespace mds
