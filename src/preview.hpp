#pragma once

#include "scene/animation.hpp"

#include <optional>
#include <string>

namespace ascii_engine {

struct GridOptions {
    GridPattern pattern{GridPattern::Wave};
    GridColors colors;
};

struct PreviewOptions {
    std::string fontPath;
    int fontPixels;
    std::optional<GridOptions> grid;
    std::optional<AnimationSettings> scene;
    GridColors sceneColors;
};

int runPreview(bool smokeTest, const PreviewOptions* options = nullptr);

} // namespace ascii_engine
