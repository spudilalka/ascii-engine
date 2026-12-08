#pragma once

#include "grid/ascii_grid.hpp"

namespace ascii_engine {

enum class GridPattern { Mapping, Wave };
inline constexpr int defaultGridFontPixels = 16;

using WavePalette = std::array<GlyphCell, 10>;

WavePalette makeWavePalette(const GlyphAtlas& atlas);
std::uint8_t waveGlyph(const WavePalette& palette, double level);
void fillMapping(std::span<std::uint8_t> output);
void fillWave(GridSize size, int cellWidth, int cellHeight, const WavePalette& palette,
              std::span<std::uint8_t> output);

} // namespace ascii_engine
