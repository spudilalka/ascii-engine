#pragma once

#include "font/glyph_atlas.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace ascii_engine {

struct GridSize {
    int columns{};
    int rows{};
    bool operator==(const GridSize&) const = default;
};

// Top-left origin, row-major indices. An empty grid is 0 x 0 with no indices.
struct GridView {
    GridSize size;
    std::span<const std::uint8_t> indices;
};

std::optional<std::size_t> gridByteCount(GridSize size);
bool validGrid(GridView grid);
GridSize completeCells(int width, int height, int cellWidth, int cellHeight);

constexpr std::optional<std::uint8_t> asciiGlyphIndex(int codePoint)
{
    if (codePoint < firstAscii || codePoint > lastAscii) {
        return std::nullopt;
    }
    return static_cast<std::uint8_t>(codePoint - firstAscii);
}

struct RgbColor {
    std::uint8_t red{};
    std::uint8_t green{};
    std::uint8_t blue{};
    bool operator==(const RgbColor&) const = default;
};

struct GridColors {
    RgbColor foreground{235, 235, 235};
    RgbColor background{20, 20, 20};
};

std::optional<RgbColor> parseRgbColor(std::string_view text);

} // namespace ascii_engine
