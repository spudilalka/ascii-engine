#pragma once

#include "preview.hpp"

struct SDL_Window;

namespace ascii_engine {

int runScenePreview(SDL_Window* window, GlyphAtlas& atlas, const PreviewOptions& options, bool smokeTest);

} // namespace ascii_engine
