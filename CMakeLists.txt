cmake_minimum_required(VERSION 3.25)
project(ascii-engine VERSION 0.1.0 LANGUAGES CXX)

find_package(SDL3 3.2 CONFIG REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GLES REQUIRED IMPORTED_TARGET glesv2)
find_package(Freetype REQUIRED)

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

add_library(ascii-glyph-atlas STATIC src/font/glyph_atlas.cpp)
target_include_directories(ascii-glyph-atlas PUBLIC src)
target_link_libraries(ascii-glyph-atlas PRIVATE Freetype::Freetype)
configure_ascii_target(ascii-glyph-atlas)

add_executable(ascii-engine
    src/main.cpp
    src/preview.cpp
    src/render/atlas_preview.cpp
    src/render/glyph_texture.cpp
)
target_link_libraries(ascii-engine PRIVATE SDL3::SDL3 PkgConfig::GLES ascii-glyph-atlas)
configure_ascii_target(ascii-engine)

configure_file(src/project_info.hpp.in generated/project_info.hpp @ONLY)
target_include_directories(ascii-engine PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")

include(CTest)
if(BUILD_TESTING)
    set(ASCII_ENGINE_TEST_FONT "" CACHE FILEPATH "Installed scalable monospace font for CPU atlas tests")
    add_executable(glyph-atlas-tests tests/glyph_atlas_tests.cpp)
    target_link_libraries(glyph-atlas-tests PRIVATE ascii-glyph-atlas Freetype::Freetype)
    configure_ascii_target(glyph-atlas-tests)
    add_test(NAME glyph-bitmap COMMAND glyph-atlas-tests --bitmap)
    add_test(NAME glyph-atlas COMMAND glyph-atlas-tests "${ASCII_ENGINE_TEST_FONT}")
endif()
