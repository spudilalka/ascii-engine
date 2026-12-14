#pragma once
#include "control/protocol.hpp"
#include "scene/flow_scene.hpp"

namespace ascii_engine {

class RuntimeControl {
public:
    RuntimeControl(FlowScene& scene, const AnimationSettings& settings, GridColors colors);
    void initialize(const GlyphAtlas& atlas);
    const AsciiGridRenderer& glyphRenderer() const { return *renderer_; }
    bool fontChanged{};

    FlowScene& scene;
    const fs::path root;
    Catalog catalog;
    Interaction interaction;
    GridColors colors;
    int fps;
    double speed;
    bool paused{};
    bool dirty{}, resetInput{};
    int width{}, height{}, cellWidth{}, cellHeight{};
    GridSize grid;
    std::string backend = "sdl-preview", output;
    int logicalWidth{}, logicalHeight{}, bufferScale{};
    bool pointerAvailable = true;
    std::string font;
    int fontSize{};
    double sampleSeconds{};
    double sceneTime(double activeSeconds) const;

    void select(std::string_view id, std::optional<Preset> profile = {});
    void cycle(bool next);
    void reload();
    void rescan();
    void chooseParameter();
    void adjustParameter(int direction);
    void resetParameters();
    void toggleTrigger(size_t index);
    void setPaused(bool pause);
    Json::Value request(const Json::Value& request);

private:
    void activate(const Package& target, bool reload, std::optional<Preset> profile);
    void setInteraction(std::string_view name, const Json::Value& value);
    Json::Value parameters() const;
    Json::Value interactionState() const;
    Json::Value sceneList() const;
    void replaceFont(std::string path, int pixels);
    std::unique_ptr<AsciiGridRenderer> renderer_;
    std::uint64_t sceneRevision_{1};
    double phaseOffset_{};
    size_t selected_{};
    const AnimationSettings& settings_;
    std::optional<Preset> override_;
};
} // namespace ascii_engine
