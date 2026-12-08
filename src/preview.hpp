#pragma once

#include <string>

namespace ascii_engine {

struct AtlasOptions {
    std::string fontPath;
    int fontPixels;
};

int runPreview(bool smokeTest, const AtlasOptions* atlasOptions = nullptr);

} // namespace ascii_engine
