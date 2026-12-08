#include "grid/test_patterns.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace ascii_engine {

WavePalette makeWavePalette(const GlyphAtlas& atlas)
{
    constexpr std::string_view characters = " .:-=+*#%@";
    WavePalette palette{};
    for (std::size_t i = 0; i < characters.size(); ++i) {
        palette[i] = atlas.glyphs[*asciiGlyphIndex(characters[i])];
    }
    std::ranges::sort(palette, [](const GlyphCell& a, const GlyphCell& b) {
        return a.density == b.density ? a.codePoint < b.codePoint : a.density < b.density;
    });
    return palette;
}

std::uint8_t waveGlyph(const WavePalette& palette, double level)
{
    const double target = std::lerp(palette.front().density, palette.back().density,
                                    std::clamp(level, 0.0, 1.0));
    const auto nearest = std::ranges::min_element(palette, {}, [target](const GlyphCell& glyph) {
        return std::abs(glyph.density - target);
    });
    return *asciiGlyphIndex(nearest->codePoint);
}

void fillMapping(std::span<std::uint8_t> output)
{
    for (std::size_t i = 0; i < output.size(); ++i) {
        output[i] = static_cast<std::uint8_t>(i % asciiGlyphCount);
    }
}

void fillWave(GridSize size, int cellWidth, int cellHeight, const WavePalette& palette,
              std::span<std::uint8_t> output)
{
    if (size.columns <= 0 || size.rows <= 0 || cellWidth <= 0 || cellHeight <= 0 ||
        gridByteCount(size) != output.size()) {
        return;
    }
    const double width = static_cast<double>(size.columns) * cellWidth;
    const double height = static_cast<double>(size.rows) * cellHeight;
    const double unit = std::min(width, height);
    constexpr double tau = 2.0 * std::numbers::pi;
    std::size_t i = 0;
    for (int row = 0; row < size.rows; ++row) {
        const double y = ((row + 0.5) * cellHeight - height / 2.0) / unit;
        for (int column = 0; column < size.columns; ++column) {
            const double x = ((column + 0.5) * cellWidth - width / 2.0) / unit;
            const double phase = 2.0 * y + 0.45 * std::sin(tau * 1.2 * x) +
                                 0.30 * std::cos(tau * (x - y));
            output[i++] = waveGlyph(palette, 0.5 + 0.5 * std::sin(tau * phase));
        }
    }
}

} // namespace ascii_engine
