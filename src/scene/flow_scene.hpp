#pragma once

#include "render/ascii_grid_renderer.hpp"
#include "scene/animation.hpp"
#include "scene/package.hpp"
#include <memory>

namespace ascii_engine {

class FlowScene {
    struct GridStorage;
public:
    // Mutable rendering and simulation state belongs to the output that advances it.
    class Target {
    public:
        Target();
        ~Target();
        GridTextureView grid() const;
        void discardAgentInput();
    private:
        friend class FlowScene;
        std::unique_ptr<GridStorage> storage_;
        GridSize rendered_{};
        std::optional<Agents> agents_;
        uint64_t simulationRevision_{}, agentSettingsRevision_{};
    };

    struct AtlasTarget {
        Target& target;
        GridSize grid;
    };

    FlowScene() = default;
    FlowScene(const FlowScene&) = delete;
    FlowScene& operator=(const FlowScene&) = delete;

    bool initialize(const GlyphAtlas& atlas, float scale, const Package& package);
    bool replaceAtlas(const GlyphAtlas& atlas, GridSize grid);
    bool replaceAtlasForTargets(const GlyphAtlas& atlas, std::span<const AtlasTarget> targets);
    bool activate(const Package& package, bool preserveValues);
    const Package& active() const { return active_; }
    Value parameter(size_t index) const { return values_.at(index).value; }
    bool setParameter(size_t index, Value value);
    void adjustParameter(size_t index, int direction);
    void resetParameters();
    bool generate(GridSize size, double sceneSeconds, const InteractionFrame& input = {},
                  const InteractionConfig& config = {}, double activeSeconds = 0)
    {
        return generate(defaultTarget_, size, sceneSeconds, input, config, activeSeconds);
    }
    bool generate(Target& target, GridSize size, double sceneSeconds, const InteractionFrame& input,
                  const InteractionConfig& config, double activeSeconds);
    void agentInput(AgentInput kind, Point pixel, GridSize size, double seconds)
    {
        agentInput(defaultTarget_, kind, pixel, size, seconds);
    }
    void agentInput(Target& target, AgentInput kind, Point pixel, GridSize size, double seconds);
    void discardAgentInput() { defaultTarget_.discardAgentInput(); }
    const Agents* agents() const { return defaultTarget_.agents_ ? &*defaultTarget_.agents_ : nullptr; }
    GridTextureView grid() const { return defaultTarget_.grid(); }
    Target& defaultTarget() { return defaultTarget_; }

private:
    bool validGridSize(GridSize size) const;
    std::unique_ptr<GridStorage> prepareGrid(GridSize size) const;
    void configureAgents();
    void syncAgents(Target& target);
    Target defaultTarget_;
    std::unique_ptr<ShaderProgram> program_;
    Package active_;
    struct Uniform {
        GLint location;
        Value value;
    };
    std::vector<Uniform> values_;
    AgentSettings agentSettings_;
    uint64_t simulationRevision_{}, agentSettingsRevision_{};
    GLint agentCount_{}, agentView_{}, agentPose_{}, agentStyle_{};
    DensityLookup lookup_{};
    LowDensityRamp lowDensityRamp_{};
    int cellWidth_{}, cellHeight_{};
    float scale_{};
    GLint activeTime_{}, maxSize_{};
    GLint phase_{}, lookupLocation_{}, cellPixels_{}, lowDensityRampLocation_{};
    GLint cursor_{}, waveParams_{}, count_{}, impulses_{};
    GLint dimensions_{};
};

} // namespace ascii_engine
