#pragma once

// The OpenGL backend's two big fragment shaders, joined by CMake from viewer/gl/shaders/
// (shader_data.cpp): one file per slide background, content effect and flat transition.
namespace mdsv {

// A slide's picture: its background (shaders/compose/backgrounds/) under its content with the
// slide's effects (shaders/compose/effects/).
extern const char* const kComposeShader;
// A slide on its quad in the 3D stage, blended with the previous one during a flat transition
// (shaders/quad/transitions/).
extern const char* const kQuadShader;

}  // namespace mdsv
