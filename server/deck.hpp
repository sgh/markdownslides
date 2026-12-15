#pragma once

#include "cells.hpp"
#include "effect_params.hpp"
#include "image.hpp"
#include "scene.hpp"
#include "theme.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace mds {

// A run of inline-formatted text (result of parsing **bold**, *italic*, `code`, {red}...{/}).
struct Span {
    std::u32string text;
    std::uint8_t attr = 0;
    Color fg = kDefaultColor;  // explicit colour override, or -1 to inherit
    bool code = false;
    std::uint8_t pulse = 0;  // {pulse} span: its number within the text (1, 2, ...), 0 = none
    std::uint16_t fx = 0;    // {flame} ... spans: content effects of its own (bits as SlideSettings::effects)
    std::uint8_t count = 0;  // {count} span: its number within the text (1, 2, ...); its numbers count up
};

enum class BlockKind {
    Heading,
    Paragraph,
    Bullet,
    Numbered,
    Quote,
    Code,
    Rule,
    Table,
    Art,
    Animation,
    Marquee,
    Crawl,  // starts a ::: crawl section: holds its settings; the content follows as blocks
    Fill,   // ::: vfill [weight]: a share of the slide's spare height
    Box,
    Image,
    Scene,
};

// An image dimension from {width=..} / {height=..}: 0 = automatic, otherwise cells or percent.
struct Dimension {
    int value = 0;
    bool percent = false;
};

struct Block {
    BlockKind kind = BlockKind::Paragraph;
    int level = 0;   // heading level, or list nesting depth
    int number = 0;  // value of a numbered list item
    int step = 0;    // build step at which this block becomes visible
    std::u32string text;               // inline text: heading, paragraph, list item, marquee, box title
    std::vector<std::u32string> lines; // code / art / table rows / quote & box paragraphs
    std::vector<std::vector<std::u32string>> frames;  // animation frames
    std::string lang;                  // code block language
    Color color = kDefaultColor;
    double fps = 4.0;
    bool loop = true;
    double speed = 8.0;   // marquee speed in characters per second; crawl: lines per second
    double tilt = 60.0;   // crawl: how far the text plane leans back, in degrees
    double size = 1.0;    // marquee: text size, relative to the normal marquee size
    // Image blocks: `text` holds the caption.
    std::string src;                     // path as written in the deck
    std::shared_ptr<const Image> image;  // decoded bitmap, null if loading failed
    Dimension width;
    Dimension height;
    bool full_width = false;  // ::: scene width=full: edge to edge across the slide, past the margins
    double fill = 1.0;        // ::: vfill: its weight among the slide's fills
    int source_line = 0;
    int pulse = 0;  // inside a `::: pulse` section: the section's number on the slide, 0 = none
    bool crawl = false;  // inside the slide's `::: crawl` section
    int fx = 0;          // inside a `::: effect` section: Slide::effect_sections[fx - 1], 0 = none
    // Scene blocks (`width`/`height` above set the on-screen size). Only modified while the deck
    // is being loaded; shared read-only afterwards.
    std::shared_ptr<Scene> scene;
};

inline constexpr Color kUnsetColor = -2;

enum class Align { Block, Center, Left };
enum class VAlign { Middle, Top };

// `bind: LETTER PROPERTY STEP` on a slide: the lowercase letter raises PROPERTY (see
// effect_params.hpp) by STEP, the capital lowers it by the same step.
enum class BindOp : std::uint8_t { Add, Multiply };
struct KeyBinding {
    char32_t key = 0;  // lowercase a-z
    ParamRef ref;
    BindOp op = BindOp::Add;
    float value = 0.0f;
};

struct SlideSettings {
    std::string transition = "none";
    double transition_time = 0.6;
    bool transition_time_set = false;  // given on this slide (else slow transitions take longer)
    std::string animation = "none";
    double animation_speed = 1.0;
    // `pulse: PERIOD [AMOUNT]`: how {pulse} spans and ::: pulse sections breathe.
    double pulse_period = 1.2;  // seconds per beat
    double pulse_amount = 1.0;  // 1 = grow by 6 % and brighten a little
    Align align = Align::Block;
    VAlign valign = VAlign::Middle;
    bool footer = true;
    bool build = false;
    // `auto-step`: seconds between build steps revealing themselves (0: only on key presses).
    // Not given (auto_step_set false), a slide with `build: true` reveals its steps every
    // kDefaultAutoStep seconds.
    double auto_step = 0.0;
    bool auto_step_set = false;
    std::string theme = "default";  // a built-in theme, or one from a file (see theme.hpp)
    // The theme's colours, once load_deck_themes() has found it.
    bool theme_loaded = false;
    ThemeColors theme_colors;
    // Optional colour overrides applied on top of the theme (kDefaultColor - 1 = not set).
    Color foreground = kUnsetColor;
    Color background = kUnsetColor;
    Color accent = kUnsetColor;
    // Animated background: an effect name (see is_backdrop_name), empty for none.
    // Colours left unset come from the theme: base = background, then the accent colours.
    std::string backdrop;
    std::array<Color, 3> backdrop_colors{kUnsetColor, kUnsetColor, kUnsetColor};
    // Content effects: bit n set for content_effect_index() == n + 1.
    std::uint16_t effects = 0;
    double effect_intensity = 1.0;
    double effect_speed = 1.0;
    // Properties of the background and the content effects (see effect_params.hpp), as set in the
    // deck; keys bound with `bind:` change them while presenting.
    EffectParams fx_params = default_effect_params(0);
    std::vector<KeyBinding> bindings;
    // Placement on the 3D stage. position is in slide units (x: slide widths,
    // y: slide heights, upwards, z: slide heights, towards the viewer) and replaces the deck
    // layout's position; rotation (degrees about x, y, z) is added to the layout's rotation.
    // Text size relative to the viewer's font (1 = as is, 2 = twice as large).
    double font_size = 1.0;
    bool has_position = false;
    std::array<double, 3> position{};
    std::array<double, 3> rotation{};
};

// A `::: effect NAME... [intensity=] [speed=] [NAME.PROPERTY=]` section: content effects that
// apply to what is inside it only.
struct EffectSection {
    std::uint16_t effects = 0;  // as SlideSettings::effects
    double intensity = 1.0;
    double speed = 1.0;
    EffectParams params{};
};

struct Slide {
    SlideSettings settings;
    std::vector<EffectSection> effect_sections;
    std::vector<Block> blocks;
    int steps = 0;  // highest build step used by the slide
    std::u32string title;
    int source_line = 0;
};

struct Deck {
    std::u32string title;
    std::u32string author;
    SlideSettings defaults;
    std::string layout = "line";
    std::string font = "sans-serif";      // family for text
    std::string code_font = "monospace";  // family for code, art and tables of figures  // how slides are arranged on the 3D stage, see is_layout_name
    std::vector<Slide> slides;
    std::vector<std::string> warnings;
    std::vector<std::string> dependencies;  // image and theme files the deck uses (watched for live reload)
    bool still = false;  // made still (make_still): slides are shown at time 0, nothing moves
    bool text = false;   // made text-only (make_text): no shader effects, inline ones included
};

// Parses deck text. Image blocks are recorded but not decoded; see load_deck_images. `base`: the
// slide settings the deck starts from (an including deck's), before its own header.
Deck parse_deck(std::string_view source, const SlideSettings* base = nullptr);
// Decodes every image block, resolving relative paths against `base_dir`.
void load_deck_images(Deck& deck, const std::string& base_dir);
// Finds and reads every theme the deck uses (see theme.hpp); unknown ones fall back to the
// default theme, with a warning.
void load_deck_themes(Deck& deck, const std::string& base_dir);
// Takes every motion out of a deck (--still): no transitions, text animations or auto-steps;
// backgrounds, effects, pulses and marquees stand still; a crawl's content is shown as ordinary
// content. Front ends show still decks at time 0 (scenes and frame animations hold their start).
void make_still(Deck& deck);
// --text: the deck made still (make_still), without pictures, frame animations, scenes and any
// shader effect (backgrounds, content effects, effect sections, pulses): text, tables and colours.
void make_text(Deck& deck);
// Reads, parses and loads the images of a deck file, with its includes:
//   include: PATH   (at the start of a line, like a setting) on a slide of its own: the slides of
//                   that file go there, starting from this deck's settings (a plain Markdown file
//                   is still a slide per heading); inside a slide: the file's text goes there, as
//                   if written in its place.
// PATH is relative to the including file; a directory stands for its .md, .markdown and .slides
// files in name order. `path` itself may be a directory: its files make one deck, the first
// one's deck header (title, author, fonts, layout, slide defaults) counting for them all.
bool load_deck_file(const std::string& path, Deck& deck, std::string& error);
// The deck files of a directory, in name order (.md, .markdown, .slides; hidden files left out).
bool deck_directory_files(const std::string& dir, std::vector<std::string>& files, std::string& error);

// Stage layouts: line, grid, circle, helix, stack, scatter.
bool is_layout_name(std::string_view name);
bool is_backdrop_name(std::string_view name);
std::string backdrop_names();
// Index of a backdrop effect (1-based, the wire value), 0 for an unknown name.
int backdrop_index(std::string_view name);
// Content effects: glow, shadow, shine, ripple, glitch, hologram, glass, outline.
int content_effect_index(std::string_view name);
// Names by 1-based index ("" when out of range).
std::string_view backdrop_name(int index);
std::string_view content_effect_name(int index);
std::string content_effect_names();
std::string layout_names();

std::vector<Span> parse_inline(std::u32string_view text);
// Preformatted text (ASCII art, animation frames) as one span, exactly as written: no markup.
std::vector<Span> verbatim(std::u32string_view text);
std::u32string plain_text(std::u32string_view text);
// Accepts names (red, orange, ...), palette indices (#196) and truecolour (#ff8800).
bool color_by_name(std::string_view name, Color& color);

}  // namespace mds
