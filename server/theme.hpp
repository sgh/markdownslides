#pragma once

// Colour themes. Each theme is a small text file (themes/NAME.theme in the source tree):
//
//   // comments
//   base: night            optional: start from another theme
//   text: #253             any colour (see color_by_name) or "default"
//   h1: gold
//
// The files in themes/ are compiled in as the built-in themes. A deck can use its own: `theme:
// NAME` looks for themes/NAME.theme next to the deck, then in the user's configuration directory
// ($XDG_CONFIG_HOME or ~/.config, then markdownslides/themes/NAME.theme), then among the built-in
// ones; `theme: some/path.theme` names a file (relative to the deck).

#include "cells.hpp"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace mds {

// The colours a theme sets; every style of a slide is derived from them.
struct ThemeColors {
    Color text = kDefaultColor;        // body text
    Color background = kDefaultColor;  // slide background
    Color h1 = kDefaultColor;          // # headings, progress bar
    Color h2 = kDefaultColor;          // ## headings, table headers, code keywords
    Color h3 = kDefaultColor;          // ### headings, code numbers
    Color bullet = kDefaultColor;      // bullets, code strings
    Color accent = kDefaultColor;      // accent text, quote bars, boxes
    Color dim = kDefaultColor;         // footer, rules, borders, code comments
    Color code = kDefaultColor;        // code text
    Color code_bg = kDefaultColor;     // code blocks and inline code
    Color art = kDefaultColor;         // ::: art blocks
};

// A built-in theme: its name and the text of its file (generated from themes/*.theme).
struct BuiltinTheme {
    std::string_view name;
    std::string_view text;
};
std::span<const BuiltinTheme> builtin_themes();

bool is_builtin_theme(std::string_view name);
// The built-in themes' names, "default" first: "default, amber, ...".
std::string theme_names();
// The colours of a built-in theme (false if there is no such theme).
bool builtin_theme_colors(std::string_view name, ThemeColors& out);

// Finds theme `name` for a deck in `deck_dir` and reads its colours. `files` gets every theme
// file read (for live reload); `warnings` problems inside them ("night.theme line 3: ...").
// False (with `error`) if the theme cannot be found or a file cannot be read.
bool load_theme(const std::string& name, const std::string& deck_dir, ThemeColors& out,
                std::vector<std::string>& files, std::vector<std::string>& warnings, std::string& error);

}  // namespace mds
