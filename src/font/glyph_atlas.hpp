#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace ascii_engine {

inline constexpr int firstAscii = 32;
inline constexpr int lastAscii = 126;
inline constexpr int asciiGlyphCount = lastAscii - firstAscii + 1;
inline constexpr int defaultFontPixels = 24;
inline constexpr int minFontPixels = 1;
inline constexpr int maxFontPixels = 256;

struct GlyphCell {
    int codePoint{};
    int x{};
    int y{};
    double density{};
};

struct GlyphAtlas {
    static constexpr int columns = 16;
    static constexpr int rows = (asciiGlyphCount + columns - 1) / columns;
    static constexpr int padding = 1;

    std::string family;
    std::string style;
    int advance{};
    int penX{};
    int baseline{};
    int cellWidth{};
    int cellHeight{};
    int width{};
    int height{};
    std::array<GlyphCell, asciiGlyphCount> glyphs{};
    std::vector<std::uint8_t> pixels;

    int strideX() const { return cellWidth + 2 * padding; }
    int strideY() const { return cellHeight + 2 * padding; }
};

// Glyph positions and the byte buffer use a top-left origin.
GlyphAtlas generateGlyphAtlas(const std::string& fontPath, int fontPixels);

} // namespace ascii_engine
