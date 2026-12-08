#pragma once

#include <GLES3/gl3.h>

#include <iostream>
#include <string_view>

namespace ascii_engine {

inline bool checkGlError(std::string_view operation)
{
    const GLenum error = glGetError();
    if (error == GL_NO_ERROR) {
        return true;
    }
    std::cerr << operation << ": OpenGL ES error 0x" << std::hex << error << std::dec << '\n';
    return false;
}

} // namespace ascii_engine
