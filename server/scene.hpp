#pragma once

#include "image.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ts {

// A small vector drawing with continuously animated shapes (`::: scene` blocks). Coordinates
// are in scene pixels; the scene is scaled to fit the slide and drawn with half-block cells,
// anti-aliased by supersampling.

struct Rgba {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 0;
};

struct Point {
    double x = 0.0;
    double y = 0.0;
};

enum class ShapeKind { Rect, Circle, Wheel, Gear, Belt, Line, Poly, Text, Image };
enum class MoveMode { Loop, Bounce, Once };
enum class Ease { Auto, Linear, Smooth, In, Out, Back, Elastic, Bounce };

struct SceneElement {
    ShapeKind kind = ShapeKind::Rect;
    int source_line = 0;

    // Geometry. (x, y) is the anchor: top-left for rect/text/image, centre for round shapes,
    // first end point for belt/line, first vertex for poly.
    double x = 0.0;
    double y = 0.0;
    double x2 = 0.0;  // second end point (belt, line)
    double y2 = 0.0;
    double w = 0.0;
    double h = 0.0;
    double r = 0.0;
    double thickness = 0.0;  // outline width (rect, circle), rim (wheel), belt / line width
    int count = 0;           // wheel spokes, gear teeth
    std::vector<Point> points;
    std::vector<std::u32string> glyphs;  // text rendered with the block font
    double scale = 1.0;
    std::string src;
    std::shared_ptr<const Image> image;
    double spacing = 8.0;  // belt: distance between marks
    double mark = 3.0;     // belt: length of a mark

    bool has_color = false;
    Rgba color;
    bool has_color2 = false;
    Rgba color2;  // wheel hub, gear hole, belt marks

    // Motion.
    double angle = 0.0;  // initial rotation, degrees (clockwise)
    double spin = 0.0;   // degrees per second (clockwise)
    double surface_speed = 0.0;  // wheel/gear: rim speed in px/s (converted to spin)
    double belt_speed = 0.0;     // belt: surface speed in px/s
    bool swinging = false;
    double swing_from = 0.0;
    double swing_to = 0.0;
    bool has_pivot = false;
    Point pivot;
    double vx = 0.0;  // constant velocity, wrapping around the scene edges
    double vy = 0.0;
    bool has_wrap = false;  // limit the wrap-around to [wrap_from, wrap_to] along the motion axis
    double wrap_from = 0.0;
    double wrap_to = 0.0;
    bool has_target = false;
    Point target;
    std::vector<Point> path;  // the anchor travels along these points (to= becomes a 2-point path)
    MoveMode mode = MoveMode::Bounce;
    Ease ease = Ease::Auto;
    double period = 2.0;  // seconds for one cycle of every periodic motion
    double delay = 0.0;   // seconds before the element starts moving
    double phase = 0.0;   // seconds added to the element's clock (staggers identical motions)

    double jump = 0.0;     // bounce=: hop height in px
    double squash = -1.0;  // squash & stretch amount when jumping (-1 = default)
    double pulse = 0.0;    // relative size change, e.g. 0.2 = +-20 %
    double orbit = 0.0;    // radius of a circular path around the rest position
    double wave = 0.0;     // vertical bobbing amplitude in px
    double shake = 0.0;    // random jitter amplitude in px
    bool fading = false;   // opacity oscillates between fade_min and 1
    double fade_min = 1.0;
    double hue = 0.0;      // colour hue rotation in degrees per second
};

struct Scene {
    int width = 160;
    int height = 60;
    double fps = 20.0;  // animation updates per second (fewer = less bandwidth)
    bool has_background = false;
    Rgba background;
    std::vector<SceneElement> elements;
};

// Parses one element line ("wheel x=20 y=30 r=10 rpm=30"). Problems that don't prevent the
// element from being drawn are appended to `problems`; returns false if the line is unusable.
bool parse_scene_element(std::u32string_view line, SceneElement& element, std::vector<std::string>& problems);
// Applies one `key=value` from the `::: scene` header line (size=, background=, fps=). Returns false
// if the key is not a scene key.
bool apply_scene_header(std::string_view key, std::string_view value, Scene& scene, bool& valid);
// Fills in image-dependent sizes once images are loaded.
void finish_scene_images(Scene& scene);

// True if anything in the scene still moves at time t.
bool scene_is_live(const Scene& scene, double t);
// Renders the scene at time t into straight RGBA pixels (width x height).
std::vector<std::uint8_t> render_scene(const Scene& scene, int width, int height, double t, Rgba default_color);

// An element's placement at one moment, as render_scene applies it: rest space is scaled about
// `anchor`, rotated about `pivot`, then translated by (dx, dy). GPU viewers receive these and test
// pixels against the shapes themselves, at full resolution.
struct ElementPose {
    const SceneElement* element = nullptr;
    double dx = 0.0;
    double dy = 0.0;
    double cos_a = 1.0;
    double sin_a = 0.0;
    Point pivot;
    double sx = 1.0;
    double sy = 1.0;
    Point anchor;
    double alpha = 1.0;
    double hue = 0.0;     // degrees
    double clip[4] = {};  // x0 y0 x1 y1
    double bounds[4] = {};
    double t = 0.0;  // the element's own clock (belt marks)
};

// Poses of every drawable element at time t (unquantised: GPU viewers animate smoothly).
std::vector<ElementPose> pose_scene(const Scene& scene, double t);
// The colours an element is drawn with: main, and secondary (wheel hub, gear hole, belt marks;
// alpha 0 = see-through). `ink` is the theme's text colour, used when no colour is given.
Rgba element_color(const SceneElement& e, Rgba ink);
Rgba element_color2(const SceneElement& e, Rgba ink);

std::string scene_shape_names();

}  // namespace ts
