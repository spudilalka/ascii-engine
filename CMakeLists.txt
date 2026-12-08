cmake_minimum_required(VERSION 3.25)
project(ascii-engine VERSION 0.1.0 LANGUAGES CXX)

find_package(SDL3 3.2 CONFIG REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GLES REQUIRED IMPORTED_TARGET glesv2)

add_executable(ascii-engine src/main.cpp src/preview.cpp)
target_link_libraries(ascii-engine PRIVATE SDL3::SDL3 PkgConfig::GLES)
set_target_properties(ascii-engine PROPERTIES
    CXX_STANDARD 23
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_compile_options(ascii-engine PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall>
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wextra>
    $<$<CXX_COMPILER_ID:GNU,Clang>:-Wpedantic>
)

configure_file(src/project_info.hpp.in generated/project_info.hpp @ONLY)
target_include_directories(ascii-engine PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
