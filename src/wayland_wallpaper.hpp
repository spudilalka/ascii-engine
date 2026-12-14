#pragma once

#include "preview.hpp"
#include <string_view>

namespace ascii_engine {
int listWaylandOutputs();
int runWallpaper(const PreviewOptions& options, std::string_view output);
}
