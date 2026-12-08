#pragma once

#include "render/glyph_texture.hpp"
#include "render/shader_program.hpp"

namespace ascii_engine {

class AtlasPreview {
public:
    AtlasPreview() = default;

    AtlasPreview(const AtlasPreview&) = delete;
    AtlasPreview& operator=(const AtlasPreview&) = delete;

    bool initialize(const GlyphAtlas& atlas);
    void draw(int framebufferWidth, int framebufferHeight) const;

private:
    GlyphTexture texture_;
    ShaderProgram program_;
    int width_{};
    int height_{};
};

} // namespace ascii_engine
