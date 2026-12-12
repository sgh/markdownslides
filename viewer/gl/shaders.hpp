#pragma once

// The shaders of viewer/shaders/, compiled to SPIR-V for OpenGL (glslangValidator -G) when the
// viewer is built, and embedded by CMake (generated/shader_data.cpp).

#include <cstddef>

namespace mdsv {

struct SpirvBinary {
    const char* name;           // the source file, for error messages
    const unsigned char* data;  // SPIR-V words (4-byte aligned)
    std::size_t size;           // in bytes
};

extern const SpirvBinary kFullscreenVert;  // fullscreen triangle: compose, sky, blit
extern const SpirvBinary kOpsVert;
extern const SpirvBinary kOpsFrag;
extern const SpirvBinary kQuadVert;
extern const SpirvBinary kRectVert;        // rectangle in layer pixels: picture, shape
extern const SpirvBinary kSkyFrag;
extern const SpirvBinary kBlitFrag;
extern const SpirvBinary kPictureFrag;
extern const SpirvBinary kShapeFrag;
// A slide's picture: compose/head.glsl, backgrounds/*.glsl, backdrop.glsl, content.glsl,
// effects/*.glsl and main.glsl joined.
extern const SpirvBinary kComposeFrag;
// A slide on its quad: quad/head.glsl, transitions/*.glsl and main.glsl joined.
extern const SpirvBinary kQuadFrag;

}  // namespace mdsv
