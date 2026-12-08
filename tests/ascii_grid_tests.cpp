#include "grid/ascii_grid.hpp"
#include "grid/test_patterns.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {

using namespace ascii_engine;

void require(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void testGrid()
{
    constexpr std::array<std::uint8_t, 6> valid{0, 17, 94, 3, 4, 5};
    constexpr std::array<std::uint8_t, 6> invalid{0, 17, 95, 3, 4, 5};
    require(validGrid({{3, 2}, valid}), "Valid grid rejected");
    require(!validGrid({{3, 2}, invalid}), "Invalid glyph accepted");
    require(!validGrid({{6, 2}, valid}), "Short grid accepted");
    require(!validGrid({{3, 1}, valid}), "Long grid accepted");
    require(validGrid({{}, {}}), "Empty grid rejected");
    require(!validGrid({{}, valid}), "Empty grid accepted data");
    require(!gridByteCount({0, 4}) && !gridByteCount({4, 0}) && !gridByteCount({-1, 2}),
            "Invalid grid dimensions accepted");
    require(gridByteCount({3, 2}) == 6, "Wrong grid byte count");
    require(!gridByteCount({std::numeric_limits<int>::max(), 2}), "Grid multiplication overflow");
    require(gridByteCount({std::numeric_limits<int>::max(), 1}) ==
                static_cast<std::size_t>(std::numeric_limits<int>::max()),
            "Incorrect grid cell limit");
    require(completeCells(101, 97, 9, 16) == GridSize{11, 6}, "Incorrect odd framebuffer fit");
    require(completeCells(9, 16, 9, 16) == GridSize{1, 1}, "Incorrect exact-cell fit");
    require(completeCells(8, 100, 9, 16) == GridSize{} &&
                completeCells(100, 15, 9, 16) == GridSize{} &&
                completeCells(100, 100, 0, 16) == GridSize{},
            "Tiny or invalid geometry must produce an empty grid");
}

void testMapping()
{
    for (int point = firstAscii; point <= lastAscii; ++point) {
        require(asciiGlyphIndex(point) == point - firstAscii, "Incorrect ASCII glyph index");
    }
    require(!asciiGlyphIndex(31) && !asciiGlyphIndex(127) && !asciiGlyphIndex(-1),
            "Out-of-range code point accepted");

    std::array<std::uint8_t, 200> mapping{};
    fillMapping(mapping);
    for (std::size_t i = 0; i < mapping.size(); ++i) {
        require(mapping[i] == i % 95, "Incorrect repeating mapping pattern");
    }
}

void testWave()
{
    GlyphAtlas atlas;
    for (int i = 0; i < asciiGlyphCount; ++i) {
        atlas.glyphs[i].codePoint = firstAscii + i;
        atlas.glyphs[i].density = 0.12;
    }
    atlas.glyphs[*asciiGlyphIndex(' ')].density = 0.0;
    atlas.glyphs[*asciiGlyphIndex('@')].density = 0.4;
    const auto palette = makeWavePalette(atlas);
    require(waveGlyph(palette, 0.0) == 0 && waveGlyph(palette, 1.0) == *asciiGlyphIndex('@'),
            "Wave levels did not span the selected coverage range");
    require(waveGlyph(palette, 0.3) == *asciiGlyphIndex('#'),
            "Nearest density or deterministic ASCII tie break is wrong");
    constexpr GridSize size{23, 17};
    std::array<std::uint8_t, 23 * 17> first{}, repeat{}, scaled{}, differentRatio{};
    fillWave(size, 9, 17, palette, first);
    fillWave(size, 9, 17, palette, repeat);
    fillWave(size, 18, 34, palette, scaled);
    fillWave(size, 17, 17, palette, differentRatio);
    require(first == repeat && first == scaled && first != differentRatio,
            "Wave is nondeterministic or does not use the physical cell aspect ratio");
    require(validGrid({size, first}) &&
                std::ranges::all_of(first, [&palette](auto glyph) {
                    return std::ranges::any_of(palette, [glyph](const GlyphCell& cell) {
                        return asciiGlyphIndex(cell.codePoint) == glyph;
                    });
                }) &&
                std::ranges::find(first, 0) != first.end() &&
                std::ranges::find(first, *asciiGlyphIndex('@')) != first.end(),
            "Wave must use multiple valid glyphs from the palette");
}

void testColors()
{
    require(parseRgbColor("00aBcD") == RgbColor{0, 171, 205} &&
                parseRgbColor("FFFFFF") == RgbColor{255, 255, 255} &&
                parseRgbColor("000000") == RgbColor{},
            "Incorrect hex color parsing");
    for (const auto text : {"", "ABC", "#00ABCD", "0x1234", "FF00GG", "+FFFFF", "-FFFFF", " FFFFF", "AABBCCDD"}) {
        require(!parseRgbColor(text), "Invalid color accepted");
    }
}

} // namespace

int main()
{
    try {
        testGrid();
        testMapping();
        testWave();
        testColors();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
