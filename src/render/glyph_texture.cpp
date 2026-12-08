#include "render/glyph_texture.hpp"

#include "font/glyph_atlas.hpp"
#include "render/gl_error.hpp"

#include <cstddef>
#include <iostream>

namespace ascii_engine {

GlyphTexture::~GlyphTexture()
{
    if (texture_) {
        glDeleteTextures(1, &texture_);
    }
}

bool GlyphTexture::upload(const GlyphAtlas& atlas)
{
    GLint maxSize{};
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxSize);
    if (!checkGlError("Querying GL_MAX_TEXTURE_SIZE")) {
        return false;
    }
    if (atlas.width <= 0 || atlas.height <= 0 || atlas.width > maxSize || atlas.height > maxSize ||
        atlas.pixels.size() != static_cast<std::size_t>(atlas.width) * atlas.height) {
        std::cerr << "Invalid atlas texture dimensions or payload: " << atlas.width << 'x'
                  << atlas.height << " (GL_MAX_TEXTURE_SIZE " << maxSize << ")\n";
        return false;
    }
    if (texture_) {
        std::cerr << "The glyph atlas texture has already been created.\n";
        return false;
    }

    glGenTextures(1, &texture_);
    if (!texture_) {
        checkGlError("Creating the glyph atlas texture");
        std::cerr << "OpenGL ES returned no atlas texture name.\n";
        return false;
    }

    bind();
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    GLint previousAlignment = 4;
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &previousAlignment);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, atlas.width, atlas.height, 0, GL_RED,
                 GL_UNSIGNED_BYTE, atlas.pixels.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, previousAlignment);
    if (!checkGlError("Uploading the GL_R8 glyph atlas")) {
        return false;
    }

    std::cout << "Atlas texture: GL_R8, " << atlas.pixels.size()
              << " bytes (GL_RED / GL_UNSIGNED_BYTE)\n";
    return true;
}

void GlyphTexture::bind() const
{
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture_);
}

} // namespace ascii_engine
