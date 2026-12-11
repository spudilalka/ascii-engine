#include "scene/flow_scene.hpp"
#include "render/gl_error.hpp"

#include <cmath>
#include <iostream>

namespace ascii_engine {
namespace {

// Attachment row zero becomes logical grid row zero in the borrowed texture.
constexpr char fragment[] = R"glsl(#version 300 es
precision highp float;
precision highp int;
uniform vec2 cellPixels;
uniform vec2 gridSize;
uniform float scale;
uniform float t;
uniform uint lookup[64];
layout(location = 0) out highp uint glyph;

void main()
{
    const float tau = 6.28318530718;
    vec2 extent = gridSize * cellPixels;
    vec2 p = (gl_FragCoord.xy * cellPixels - 0.5 * extent) * scale / min(extent.x, extent.y);
    float phase = 2.0 * p.y + 0.45 * sin(tau * (1.2 * p.x + 0.10 * t))
                + 0.30 * cos(tau * (p.x - p.y - 0.15 * t)) + 0.20 * t;
    float level = 0.5 + 0.5 * sin(tau * phase);
    glyph = lookup[clamp(int(floor(level * 63.0 + 0.5)), 0, 63)];
}
)glsl";
static_assert(densityLevels == 64);

} // namespace

FlowScene::~FlowScene()
{
    glDeleteFramebuffers(1, &framebuffer_);
    glDeleteTextures(1, &texture_);
}

bool FlowScene::initialize(const GlyphAtlas& atlas, float scale)
{
    if (!program_.link(fullscreenTriangle, fragment, "Flow scene")) {
        return false;
    }
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxSize_);
    glGenFramebuffers(1, &framebuffer_);
    glGenTextures(1, &texture_);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, texture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    program_.bind();
    const auto lookup = makeDensityLookup(atlas);
    glUniform1uiv(program_.uniform("lookup[0]"), densityLevels, lookup.data());
    glUniform2f(program_.uniform("cellPixels"), atlas.cellWidth, atlas.cellHeight);
    glUniform1f(program_.uniform("scale"), scale);
    phase_ = program_.uniform("t");
    dimensions_ = program_.uniform("gridSize");
    return checkGlError("Initializing flow scene") && framebuffer_ && texture_;
}

bool FlowScene::generate(GridSize size, double sceneSeconds)
{
    if (!gridByteCount(size) || size.columns > maxSize_ || size.rows > maxSize_ ||
        !std::isfinite(sceneSeconds)) {
        std::cerr << "Invalid procedural grid size or time.\n";
        return false;
    }
    size_ = {};
    if (size == GridSize{}) {
        return true;
    }
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, framebuffer_);
    program_.bind();
    if (size != allocated_) {
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, texture_);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R8UI, size.columns, size.rows, 0, GL_RED_INTEGER,
                     GL_UNSIGNED_BYTE, nullptr);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture_, 0);
        const auto status = glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
        if (!checkGlError("Allocating procedural grid") || status != GL_FRAMEBUFFER_COMPLETE) {
            std::cerr << "Flow framebuffer allocation failed; status " << status << '\n';
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
            return false;
        }
        glUniform2f(dimensions_, size.columns, size.rows);
        allocated_ = size;
    }

    // This program has no samplers. The next pass binds a different draw framebuffer.
    glViewport(0, 0, size.columns, size.rows);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_STENCIL_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    // All three temporal frequencies repeat after 20 scene seconds.
    glUniform1f(phase_, static_cast<float>(std::fmod(sceneSeconds, 20.0)));
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    if (!checkGlError("Generating procedural grid")) {
        return false;
    }
    size_ = size;
    return true;
}

} // namespace ascii_engine
