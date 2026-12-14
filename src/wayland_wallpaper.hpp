#pragma once

#include "preview.hpp"

#include <span>
#include <string>

namespace ascii_engine {
int listWaylandOutputs();
int runWallpaper(const PreviewOptions& options, std::span<const std::string> outputs);
} // namespace ascii_engine
