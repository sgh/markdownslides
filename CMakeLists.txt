cmake_minimum_required(VERSION 3.28)
project(telnetslides VERSION 2.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(TELNETSLIDES_VIEWER "Build the GPU viewer (needs OpenGL, GLFW, FreeType, Fontconfig)" ON)

find_package(Threads REQUIRED)
find_package(ZLIB REQUIRED)
# Slides for GPU viewers are laid out with real font metrics.
find_package(Freetype REQUIRED)
find_package(Fontconfig REQUIRED)

set(TS_WARNINGS $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor -Wold-style-cast>)

# Code shared by the backend and the viewer: cells, colours, UTF-8, the wire protocol and the
# 3D motion math.
add_library(ts_core STATIC
  src/canvas.cpp
  src/protocol.cpp
)
target_include_directories(ts_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(ts_core PRIVATE ${TS_WARNINGS})
target_link_libraries(ts_core PUBLIC ZLIB::ZLIB)

# The backend: parses decks, renders slides, runs transitions and plans the 3D stage. Serves
# telnet clients directly and GPU viewers over the binary protocol.
add_executable(telnetslides
  src/main.cpp
  src/deck.cpp
  src/font.cpp
  src/render.cpp
  src/effects.cpp
  src/effect_params.cpp
  src/terminal.cpp
  src/telnet.cpp
  src/input.cpp
  src/deck_source.cpp
  src/presenter.cpp
  src/session.cpp
  src/gpu_session.cpp
  src/rich.cpp
  src/fonts.cpp
  src/stage.cpp
  src/server.cpp
  src/log.cpp
  src/image.cpp
  src/scene.cpp
  src/stb_image_impl.cpp
)
target_compile_options(telnetslides PRIVATE ${TS_WARNINGS})
target_include_directories(telnetslides SYSTEM PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
# Third-party code: don't apply the project's warning flags to it.
set_source_files_properties(src/stb_image_impl.cpp PROPERTIES COMPILE_OPTIONS "-w")
target_link_libraries(telnetslides PRIVATE ts_core Threads::Threads Freetype::Freetype Fontconfig::Fontconfig)

# SVG images (optional): rendered with librsvg at whatever size the viewer shows them.
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
  pkg_check_modules(RSVG IMPORTED_TARGET librsvg-2.0)
endif()
if(RSVG_FOUND)
  target_link_libraries(telnetslides PRIVATE PkgConfig::RSVG)
  target_compile_definitions(telnetslides PRIVATE TS_HAVE_SVG=1)
else()
  target_compile_definitions(telnetslides PRIVATE TS_HAVE_SVG=0)
  message(WARNING "librsvg not found: SVG images are not supported")
endif()
install(TARGETS telnetslides RUNTIME DESTINATION bin)

if(TELNETSLIDES_VIEWER)
  set(OpenGL_GL_PREFERENCE GLVND)
  find_package(OpenGL)
  find_package(glfw3 3.3 CONFIG QUIET)
  if(OpenGL_FOUND AND glfw3_FOUND AND Freetype_FOUND AND Fontconfig_FOUND)
    add_executable(telnetslides-view
      viewer/main.cpp
      viewer/connection.cpp
      viewer/text.cpp
      viewer/renderer.cpp
    )
    target_compile_options(telnetslides-view PRIVATE ${TS_WARNINGS})
    target_link_libraries(telnetslides-view PRIVATE
      ts_core OpenGL::GL glfw Freetype::Freetype Fontconfig::Fontconfig Threads::Threads)
    install(TARGETS telnetslides-view RUNTIME DESTINATION bin)
  else()
    message(WARNING "GPU viewer not built: needs OpenGL, GLFW 3.3+, FreeType and Fontconfig")
  endif()
endif()

enable_testing()
add_executable(protocol_test tests/protocol_test.cpp)
target_compile_options(protocol_test PRIVATE ${TS_WARNINGS})
target_link_libraries(protocol_test PRIVATE ts_core)
add_test(NAME protocol_roundtrip COMMAND protocol_test)

add_test(NAME demo_deck_parses
         COMMAND telnetslides --check ${CMAKE_CURRENT_SOURCE_DIR}/examples/demo.md)
add_test(NAME demo_deck_renders
         COMMAND telnetslides --dump 3 --size 100x30 ${CMAKE_CURRENT_SOURCE_DIR}/examples/demo.md)
add_test(NAME demo_image_renders
         COMMAND telnetslides --dump 9 --size 100x32 ${CMAKE_CURRENT_SOURCE_DIR}/examples/demo.md)
set_tests_properties(demo_image_renders PROPERTIES PASS_REGULAR_EXPRESSION "▀▀▀▀")
add_test(NAME demo_scene_renders
         COMMAND telnetslides --dump 10 --at 1.5 --size 100x32 ${CMAKE_CURRENT_SOURCE_DIR}/examples/demo.md)
set_tests_properties(demo_scene_renders PROPERTIES PASS_REGULAR_EXPRESSION "▀▀▀▀")
add_test(NAME effects_deck_parses
         COMMAND telnetslides --check ${CMAKE_CURRENT_SOURCE_DIR}/examples/effects.md)
set_tests_properties(effects_deck_parses PROPERTIES FAIL_REGULAR_EXPRESSION "warning")
# Key bindings and effect properties belong to the slide header, never to the slide's text.
add_test(NAME effects_bindings_stay_in_header
         COMMAND telnetslides --dump 2 --size 100x30 ${CMAKE_CURRENT_SOURCE_DIR}/examples/effects.md)
set_tests_properties(effects_bindings_stay_in_header PROPERTIES FAIL_REGULAR_EXPRESSION "bind:|glow\\.")
# Pulse markup ({pulse} spans, ::: pulse sections, the pulse: setting) never shows as text; the
# slide quotes some of it as inline code on purpose, so only the live markup is checked.
add_test(NAME effects_pulse_markup_hidden
         COMMAND telnetslides --dump 11 --size 110x34 ${CMAKE_CURRENT_SOURCE_DIR}/examples/effects.md)
set_tests_properties(effects_pulse_markup_hidden PROPERTIES PASS_REGULAR_EXPRESSION "makes this beat"
                     FAIL_REGULAR_EXPRESSION "[{]gold[}]|[{]pulse[}]Pulsing|whole bullet line[{]|pulse: 1\\.1|telnetslides --local effects.md[^│]*:::")
# <!-- comments --> vanish (inline, whole lines, across lines); code and <!-- pause --> stay.
add_test(NAME markdown_comments
         COMMAND telnetslides --dump 1 --size 70x22 ${CMAKE_CURRENT_SOURCE_DIR}/tests/comments.md)
set_tests_properties(markdown_comments PROPERTIES PASS_REGULAR_EXPRESSION "Visible text\\..*kept in a fence"
                     FAIL_REGULAR_EXPRESSION "hidden|multi-line|not a heading|in the header")
# auto-step: a deck default, true (0.5 s), 1 (a second, not true), false, and an out-of-range value warned about.
add_test(NAME auto_step_parses
         COMMAND telnetslides --check ${CMAKE_CURRENT_SOURCE_DIR}/tests/auto_step.md)
set_tests_properties(auto_step_parses PROPERTIES PASS_REGULAR_EXPRESSION
                     "Header default.*auto-step=2\\.5s.*Slide's own.*auto-step=0\\.5s.*One second.*auto-step=1s.*Off[^\n]*theme=default\n.*invalid value '99' for 'auto-step'")
# ::: effect sections hold ordinary content; their markup does not show.
add_test(NAME effects_sections_hidden
         COMMAND telnetslides --dump 14 --size 100x30 ${CMAKE_CURRENT_SOURCE_DIR}/examples/effects.md)
set_tests_properties(effects_sections_hidden PROPERTIES PASS_REGULAR_EXPRESSION "this list glows.*this one glitches"
                     FAIL_REGULAR_EXPRESSION "::: effect glow|glitch\\.amount")
# A ::: crawl section holds ordinary content: its heading and table are laid out as such.
add_test(NAME effects_crawl_content_laid_out
         COMMAND telnetslides --dump 12 --size 110x40 ${CMAKE_CURRENT_SOURCE_DIR}/examples/effects.md)
set_tests_properties(effects_crawl_content_laid_out PROPERTIES PASS_REGULAR_EXPRESSION "│ speed=  │"
                     FAIL_REGULAR_EXPRESSION "[|] setting|## A NEW|::: crawl speed")
