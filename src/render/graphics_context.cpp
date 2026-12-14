#include "render/graphics_context.hpp"
#include "render/gl_error.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <iostream>
#include <string>
#include <string_view>

namespace ascii_engine {
namespace {

std::string_view graphicsString(GLenum name)
{
    const auto* value = reinterpret_cast<const char*>(glGetString(name));
    return value ? std::string_view{value} : std::string_view{};
}

bool isSoftwareRenderer(std::string_view renderer)
{
    std::string lower{renderer};
    std::ranges::transform(lower, lower.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });

    constexpr std::array<std::string_view, 7> softwareNames{
        "llvmpipe", "softpipe", "swiftshader", "swrast", "lavapipe",
        "software rasterizer", "software renderer",
    };
    return std::ranges::any_of(softwareNames, [&lower](std::string_view name) {
        return lower.contains(name);
    });
}

} // namespace

bool reportContext()
{
    const auto version = graphicsString(GL_VERSION);
    const auto vendor = graphicsString(GL_VENDOR);
    const auto renderer = graphicsString(GL_RENDERER);
    const auto shaderVersion = graphicsString(GL_SHADING_LANGUAGE_VERSION);
    std::cout << "GL_VENDOR: " << vendor << '\n'
              << "GL_RENDERER: " << renderer << '\n'
              << "GL_VERSION: " << version << '\n'
              << "GL_SHADING_LANGUAGE_VERSION: " << shaderVersion << '\n';

    if (!checkGlError("Querying GL strings")) {
        return false;
    }
    if (!version.starts_with("OpenGL ES ")) {
        std::cerr << "Expected an OpenGL ES 3.0 or newer context. GL_VERSION is " << version << '\n';
        return false;
    }

    GLint major{};
    GLint minor{};
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    if (!checkGlError("Querying OpenGL ES version")) {
        return false;
    }
    std::cout << "Actual context: OpenGL ES profile " << major << '.' << minor << '\n';
    if (major < 3) {
        std::cerr << "OpenGL ES 3.0 or newer is required.\n";
        return false;
    }
    if (vendor.empty() || renderer.empty() || shaderVersion.empty()) {
        std::cerr << "The driver returned incomplete graphics information.\n";
        return false;
    }
    if (isSoftwareRenderer(renderer)) {
        std::cerr << "Software rendering is unsupported. Detected renderer: " << renderer << '\n';
        return false;
    }
    return true;
}

} // namespace ascii_engine
