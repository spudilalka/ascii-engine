#include "render/atlas_preview.hpp"

#include "font/glyph_atlas.hpp"
#include "render/gl_error.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>

namespace ascii_engine {
namespace {

constexpr float background = 0.08F;
constexpr float foreground = 0.92F;

// The atlas has top-down rows, so the top of the viewport samples texture v = 0.
constexpr char vertexSource[] = R"glsl(#version 300 es
out vec2 uv;

void main()
{
    const vec2 corners[3] = vec2[3](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
    vec2 position = corners[gl_VertexID];
    gl_Position = vec4(position, 0.0, 1.0);
    uv = vec2(position.x + 1.0, 1.0 - position.y) * 0.5;
}
)glsl";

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

class Shader {
public:
    explicit Shader(GLenum kind) : name{glCreateShader(kind)} {}
    ~Shader() { if (name) { glDeleteShader(name); } }

    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;

    const GLuint name;
};

bool compileShader(GLuint shader, const char* source, const char* label)
{
    if (!shader) {
        checkGlError("Creating an atlas shader");
        std::cerr << "Could not create the atlas " << label << " shader.\n";
        return false;
    }

    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint compiled = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (compiled != GL_TRUE) {
        GLint length{};
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
        std::string log(static_cast<std::size_t>(std::max(1, length)), '\0');
        glGetShaderInfoLog(shader, static_cast<GLsizei>(log.size()), nullptr, log.data());
        std::cerr << "Atlas " << label << " shader compilation failed: " << log.c_str() << '\n';
        return false;
    }

    std::cout << "Atlas " << label << " shader: GLSL ES 3.00 compiled\n";
    return true;
}

} // namespace

AtlasPreview::~AtlasPreview()
{
    if (program_) {
        glUseProgram(0);
        glDeleteProgram(program_);
    }
}

bool AtlasPreview::initialize(const GlyphAtlas& atlas)
{
    if (!texture_.upload(atlas)) {
        return false;
    }
    width_ = atlas.width;
    height_ = atlas.height;

    const Shader vertex{GL_VERTEX_SHADER};
    const Shader fragment{GL_FRAGMENT_SHADER};
    if (!compileShader(vertex.name, vertexSource, "vertex") ||
        !compileShader(fragment.name, fragmentSource, "fragment")) {
        return false;
    }

    program_ = glCreateProgram();
    if (!program_) {
        checkGlError("Creating the atlas program");
        std::cerr << "OpenGL ES returned no atlas program name.\n";
        return false;
    }
    glAttachShader(program_, vertex.name);
    glAttachShader(program_, fragment.name);
    glLinkProgram(program_);
    GLint linked = GL_FALSE;
    glGetProgramiv(program_, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE) {
        GLint length{};
        glGetProgramiv(program_, GL_INFO_LOG_LENGTH, &length);
        std::string log(static_cast<std::size_t>(std::max(1, length)), '\0');
        glGetProgramInfoLog(program_, static_cast<GLsizei>(log.size()), nullptr, log.data());
        std::cerr << "Atlas shader program link failed: " << log.c_str() << '\n';
        return false;
    }
    glDetachShader(program_, vertex.name);
    glDetachShader(program_, fragment.name);

    glUseProgram(program_);
    glUniform1i(glGetUniformLocation(program_, "atlas"), 0);
    glUniform3f(glGetUniformLocation(program_, "foreground"), foreground, foreground, foreground);
    glUniform3f(glGetUniformLocation(program_, "background"), background, background, background);
    if (!checkGlError("Initializing the atlas shader program")) {
        return false;
    }

    std::cout << "Atlas shader program: linked\n";
    return true;
}

void AtlasPreview::draw(int framebufferWidth, int framebufferHeight) const
{
    const double fit = std::min(static_cast<double>(framebufferWidth) / width_,
                                static_cast<double>(framebufferHeight) / height_);
    const double scale = fit >= 1.0 ? std::floor(fit) : fit;
    const int width = std::clamp(static_cast<int>(std::lround(width_ * scale)), 1, framebufferWidth);
    const int height = std::clamp(static_cast<int>(std::lround(height_ * scale)), 1, framebufferHeight);

    glClearColor(background, background, background, 1.0F);
    glClear(GL_COLOR_BUFFER_BIT);
    glViewport((framebufferWidth - width) / 2, (framebufferHeight - height) / 2, width, height);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

} // namespace ascii_engine
