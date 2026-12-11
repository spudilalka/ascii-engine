#pragma once

#include <GLES3/gl3.h>
#include <string_view>

namespace ascii_engine {

inline constexpr char fullscreenTriangle[] = R"glsl(#version 300 es
out vec2 uv;

void main()
{
    const vec2 corners[3] = vec2[3](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    vec2 position = corners[gl_VertexID];
    gl_Position = vec4(position, 0.0, 1.0);
    uv = vec2(position.x + 1.0, 1.0 - position.y) * 0.5;
}
)glsl";

class ShaderProgram {
public:
    ShaderProgram() = default;
    ~ShaderProgram();

    ShaderProgram(const ShaderProgram&) = delete;
    ShaderProgram& operator=(const ShaderProgram&) = delete;

    bool link(const char* vertex, const char* fragment, std::string_view label);
    bool validate(std::string_view label) const;
    void bind() const { glUseProgram(name_); }
    GLint uniform(const char* name) const { return glGetUniformLocation(name_, name); }

private:
    GLuint name_{};
};

} // namespace ascii_engine
