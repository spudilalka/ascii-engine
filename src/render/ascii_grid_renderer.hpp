#pragma once

#include "grid/ascii_grid.hpp"
#include "render/glyph_texture.hpp"
#include "render/shader_program.hpp"

namespace ascii_engine {

// Borrowed level-zero GL_R8UI texture with dimensions matching size and top-down rows.
struct GridTextureView {
    GLuint name{};
    GridSize size{};
};

class AsciiGridRenderer {
public:
    AsciiGridRenderer() = default;
    ~AsciiGridRenderer();

    AsciiGridRenderer(const AsciiGridRenderer&) = delete;
    AsciiGridRenderer& operator=(const AsciiGridRenderer&) = delete;

    bool initialize(const GlyphAtlas& atlas);
    int maxTextureSize() const { return maxTextureSize_; }
    bool update(GridView grid);
    void draw(int width, int height, GridColors colors) const;
    void draw(int width, int height, GridColors colors, GridTextureView grid) const;

private:
    GlyphTexture atlas_;
    ShaderProgram program_;
    GLuint texture_{};
    int maxTextureSize_{};
    int cellWidth_{};
    int cellHeight_{};
    GridSize allocated_{};
    GridSize uploaded_{};
    GLint framebufferHeight_{};
    GLint origin_{};
    GLint visibleSize_{};
    GLint foreground_{};
    GLint background_{};
};

} // namespace ascii_engine
