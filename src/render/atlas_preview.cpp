#include "render/atlas_preview.hpp"

#include "font/glyph_atlas.hpp"
#include "render/gl_error.hpp"

#include <algorithm>
#include <cmath>

namespace ascii_engine {
namespace {

constexpr float background = 0.08F;
constexpr float foreground = 0.92F;

// The top of the viewport samples the first uploaded atlas row at v = 0.
constexpr char fragmentSource[] = R"glsl(#version 300 es
precision highp float;

in vec2 uv;
uniform highp sampler2D atlas;
uniform vec3 foreground;
uniform vec3 background;
out vec4 color;

void main()
{
    float coverage = texture(atlas, uv).r;
    color = vec4(mix(background, foreground, coverage), 1.0);
}
)glsl";

} // namespace

bool AtlasPreview::initialize(const GlyphAtlas& atlas)
{
    if (!texture_.upload(atlas)) {
        return false;
    }
    width_ = atlas.width;
    height_ = atlas.height;

    if (!program_.link(fullscreenTriangle, fragmentSource, "Atlas")) {
        return false;
    }
    program_.bind();
    glUniform1i(program_.uniform("atlas"), 0);
    glUniform3f(program_.uniform("foreground"), foreground, foreground, foreground);
    glUniform3f(program_.uniform("background"), background, background, background);
    return checkGlError("Initializing the atlas shader uniforms");
}

void AtlasPreview::draw(int framebufferWidth, int framebufferHeight) const
{
    const double fit = std::min(static_cast<double>(framebufferWidth) / width_,
                                static_cast<double>(framebufferHeight) / height_);
    const double scale = fit >= 1.0 ? std::floor(fit) : fit;
    const int width = std::clamp(static_cast<int>(std::lround(width_ * scale)), 1, framebufferWidth);
    const int height = std::clamp(static_cast<int>(std::lround(height_ * scale)), 1, framebufferHeight);

    program_.bind();
    texture_.bind();
    glClearColor(background, background, background, 1.0F);
    glClear(GL_COLOR_BUFFER_BIT);
    glViewport((framebufferWidth - width) / 2, (framebufferHeight - height) / 2, width, height);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

} // namespace ascii_engine
