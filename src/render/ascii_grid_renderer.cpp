#include "render/ascii_grid_renderer.hpp"

#include "render/gl_error.hpp"

#include <algorithm>
#include <iostream>

namespace ascii_engine {
namespace {

constexpr char fragmentSource[] = R"glsl(#version 300 es
precision highp float;
precision highp int;

uniform highp sampler2D atlas;
uniform highp usampler2D glyphGrid;
uniform int framebufferHeight;
uniform ivec2 gridOrigin;
uniform ivec2 visibleSize;
uniform ivec2 cellSize;
uniform ivec2 atlasStride;
uniform int atlasPadding;
uniform int atlasColumns;
uniform uint glyphCount;
uniform vec3 foreground;
uniform vec3 background;
out vec4 color;

void main()
{
    ivec2 fragment = ivec2(gl_FragCoord.xy);
    fragment.y = framebufferHeight - 1 - fragment.y;
    ivec2 pixel = fragment - gridOrigin;

    color = vec4(background, 1.0);
    if (any(lessThan(pixel, ivec2(0))) ||
        any(greaterThanEqual(pixel, visibleSize * cellSize))) {
        return;
    }

    ivec2 cell = pixel / cellSize;
    uint glyph = texelFetch(glyphGrid, cell, 0).r;
    if (glyph >= glyphCount) {
        return;
    }
    int index = int(glyph);
    ivec2 atlasCell = ivec2(index % atlasColumns, index / atlasColumns);
    ivec2 localPixel = pixel - cell * cellSize;
    ivec2 atlasPixel = atlasCell * atlasStride + ivec2(atlasPadding) + localPixel;
    float coverage = texelFetch(atlas, atlasPixel, 0).r;
    color.rgb = mix(background, foreground, coverage);
}
)glsl";

constexpr float unitColor(std::uint8_t byte)
{
    return byte / 255.0F;
}

void setColor(GLint location, RgbColor color)
{
    glUniform3f(location, unitColor(color.red), unitColor(color.green), unitColor(color.blue));
}

} // namespace

AsciiGridRenderer::~AsciiGridRenderer()
{
    if (texture_) {
        glDeleteTextures(1, &texture_);
    }
}

bool AsciiGridRenderer::initialize(const GlyphAtlas& atlas)
{
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTextureSize_);
    if (!checkGlError("Querying maximum grid texture size")) {
        return false;
    }

    if (atlas.cellWidth <= 0 || atlas.cellHeight <= 0 ||
        atlas.width % GlyphAtlas::columns != 0 || atlas.height % GlyphAtlas::rows != 0 ||
        atlas.cellWidth != atlas.width / GlyphAtlas::columns - 2 * GlyphAtlas::padding ||
        atlas.cellHeight != atlas.height / GlyphAtlas::rows - 2 * GlyphAtlas::padding) {
        std::cerr << "Invalid fixed-cell atlas geometry.\n";
        return false;
    }
    if (!atlas_.upload(atlas) || !program_.link(fullscreenTriangle, fragmentSource, "Grid")) {
        return false;
    }

    cellWidth_ = atlas.cellWidth;
    cellHeight_ = atlas.cellHeight;
    program_.bind();
    glUniform1i(program_.uniform("atlas"), 0);
    glUniform1i(program_.uniform("glyphGrid"), 1);
    glUniform2i(program_.uniform("cellSize"), cellWidth_, cellHeight_);
    glUniform2i(program_.uniform("atlasStride"), atlas.strideX(), atlas.strideY());
    glUniform1i(program_.uniform("atlasPadding"), GlyphAtlas::padding);
    glUniform1i(program_.uniform("atlasColumns"), GlyphAtlas::columns);
    glUniform1ui(program_.uniform("glyphCount"), static_cast<GLuint>(atlas.glyphs.size()));
    framebufferHeight_ = program_.uniform("framebufferHeight");
    origin_ = program_.uniform("gridOrigin");
    visibleSize_ = program_.uniform("visibleSize");
    foreground_ = program_.uniform("foreground");
    background_ = program_.uniform("background");
    return checkGlError("Initializing grid shader uniforms");
}

bool AsciiGridRenderer::update(GridView grid)
{
    if (grid.size.columns > maxTextureSize_ || grid.size.rows > maxTextureSize_ || !validGrid(grid)) {
        std::cerr << "Invalid grid dimensions, byte count or glyph indices (GL_MAX_TEXTURE_SIZE "
                  << maxTextureSize_ << ").\n";
        return false;
    }
    if (grid.size == GridSize{}) {
        uploaded_ = {};
        return true;
    }

    glActiveTexture(GL_TEXTURE1);
    if (!texture_) {
        glGenTextures(1, &texture_);
        if (!texture_) {
            checkGlError("Creating grid texture");
            return false;
        }
        glBindTexture(GL_TEXTURE_2D, texture_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        if (!checkGlError("Configuring grid texture")) {
            glDeleteTextures(1, &texture_);
            texture_ = 0;
            return false;
        }
    } else {
        glBindTexture(GL_TEXTURE_2D, texture_);
    }

    const auto [columns, rows] = grid.size;
    if (grid.size != allocated_) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R8UI, columns, rows, 0, GL_RED_INTEGER,
                     GL_UNSIGNED_BYTE, nullptr);
        if (!checkGlError("Allocating GL_R8UI grid texture")) {
            return false;
        }
        allocated_ = grid.size;
        uploaded_ = {};
    }

    GLint alignment = 4;
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &alignment);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, columns, rows, GL_RED_INTEGER,
                    GL_UNSIGNED_BYTE, grid.indices.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, alignment);
    if (!checkGlError("Updating GL_R8UI grid texture")) {
        return false;
    }
    uploaded_ = grid.size;
    return true;
}

void AsciiGridRenderer::draw(int width, int height, GridColors colors) const
{
    draw(width, height, colors, {texture_, uploaded_});
}

void AsciiGridRenderer::draw(int width, int height, GridColors colors, GridTextureView grid) const
{
    if (width <= 0 || height <= 0) {
        return;
    }
    const auto fit = completeCells(width, height, cellWidth_, cellHeight_);
    const int columns = std::min(grid.size.columns, fit.columns);
    const int rows = std::min(grid.size.rows, fit.rows);
    glViewport(0, 0, width, height);
    if (!grid.name || columns <= 0 || rows <= 0) {
        const auto [red, green, blue] = colors.background;
        glClearColor(unitColor(red), unitColor(green), unitColor(blue), 1.0F);
        glClear(GL_COLOR_BUFFER_BIT);
        return;
    }

    const int left = (width - columns * cellWidth_) / 2;
    const int top = (height - rows * cellHeight_) / 2;
    program_.bind();
    atlas_.bind();
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, grid.name);
    glUniform1i(framebufferHeight_, height);
    glUniform2i(origin_, left, top);
    glUniform2i(visibleSize_, columns, rows);
    setColor(foreground_, colors.foreground);
    setColor(background_, colors.background);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

} // namespace ascii_engine
