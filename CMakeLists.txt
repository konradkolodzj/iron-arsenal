cmake_minimum_required(VERSION 3.18)
project(IronArsenal LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

if(MSVC)
  # The C/C++ runtime goes into the exe (/MT): the game runs without the Visual C++ Redistributable, and
  # both players of a versus game use the same maths code, not whatever version their Windows has.
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

include(FetchContent)
set(FETCHCONTENT_QUIET OFF)

find_package(OpenGL REQUIRED)

# ---- GLFW: use a system install if present, otherwise fetch the source ----
option(USE_SYSTEM_GLFW "Prefer an installed GLFW 3.3+" ON)
if(USE_SYSTEM_GLFW)
  find_package(glfw3 3.3 QUIET)
endif()
if(NOT glfw3_FOUND)
  set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
  if(UNIX AND NOT APPLE)
    # X11 only by default (works under XWayland too) - fewer -dev packages needed.
    option(GLFW_BUILD_WAYLAND "Build GLFW Wayland backend" OFF)
  endif()
  FetchContent_Declare(glfw
    GIT_REPOSITORY https://github.com/glfw/glfw.git
    GIT_TAG 3.4
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(glfw)
endif()

# ---- Dear ImGui (UI) ----
FetchContent_Declare(imgui
  GIT_REPOSITORY https://github.com/ocornut/imgui.git
  GIT_TAG v1.91.5
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(imgui)  # no CMakeLists upstream: this just downloads it

add_library(imgui STATIC
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/imgui_demo.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl2.cpp)
target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)

# ---- UI font: Roboto Medium (Apache 2.0, shipped with Dear ImGui), embedded so the exe stays self-contained ----
set(UI_FONT_TTF ${imgui_SOURCE_DIR}/misc/fonts/Roboto-Medium.ttf)
set(UI_FONT_H ${CMAKE_CURRENT_BINARY_DIR}/gen/font_ui.h)
if(NOT EXISTS ${UI_FONT_H} OR ${UI_FONT_TTF} IS_NEWER_THAN ${UI_FONT_H})
  file(READ ${UI_FONT_TTF} UI_FONT_HEX HEX)
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," UI_FONT_BYTES "${UI_FONT_HEX}")
  string(REGEX REPLACE "((0x[0-9a-f][0-9a-f],){32})" "\\1\n" UI_FONT_BYTES "${UI_FONT_BYTES}")
  file(WRITE ${UI_FONT_H} "// generated from Roboto-Medium.ttf\nstatic const unsigned char FONT_UI[] = {\n${UI_FONT_BYTES}\n};\n")
endif()
target_link_libraries(imgui PUBLIC glfw OpenGL::GL)

# ---- libjuice (MPL-2.0): ICE / UDP hole punching for the direct link between two games ----
# Plain variables, not cache entries: libjuice's "juice" target is then a static library, and its
# option(BUILD_SHARED_LIBS ... ON) doesn't put ON into the cache for everything else.
set(BUILD_SHARED_LIBS OFF)
set(NO_SERVER ON)  # we only need the client side (STUN), not libjuice's TURN server
set(NO_TESTS ON)
FetchContent_Declare(libjuice
  GIT_REPOSITORY https://github.com/paullouisageneau/libjuice.git
  GIT_TAG v1.7.6
  GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(libjuice) # target "juice", static here; links ws2_32 + bcrypt on Windows itself
unset(BUILD_SHARED_LIBS)

# ---- stb_image (public domain): the photo textures and the HDR sky of the realistic renderer ----
FetchContent_Declare(stb
  GIT_REPOSITORY https://github.com/nothings/stb.git
  GIT_TAG 6b5799bae8a1fe3792691ef4b72ae26434c3e799)
FetchContent_MakeAvailable(stb)  # header only: this just downloads it

# ---- Game ----
file(GLOB GAME_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)
add_executable(iron_arsenal ${GAME_SOURCES})
find_package(Threads REQUIRED) # textures are generated on all cores at start-up
target_link_libraries(iron_arsenal PRIVATE imgui glfw OpenGL::GL Threads::Threads LibJuice::LibJuice)
target_include_directories(iron_arsenal PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/gen ${stb_SOURCE_DIR})
# the photo textures and the sky: assets/ next to the exe, else the source tree's (a build run from its folder)
target_compile_definitions(iron_arsenal PRIVATE IA_ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")
add_custom_command(TARGET iron_arsenal POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/assets $<TARGET_FILE_DIR:iron_arsenal>/assets)

if(MSVC)
  target_compile_options(iron_arsenal PRIVATE /utf-8 /W3 /permissive-)
  target_compile_definitions(iron_arsenal PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
  # GUI app without a console window, but keep the standard main()
  set_target_properties(iron_arsenal PROPERTIES WIN32_EXECUTABLE TRUE)
  target_link_options(iron_arsenal PRIVATE /ENTRY:mainCRTStartup)
  # symbols for release builds too (crash traces); the .pdb is not needed to run the game
  target_compile_options(iron_arsenal PRIVATE $<$<CONFIG:Release>:/Zi /Oy->)
  target_link_options(iron_arsenal PRIVATE $<$<CONFIG:Release>:/DEBUG /OPT:REF /OPT:ICF>)
elseif(WIN32)
  target_link_options(iron_arsenal PRIVATE -mwindows)
else()
  target_compile_options(iron_arsenal PRIVATE -Wall -Wno-unused-parameter)
endif()
