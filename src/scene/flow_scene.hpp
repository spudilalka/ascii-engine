#pragma once

#include "render/ascii_grid_renderer.hpp"
#include "scene/animation.hpp"
#include "scene/package.hpp"
#include <memory>

namespace ascii_engine {

class FlowScene {
public:
    FlowScene() = default;
    ~FlowScene();
    FlowScene(const FlowScene&) = delete;
    FlowScene& operator=(const FlowScene&) = delete;

    bool initialize(const GlyphAtlas& atlas, float scale, const Package& package);
    bool replaceAtlas(const GlyphAtlas& atlas, GridSize grid);
    bool activate(const Package& package, bool preserveValues);
    const Package& active() const { return active_; }
    Value parameter(size_t index) const { return values_.at(index).value; }
    bool setParameter(size_t index, Value value);
    void adjustParameter(size_t index, int direction);
    void resetParameters();
    bool generate(GridSize size, double sceneSeconds, const InteractionFrame& input = {},
                  const InteractionConfig& config = {}, double activeSeconds = 0);
    void agentInput(AgentInput kind, Point pixel, GridSize size, double seconds);
    void discardAgentInput();
    const Agents* agents() const { return agents_.get(); }
    GridTextureView grid() const { return {texture_, size_}; }

private:
    std::unique_ptr<ShaderProgram> program_;
    Package active_;
    struct Uniform {
        GLint location;
        Value value;
    };
    std::vector<Uniform> values_;
    std::unique_ptr<Agents> agents_;
    GLint agentCount_{}, agentView_{}, agentPose_{}, agentStyle_{};
    void configureAgents();
    DensityLookup lookup_{};
    LowDensityRamp lowDensityRamp_{};
    int cellWidth_{}, cellHeight_{};
    float scale_{};
    GLint activeTime_{};
    GLuint texture_{};
    GLuint framebuffer_{};
    GLint maxSize_{};
    GLint phase_{}, lookupLocation_{}, cellPixels_{}, lowDensityRampLocation_{};
    GLint cursor_{}, waveParams_{}, count_{}, impulses_{};
    GLint dimensions_{};
    GridSize allocated_{};
    GridSize size_{};
};

} // namespace ascii_engine
