#pragma once

// The uniform blocks of viewer/shaders/ as C++ structs, byte for byte (GLSL std140 layout: vec3 is
// padded to 16 bytes, and every array element takes 16 bytes). Any backend uploads these as they
// are. Change a block here and in its shader together; the static_asserts check the offsets.

#include <cstddef>
#include <cstdint>

namespace mdsv::blocks {

// Binding points: 0 the pass's own block, 1 RectBlock (rect.vert), then the textures from 2 on
// (one binding namespace, as Vulkan descriptor sets have).
constexpr unsigned kPassBinding = 0;
constexpr unsigned kRectBinding = 1;
constexpr unsigned kFirstTexture = 2;

// ops.vert, ops.frag
struct Ops {
    float layer[2];
    float res;
    float pad;
};

// compose/head.glsl
struct Compose {
    float clear[3];
    std::int32_t effect;
    float c0[3];
    float bg_t;
    float c1[3];
    float cloud_t;
    float c2[3];
    float fx_t;
    float size[2];
    float ripple_t;
    float shine_t;
    float glitch_t;
    float scale;
    float intensity;
    std::int32_t fx;
    float fx_intensity;
    std::int32_t under_mode;
    float top_level;
    float res;
    float crawl_horizon;
    float fire_t;
    float flame_drift;
    float pause_fade;
    float fireworks_t;
    std::int32_t glow_mode;
    float frag_scale;
    float pad;
    float p[58][4];  // float u_p[58] (mds::kParamSlots): one value per 16 bytes
};

// quad.vert, quad/head.glsl
struct Quad {
    float mvp[16];
    float px[2];
    float opacity;
    std::int32_t trans;
    float p;
    float seed;
    float pad[2];
};

// sky.frag
struct Sky {
    float right[3];
    float pad0;
    float up[3];
    float pad1;
    float forward[3];
    float pad2;
    float tan[2];
    float pad3[2];
};

// blit.frag
struct Blit {
    std::int32_t origin[2];
    std::int32_t pad[2];
};

// rect.vert (and shape.frag)
struct Rect {
    float rect[4];
    float layer[2];
    float pad[2];
};

// picture.frag
struct Picture {
    float fill[4];
    std::int32_t solid;
    std::int32_t pad[3];
};

// shape.frag
struct Shape {
    float color[4];
    float color2[4];
    float geo0[4];
    float geo1[4];
    float geo2[4];
    float pose0[4];
    float pose1[4];
    float pose2[4];
    float clip[4];
    float map[3];
    float scale;
    float res[2];
    std::int32_t kind;
    std::int32_t npts;
    float pts[64][4];  // vec2 u_pts[64]: one point per 16 bytes
};

static_assert(offsetof(Ops, res) == 8);
static_assert(offsetof(Compose, effect) == 12 && offsetof(Compose, fx_t) == 60);
static_assert(offsetof(Compose, size) == 64 && offsetof(Compose, glitch_t) == 80);
static_assert(offsetof(Compose, fx_intensity) == 96 && offsetof(Compose, crawl_horizon) == 112);
static_assert(offsetof(Compose, p) == 144 && sizeof(Compose) == 144 + 16 * 58);
static_assert(offsetof(Quad, px) == 64 && offsetof(Quad, seed) == 84);
static_assert(offsetof(Sky, up) == 16 && offsetof(Sky, forward) == 32 && offsetof(Sky, tan) == 48);
static_assert(offsetof(Rect, layer) == 16);
static_assert(offsetof(Picture, solid) == 16);
static_assert(offsetof(Shape, map) == 144 && offsetof(Shape, scale) == 156);
static_assert(offsetof(Shape, res) == 160 && offsetof(Shape, npts) == 172);
static_assert(offsetof(Shape, pts) == 176 && sizeof(Shape) == 1200);

}  // namespace mdsv::blocks
