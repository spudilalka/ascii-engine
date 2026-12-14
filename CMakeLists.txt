cmake_minimum_required(VERSION 3.25)
project(ascii-engine VERSION 0.1.0 LANGUAGES C CXX)

find_package(SDL3 3.2 CONFIG REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GLES REQUIRED IMPORTED_TARGET glesv2)
pkg_check_modules(WAYLAND REQUIRED IMPORTED_TARGET wayland-client wayland-egl)
pkg_check_modules(EGL REQUIRED IMPORTED_TARGET egl)
pkg_check_modules(WAYLAND_PROTOCOLS REQUIRED wayland-protocols)
pkg_get_variable(WAYLAND_PROTOCOL_ROOT wayland-protocols pkgdatadir)
find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)
set(LAYER_SHELL_XML "${CMAKE_CURRENT_SOURCE_DIR}/protocols/wlr-layer-shell-unstable-v1.xml")
set(XDG_SHELL_XML "${WAYLAND_PROTOCOL_ROOT}/stable/xdg-shell/xdg-shell.xml")
foreach(protocol IN ITEMS LAYER_SHELL_XML XDG_SHELL_XML)
    if(NOT EXISTS "${${protocol}}")
        message(FATAL_ERROR "Required Wayland protocol XML missing: ${${protocol}}")
    endif()
endforeach()
set(XDG_OUTPUT_XML "${WAYLAND_PROTOCOL_ROOT}/unstable/xdg-output/xdg-output-unstable-v1.xml")
set(PROTOCOL_DIR "${CMAKE_CURRENT_BINARY_DIR}/protocols")
file(MAKE_DIRECTORY "${PROTOCOL_DIR}")
add_custom_command(
    OUTPUT "${PROTOCOL_DIR}/wlr-layer-shell-client.h" "${PROTOCOL_DIR}/wlr-layer-shell.c"
    COMMAND "${CMAKE_COMMAND}" "-DSCANNER=${WAYLAND_SCANNER}" "-DXML=${LAYER_SHELL_XML}"
            "-DOUTPUT=${PROTOCOL_DIR}/wlr-layer-shell-client.h"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/protocols/scanner-header.cmake"
    COMMAND "${WAYLAND_SCANNER}" private-code "${LAYER_SHELL_XML}" "${PROTOCOL_DIR}/wlr-layer-shell.c"
    DEPENDS "${LAYER_SHELL_XML}" protocols/scanner-header.cmake VERBATIM)
# Layer shell refers to xdg_popup_interface even though wallpaper never creates a popup.
add_custom_command(OUTPUT "${PROTOCOL_DIR}/xdg-shell.c"
    COMMAND "${WAYLAND_SCANNER}" private-code "${XDG_SHELL_XML}" "${PROTOCOL_DIR}/xdg-shell.c"
    DEPENDS "${XDG_SHELL_XML}" VERBATIM)
add_custom_command(
    OUTPUT "${PROTOCOL_DIR}/xdg-output-client.h" "${PROTOCOL_DIR}/xdg-output.c"
    COMMAND "${WAYLAND_SCANNER}" client-header "${XDG_OUTPUT_XML}" "${PROTOCOL_DIR}/xdg-output-client.h"
    COMMAND "${WAYLAND_SCANNER}" private-code "${XDG_OUTPUT_XML}" "${PROTOCOL_DIR}/xdg-output.c"
    DEPENDS "${XDG_OUTPUT_XML}" VERBATIM)
set(CURSOR_SHAPE_XML "${WAYLAND_PROTOCOL_ROOT}/staging/cursor-shape/cursor-shape-v1.xml")
set(TABLET_XML "${WAYLAND_PROTOCOL_ROOT}/stable/tablet/tablet-v2.xml")
if(EXISTS "${CURSOR_SHAPE_XML}" AND EXISTS "${TABLET_XML}")
    add_custom_command(
        OUTPUT "${PROTOCOL_DIR}/cursor-shape-client.h" "${PROTOCOL_DIR}/cursor-shape.c" "${PROTOCOL_DIR}/tablet.c"
        COMMAND "${WAYLAND_SCANNER}" client-header "${CURSOR_SHAPE_XML}" "${PROTOCOL_DIR}/cursor-shape-client.h"
        COMMAND "${WAYLAND_SCANNER}" private-code "${CURSOR_SHAPE_XML}" "${PROTOCOL_DIR}/cursor-shape.c"
        COMMAND "${WAYLAND_SCANNER}" private-code "${TABLET_XML}" "${PROTOCOL_DIR}/tablet.c"
        DEPENDS "${CURSOR_SHAPE_XML}" "${TABLET_XML}" VERBATIM)
    set(CURSOR_SHAPE_SOURCES "${PROTOCOL_DIR}/cursor-shape-client.h" "${PROTOCOL_DIR}/cursor-shape.c"
        "${PROTOCOL_DIR}/tablet.c")
endif()
find_package(Freetype REQUIRED)
find_package(Threads REQUIRED)
pkg_check_modules(JSONCPP REQUIRED IMPORTED_TARGET jsoncpp)
pkg_check_modules(TOML REQUIRED IMPORTED_TARGET tomlplusplus)

function(configure_ascii_target target)
    set_target_properties(${target} PROPERTIES
        CXX_STANDARD 23
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_compile_options(${target} PRIVATE
        $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall>
        $<$<CXX_COMPILER_ID:GNU,Clang>:-Wextra>
        $<$<CXX_COMPILER_ID:GNU,Clang>:-Wpedantic>
    )
endfunction()

add_library(ascii-packages STATIC src/scene/package.cpp)
target_include_directories(ascii-packages PUBLIC src)
target_link_libraries(ascii-packages PRIVATE PkgConfig::TOML)
target_compile_definitions(ascii-packages PRIVATE ASCII_SCENE_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/scenes" ASCII_SHADER_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/shaders")
configure_ascii_target(ascii-packages)

add_library(ascii-glyph-atlas STATIC src/font/glyph_atlas.cpp)
target_include_directories(ascii-glyph-atlas PUBLIC src)
target_link_libraries(ascii-glyph-atlas PRIVATE Freetype::Freetype)
configure_ascii_target(ascii-glyph-atlas)

add_library(ascii-grid STATIC src/grid/ascii_grid.cpp src/grid/test_patterns.cpp src/scene/animation.cpp src/scene/interaction.cpp src/scene/agents.cpp)
target_include_directories(ascii-grid PUBLIC src)
configure_ascii_target(ascii-grid)

add_library(ascii-render STATIC
    src/render/ascii_grid_renderer.cpp
    src/render/atlas_preview.cpp
    src/render/glyph_texture.cpp
    src/render/graphics_context.cpp
    src/scene/flow_scene.cpp
    src/render/shader_program.cpp
)
target_link_libraries(ascii-render PUBLIC ascii-grid ascii-packages PkgConfig::GLES)
configure_ascii_target(ascii-render)

add_library(ascii-ipc STATIC src/control/protocol.cpp src/control/socket.cpp src/control/client.cpp src/control/hyprland_pointer.cpp)
target_include_directories(ascii-ipc PUBLIC src)
target_link_libraries(ascii-ipc PUBLIC PkgConfig::JSONCPP PRIVATE Threads::Threads)
configure_ascii_target(ascii-ipc)

add_executable(ascii-engine src/main.cpp src/preview.cpp src/scene_preview.cpp src/scene_player.cpp
    src/wayland_wallpaper.cpp src/control/runtime.cpp
    "${PROTOCOL_DIR}/wlr-layer-shell-client.h" "${PROTOCOL_DIR}/wlr-layer-shell.c" "${PROTOCOL_DIR}/xdg-shell.c"
    "${PROTOCOL_DIR}/xdg-output-client.h" "${PROTOCOL_DIR}/xdg-output.c" ${CURSOR_SHAPE_SOURCES})
if(CURSOR_SHAPE_SOURCES)
    target_compile_definitions(ascii-engine PRIVATE ASCII_WAYLAND_CURSOR_SHAPE)
endif()
target_include_directories(ascii-engine PRIVATE "${PROTOCOL_DIR}")
target_link_libraries(ascii-engine PRIVATE SDL3::SDL3 ascii-render ascii-glyph-atlas ascii-ipc
    PkgConfig::WAYLAND PkgConfig::EGL Threads::Threads)
configure_ascii_target(ascii-engine)

configure_file(src/project_info.hpp.in generated/project_info.hpp @ONLY)
target_include_directories(ascii-engine PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")

option(ASCII_ENGINE_BUILD_STUDIO "Build the optional Qt Widgets control application" OFF)
if(ASCII_ENGINE_BUILD_STUDIO)
    find_package(Qt6 REQUIRED COMPONENTS Widgets Network)
    add_library(ascii-studio-ui STATIC studio/connection.cpp studio/window.cpp)
    set_target_properties(ascii-studio-ui PROPERTIES AUTOMOC ON)
    target_include_directories(ascii-studio-ui PUBLIC studio)
    target_link_libraries(ascii-studio-ui PUBLIC Qt6::Widgets Qt6::Network PRIVATE ascii-ipc)
    configure_ascii_target(ascii-studio-ui)
    add_executable(ascii-studio studio/main.cpp)
    target_link_libraries(ascii-studio PRIVATE ascii-studio-ui)
    configure_ascii_target(ascii-studio)
endif()

include(CTest)
if(BUILD_TESTING)
    if(ASCII_ENGINE_BUILD_STUDIO)
        find_package(Qt6 REQUIRED COMPONENTS Test)
        add_executable(ascii-studio-tests tests/studio_tests.cpp)
        set_target_properties(ascii-studio-tests PROPERTIES AUTOMOC ON)
        target_link_libraries(ascii-studio-tests PRIVATE ascii-studio-ui Qt6::Test)
        configure_ascii_target(ascii-studio-tests)
        add_test(NAME studio-ui COMMAND ascii-studio-tests transport dynamicForm)
        set_tests_properties(studio-ui PROPERTIES LABELS cpu TIMEOUT 20 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QPA_PLATFORMTHEME=;DISPLAY=;WAYLAND_DISPLAY=")
    endif()
    add_executable(wallpaper-geometry-tests tests/wallpaper_geometry_tests.cpp)
    target_include_directories(wallpaper-geometry-tests PRIVATE src)
    configure_ascii_target(wallpaper-geometry-tests)
    add_test(NAME wallpaper-geometry COMMAND wallpaper-geometry-tests)
    set_tests_properties(wallpaper-geometry PROPERTIES LABELS cpu)
    add_executable(wallpaper-output-tests tests/wallpaper_output_tests.cpp)
    target_include_directories(wallpaper-output-tests PRIVATE src)
    configure_ascii_target(wallpaper-output-tests)
    add_test(NAME wallpaper-outputs COMMAND wallpaper-output-tests)
    set_tests_properties(wallpaper-outputs PROPERTIES LABELS cpu)
    add_executable(wallpaper-input-tests tests/wallpaper_input_tests.cpp)
    target_link_libraries(wallpaper-input-tests PRIVATE ascii-grid ascii-ipc Threads::Threads)
    configure_ascii_target(wallpaper-input-tests)
    add_test(NAME wallpaper-input COMMAND wallpaper-input-tests)
    set_tests_properties(wallpaper-input PROPERTIES LABELS cpu TIMEOUT 5)

    set(ASCII_ENGINE_TEST_FONT "" CACHE FILEPATH "Installed scalable monospace font for CPU atlas tests")
    add_executable(glyph-atlas-tests tests/glyph_atlas_tests.cpp)
    target_link_libraries(glyph-atlas-tests PRIVATE ascii-glyph-atlas Freetype::Freetype)
    configure_ascii_target(glyph-atlas-tests)
    add_test(NAME glyph-bitmap COMMAND glyph-atlas-tests --bitmap)
    add_test(NAME glyph-atlas COMMAND glyph-atlas-tests "${ASCII_ENGINE_TEST_FONT}")

    add_executable(ascii-grid-tests tests/ascii_grid_tests.cpp)
    target_link_libraries(ascii-grid-tests PRIVATE ascii-grid)
    configure_ascii_target(ascii-grid-tests)
    add_test(NAME ascii-grid COMMAND ascii-grid-tests)
    add_executable(animation-tests tests/animation_tests.cpp)
    target_link_libraries(animation-tests PRIVATE ascii-grid)
    configure_ascii_target(animation-tests)
    add_executable(package-tests tests/package_tests.cpp)
    target_link_libraries(package-tests PRIVATE ascii-packages)
    configure_ascii_target(package-tests)
    add_test(NAME scene-packages COMMAND package-tests)
    add_executable(ipc-tests tests/ipc_tests.cpp)
    target_link_libraries(ipc-tests PRIVATE ascii-ipc)
    configure_ascii_target(ipc-tests)
    add_test(NAME runtime-ipc COMMAND ipc-tests)
    set_tests_properties(runtime-ipc PROPERTIES LABELS cpu TIMEOUT 20)
    add_test(NAME scene-animation COMMAND animation-tests)
    add_executable(agent-tests tests/agent_tests.cpp)
    target_link_libraries(agent-tests PRIVATE ascii-grid)
    configure_ascii_target(agent-tests)
    add_test(NAME scene-agents COMMAND agent-tests)
    set_tests_properties(scene-agents PROPERTIES LABELS cpu)
    set_tests_properties(glyph-bitmap glyph-atlas ascii-grid scene-animation scene-packages PROPERTIES LABELS cpu)

    option(ASCII_ENGINE_GPU_TESTS "Enable GPU readback tests in a real Wayland session" OFF)
    if(ASCII_ENGINE_GPU_TESTS)
        add_executable(gpu-readback-tests tests/gpu_readback_tests.cpp src/control/runtime.cpp)
        target_include_directories(gpu-readback-tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
        target_link_libraries(gpu-readback-tests PRIVATE SDL3::SDL3 ascii-render ascii-glyph-atlas ascii-ipc)
        configure_ascii_target(gpu-readback-tests)
        add_test(NAME gpu-readback COMMAND gpu-readback-tests "${ASCII_ENGINE_TEST_FONT}")
        set_tests_properties(gpu-readback PROPERTIES LABELS gpu TIMEOUT 20)
    endif()
endif()
