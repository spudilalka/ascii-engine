#pragma once

#include "grid/test_patterns.hpp"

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
};

int runPreview(bool smokeTest, const PreviewOptions* options = nullptr);

} // namespace ascii_engine
