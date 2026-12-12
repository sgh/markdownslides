#pragma once

// The OpenGL 3.3 core GpuDevice. The only part of the viewer that includes OpenGL headers.

#include "gpu.hpp"

#include <memory>

struct GLFWwindow;

namespace mdsv {

// Sets the GLFW window hints the OpenGL device needs. Call before glfwCreateWindow.
void gl_window_hints();

// The device for a window made with gl_window_hints(); makes the window's context current.
std::unique_ptr<GpuDevice> make_gl_device(GLFWwindow* window);

}  // namespace mdsv
