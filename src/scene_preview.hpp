#pragma once

#include "scene/animation.hpp"

struct SDL_Window;

namespace ascii_engine {

int runScenePreview(SDL_Window* window, GlyphAtlas& atlas, const AnimationSettings& settings,
                    GridColors colors, bool smokeTest);

} // namespace ascii_engine
