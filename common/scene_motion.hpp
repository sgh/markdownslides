#pragma once

// How a `::: scene` shape moves: its motion settings, and the pose they give at a moment of the
// scene's clock. The server reads the settings from the deck and sends them with the shape once;
// the viewer poses every shape on every frame, so scenes move at the display's refresh rate.
// Coordinates are scene units (the scene's size=WxH), never screen pixels.

#include <cstdint>
#include <vector>

namespace mds {

enum class MoveMode : std::uint8_t { Loop, Bounce, Once };
enum class Ease : std::uint8_t { Auto, Linear, Smooth, In, Out, Back, Elastic, Bounce };
// Which way a shape grows into view (grow=): the axes it is scaled along.
enum GrowAxes : std::uint8_t { kGrowNone = 0, kGrowX = 1, kGrowY = 2, kGrowBoth = 3 };

struct MotionPoint {
    double x = 0.0;
    double y = 0.0;
};

struct ShapeMotion {
    double rest[4] = {0, 0, 0, 0};  // the shape's box at rest: x0 y0 x1 y1
    double x = 0.0;                 // its anchor, where a path starts
    double y = 0.0;
    bool has_pivot = false;  // rotation centre; default the middle of the rest box
    double pivot_x = 0.0;
    double pivot_y = 0.0;
    double angle = 0.0;  // initial rotation, degrees clockwise
    double spin = 0.0;   // degrees per second
    bool swinging = false;
    double swing_from = 0.0;
    double swing_to = 0.0;
    double vx = 0.0;  // constant velocity, wrapping around the scene (or wrap_from..wrap_to)
    double vy = 0.0;
    bool has_wrap = false;
    double wrap_from = 0.0;
    double wrap_to = 0.0;
    std::vector<MotionPoint> path;  // the anchor travels along these points
    MoveMode mode = MoveMode::Bounce;
    Ease ease = Ease::Auto;
    double period = 2.0;  // seconds per cycle of every periodic motion
    double delay = 0.0;   // seconds before it starts moving
    double phase = 0.0;   // seconds added to its clock
    double jump = 0.0;    // hop height
    double squash = 0.0;  // squash and stretch when hopping
    double pulse = 0.0;   // relative size change
    double orbit = 0.0;   // radius of a circle around the rest position
    double wave = 0.0;    // vertical bobbing
    double shake = 0.0;   // random jitter
    bool fading = false;  // opacity between fade_min and 1
    double fade_min = 1.0;
    double hue = 0.0;         // hue rotation, degrees per second
    double belt_speed = 0.0;  // belt marks: surface speed (0 for other shapes)
    // Growing into view once: scaled from 0 to full size about (grow_x, grow_y) along grow_axes,
    // over grow_time seconds from scene time grow_delay, with `ease` (default: out).
    std::uint8_t grow_axes = kGrowNone;
    double grow_x = 0.0;
    double grow_y = 0.0;
    double grow_time = 0.0;
    double grow_delay = 0.0;
};

// A shape's placement at one moment: rest space is scaled about `anchor`, rotated about `pivot`,
// then moved by (dx, dy).
struct MotionPose {
    double dx = 0.0;
    double dy = 0.0;
    double cos_a = 1.0;
    double sin_a = 0.0;
    double pivot_x = 0.0;
    double pivot_y = 0.0;
    double sx = 1.0;
    double sy = 1.0;
    double anchor_x = 0.0;
    double anchor_y = 0.0;
    double alpha = 1.0;
    double hue = 0.0;                // degrees
    double clip[4] = {0, 0, 0, 0};   // x0 y0 x1 y1: where it may draw
    double bounds[4] = {0, 0, 0, 0}; // the area it can touch
    double belt_offset = 0.0;        // how far belt marks have travelled
};

// The pose of shape number `index` (for its shake) of a scene_w x scene_h scene at scene time t.
MotionPose pose_motion(const ShapeMotion& m, double scene_w, double scene_h, double t, std::uint32_t index);
// True if the shape still moves at scene time t.
bool motion_is_live(const ShapeMotion& m, double t);

}  // namespace mds
