#include "grid/ascii_grid.hpp"

#include <algorithm>
#include <charconv>
#include <limits>

namespace ascii_engine {

std::optional<std::size_t> gridByteCount(GridSize size)
{
    if (size == GridSize{}) {
        return 0;
    }
    // Bound the product before multiplying. Allow up to INT_MAX one-byte cells.
    if (size.columns <= 0 || size.rows <= 0 ||
        size.columns > std::numeric_limits<int>::max() / size.rows) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(size.columns * size.rows);
}

bool validGrid(GridView grid)
{
    const auto bytes = gridByteCount(grid.size);
    return bytes && *bytes == grid.indices.size() &&
           std::ranges::all_of(grid.indices, [](std::uint8_t index) {
               return index < asciiGlyphCount;
           });
}

GridSize completeCells(int width, int height, int cellWidth, int cellHeight)
{
    if (cellWidth <= 0 || cellHeight <= 0 || width < cellWidth || height < cellHeight) {
        return {};
    }
    return {width / cellWidth, height / cellHeight};
}

std::optional<RgbColor> parseRgbColor(std::string_view text)
{
    if (text.size() != 6) {
        return std::nullopt;
    }
    unsigned int rgb{};
    const auto end = text.data() + text.size();
    const auto [parsed, error] = std::from_chars(text.data(), end, rgb, 16);
    if (error != std::errc{} || parsed != end) {
        return std::nullopt;
    }
    return RgbColor{static_cast<std::uint8_t>(rgb >> 16), static_cast<std::uint8_t>(rgb >> 8),
                    static_cast<std::uint8_t>(rgb)};
}

} // namespace ascii_engine
