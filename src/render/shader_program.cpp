#include "render/shader_program.hpp"

#include "render/gl_error.hpp"

#include <algorithm>
#include <iostream>
#include <string>

namespace ascii_engine {
namespace {

class Shader {
public:
    explicit Shader(GLenum kind) : name{glCreateShader(kind)} {}
    ~Shader()
    {
        if (name) {
            glDeleteShader(name);
        }
    }

    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;

    const GLuint name;
};

bool compile(GLuint shader, const char* source, std::string_view label, std::string_view stage)
{
    if (!shader) {
        checkGlError("Creating shader");
        std::cerr << "Could not create the " << label << ' ' << stage << " shader.\n";
        return false;
    }
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint compiled{};
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (!compiled) {
        GLint length{};
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
        std::string log(static_cast<std::size_t>(std::max(1, length)), '\0');
        glGetShaderInfoLog(shader, static_cast<GLsizei>(log.size()), nullptr, log.data());
        std::cerr << label << ' ' << stage << " shader compilation failed: " << log.c_str() << '\n';
        return false;
    }
    std::cout << label << ' ' << stage << " shader: GLSL ES 3.00 compiled\n";
    return true;
}

} // namespace

ShaderProgram::~ShaderProgram()
{
    if (name_) {
        GLint current{};
        glGetIntegerv(GL_CURRENT_PROGRAM, &current);
        if (static_cast<GLuint>(current) == name_) {
            glUseProgram(0);
        }
        glDeleteProgram(name_);
    }
}

bool ShaderProgram::validate(std::string_view label) const
{
    glValidateProgram(name_);
    GLint valid{};
    glGetProgramiv(name_, GL_VALIDATE_STATUS, &valid);
    if (valid) return true;
    GLint length{};
    glGetProgramiv(name_, GL_INFO_LOG_LENGTH, &length);
    std::string log(static_cast<std::size_t>(std::max(1, length)), '\0');
    glGetProgramInfoLog(name_, static_cast<GLsizei>(log.size()), nullptr, log.data());
    std::cerr << label << " program validation failed: " << log.c_str() << '\n';
    return false;
}

bool ShaderProgram::link(const char* vertexSource, const char* fragmentSource, std::string_view label)
{
    if (name_) {
        std::cerr << "The " << label << " shader program already exists.\n";
        return false;
    }
    const Shader vertex{GL_VERTEX_SHADER};
    const Shader fragment{GL_FRAGMENT_SHADER};
    if (!compile(vertex.name, vertexSource, label, "vertex") ||
        !compile(fragment.name, fragmentSource, label, "fragment")) {
        return false;
    }
    name_ = glCreateProgram();
    if (!name_) {
        checkGlError("Creating shader program");
        std::cerr << "Could not create the " << label << " shader program.\n";
        return false;
    }
    glAttachShader(name_, vertex.name);
    glAttachShader(name_, fragment.name);
    glLinkProgram(name_);
    GLint linked{};
    glGetProgramiv(name_, GL_LINK_STATUS, &linked);
    if (!linked) {
        GLint length{};
        glGetProgramiv(name_, GL_INFO_LOG_LENGTH, &length);
        std::string log(static_cast<std::size_t>(std::max(1, length)), '\0');
        glGetProgramInfoLog(name_, static_cast<GLsizei>(log.size()), nullptr, log.data());
        std::cerr << label << " shader program link failed: " << log.c_str() << '\n';
        return false;
    }
    glDetachShader(name_, vertex.name);
    glDetachShader(name_, fragment.name);
    if (!checkGlError("Linking shader program")) {
        return false;
    }
    std::cout << label << " shader program: linked\n";
    return true;
}

} // namespace ascii_engine
