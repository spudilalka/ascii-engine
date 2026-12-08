#pragma once

#include <GLES3/gl3.h>

namespace ascii_engine {

struct GlyphAtlas;

class GlyphTexture {
public:
    GlyphTexture() = default;
    ~GlyphTexture();

    GlyphTexture(const GlyphTexture&) = delete;
    GlyphTexture& operator=(const GlyphTexture&) = delete;

    bool upload(const GlyphAtlas& atlas);
    void bind() const;

private:
    GLuint texture_{};
};

} // namespace ascii_engine
