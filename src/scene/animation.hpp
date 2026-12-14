#pragma once

#include "grid/test_patterns.hpp"

#include "scene/interaction.hpp"
#include <chrono>
#include <string>
#include <string_view>

namespace ascii_engine {

struct AnimationSettings {
    int fps = 30;
    float speed = 0.5F;
    float scale = 1.0F;
    InteractionConfig interaction;
    std::string sceneId, sceneDirectory, ipcInstance;
    bool explicitInteraction{};
};

std::optional<int> parseFps(std::string_view value);
std::optional<float> parseSpeed(std::string_view value);
std::optional<float> parseScale(std::string_view value);

inline constexpr int densityLevels = 64;
using DensityLookup = std::array<unsigned int, densityLevels>;
DensityLookup makeDensityLookup(const GlyphAtlas& atlas);
// Two faintest distinct visible entries in the lookup, each as (density, lookup coordinate).
using LowDensityRamp = std::array<float, 4>;
LowDensityRamp makeLowDensityRamp(const GlyphAtlas& atlas, const DensityLookup& lookup);

class FrameSchedule {
public:
    using Clock = std::chrono::steady_clock;
    using Instant = Clock::time_point;
    FrameSchedule(int fps, Instant start);
    void setFps(int fps, Instant now);
    double seconds(Instant now) const;
    void setRunning(bool running, Instant now);
    bool running() const { return running_; }
    Instant deadline() const { return deadline_; }
    void submitted(Instant frameStart);

private:
    Clock::duration period_;
    Instant deadline_;
    Instant resumed_;
    Clock::duration accumulated_{};
    bool running_ = true;
};

} // namespace ascii_engine
