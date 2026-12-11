#pragma once

#include "render/ascii_grid_renderer.hpp"
#include "scene/animation.hpp"

namespace ascii_engine {

class FlowScene {
public:
    FlowScene() = default;
    ~FlowScene();
    FlowScene(const FlowScene&) = delete;
    FlowScene& operator=(const FlowScene&) = delete;

    bool initialize(const GlyphAtlas& atlas, float scale);
    bool generate(GridSize size, double sceneSeconds);
    GridTextureView grid() const { return {texture_, size_}; }

private:
    ShaderProgram program_;
    GLuint texture_{};
    GLuint framebuffer_{};
    GLint maxSize_{};
    GLint phase_{};
    GLint dimensions_{};
    GridSize allocated_{};
    GridSize size_{};
};

} // namespace ascii_engine
