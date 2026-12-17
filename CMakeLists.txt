cmake_minimum_required(VERSION 3.27)

project(hyprplane
    DESCRIPTION "Workspaces as a plane, with 1:1 swipes along both axes"
    VERSION 0.1.0
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# The plane model has no Hyprland dependency and is tested on its own.
add_library(hyprplane_grid STATIC src/grid.cpp src/glyph.cpp src/overview_layout.cpp src/icons.cpp)
set_target_properties(hyprplane_grid PROPERTIES POSITION_INDEPENDENT_CODE ON)

enable_testing()
add_executable(grid_test tests/grid_test.cpp)
target_link_libraries(grid_test PRIVATE hyprplane_grid)
add_test(NAME grid COMMAND grid_test)
add_executable(glyph_test tests/glyph_test.cpp)
target_link_libraries(glyph_test PRIVATE hyprplane_grid)
add_test(NAME glyph COMMAND glyph_test)
add_executable(overview_test tests/overview_test.cpp)
target_link_libraries(overview_test PRIVATE hyprplane_grid)
add_test(NAME overview COMMAND overview_test)
add_executable(icons_test tests/icons_test.cpp)
target_link_libraries(icons_test PRIVATE hyprplane_grid)
add_test(NAME icons COMMAND icons_test)

find_package(PkgConfig REQUIRED)
pkg_check_modules(hyprland_deps REQUIRED IMPORTED_TARGET
    hyprland
    libdrm
    libinput
    libudev
    pixman-1
    wayland-server
    xkbcommon
    lua
    hyprgraphics
    cairo
)

add_library(hyprplane SHARED src/main.cpp src/swipe.cpp src/slide.cpp src/navigate.cpp src/glow.cpp src/hint.cpp src/overview.cpp src/pinch.cpp src/peek.cpp src/kick.cpp src/rehome.cpp src/workspaces.cpp src/debug.cpp)
target_link_libraries(hyprplane PRIVATE hyprplane_grid PkgConfig::hyprland_deps)
target_compile_options(hyprplane PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-c++11-narrowing)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    # Hyprland plugins must not use GNU unique symbols, or they cannot be unloaded.
    target_compile_options(hyprplane PRIVATE -fno-gnu-unique)
endif()
