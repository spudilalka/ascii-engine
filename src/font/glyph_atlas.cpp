#include "font/glyph_atlas.hpp"
#include "font/gray_bitmap.hpp"

#include FT_OUTLINE_H

#include <algorithm>
#include <cstddef>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <type_traits>

namespace ascii_engine {
namespace detail {

std::uint64_t unpackGrayBitmap(const FT_Bitmap& bitmap, std::span<std::uint8_t> pixels)
{
    const auto width = std::size_t{bitmap.width};
    const auto rows = std::size_t{bitmap.rows};
    if (width == 0 || rows == 0) {
        if (!pixels.empty()) {
            throw std::runtime_error("Expected an empty destination for the empty bitmap");
        }
        return 0;
    }
    if (bitmap.pixel_mode != FT_PIXEL_MODE_GRAY || bitmap.num_grays < 2 || bitmap.num_grays > 256) {
        throw std::runtime_error("Expected a byte-per-pixel grayscale glyph bitmap");
    }

    const auto pitch = std::int64_t{bitmap.pitch};
    const auto rowBytes = static_cast<std::size_t>(pitch < 0 ? -pitch : pitch);
    if (!bitmap.buffer || rowBytes < width || rows > std::numeric_limits<std::ptrdiff_t>::max() / rowBytes ||
        pixels.size() != width * rows) {
        throw std::runtime_error("Invalid grayscale glyph bitmap storage");
    }

    const unsigned int maxGray = bitmap.num_grays - 1;
    std::uint64_t sum = 0;
    for (std::size_t y = 0; y < rows; ++y) {
        // FreeType starts at the lowest address. For negative pitch the top row is last.
        const auto row = pitch < 0 ? rows - 1 - y : y;
        const auto* source = bitmap.buffer + row * rowBytes;
        auto* destination = pixels.data() + y * width;
        for (std::size_t x = 0; x < width; ++x) {
            const unsigned int level = std::min<unsigned int>(source[x], maxGray);
            destination[x] = static_cast<std::uint8_t>((level * 255 + maxGray / 2) / maxGray);
            sum += destination[x];
        }
    }
    return sum;
}

} // namespace detail

namespace {

constexpr int onePixel = 64;
constexpr int maxGlyphExtent = 1024;
constexpr std::size_t maxAtlasBytes = 16 * 1024 * 1024;

void requireFt(FT_Error error, std::string_view operation)
{
    if (error) {
        throw std::runtime_error(std::string(operation) + " (FreeType error " +
                                 std::to_string(error) + ")");
    }
}

int pixelCeiling(FT_Pos value)
{
    constexpr auto limit = maxGlyphExtent * onePixel;
    if (value < -limit || value > limit) {
        throw std::runtime_error("Font metrics exceed the supported pixel bounds");
    }
    return static_cast<int>((value + (value > 0 ? onePixel - 1 : 0)) / onePixel);
}

struct RasterizedGlyph {
    int left{};
    int top{};
    int width{};
    int height{};
    std::size_t offset{};
    std::uint64_t coverage{};
};

RasterizedGlyph rasterize(FT_Face face, int codePoint, int advance,
                          std::vector<std::uint8_t>& bitmaps)
{
    const std::string glyph = "ASCII " + std::to_string(codePoint);
    const auto index = FT_Get_Char_Index(face, static_cast<FT_ULong>(codePoint));
    if (index == 0) {
        throw std::runtime_error("Font is missing " + glyph);
    }

    requireFt(FT_Load_Glyph(face, index, FT_LOAD_NO_BITMAP | FT_LOAD_TARGET_NORMAL),
              "Loading glyph " + glyph);
    const FT_GlyphSlot slot = face->glyph;
    if (slot->format != FT_GLYPH_FORMAT_OUTLINE || pixelCeiling(slot->advance.x) != advance) {
        throw std::runtime_error("Expected a fixed-advance outline for " + glyph);
    }
    FT_BBox bounds{};
    FT_Outline_Get_CBox(&slot->outline, &bounds);
    constexpr auto limit = maxGlyphExtent * onePixel;
    if (bounds.xMin < -limit || bounds.yMin < -limit || bounds.xMax > limit || bounds.yMax > limit) {
        throw std::runtime_error("Outline exceeds supported pixel bounds for " + glyph);
    }
    requireFt(FT_Render_Glyph(slot, FT_RENDER_MODE_NORMAL), "Rasterizing glyph " + glyph);

    const auto& bitmap = slot->bitmap;
    if (bitmap.width > maxGlyphExtent || bitmap.rows > maxGlyphExtent) {
        throw std::runtime_error("Glyph bitmap exceeds supported dimensions for " + glyph);
    }
    const auto size = std::size_t{bitmap.width} * bitmap.rows;
    if (size > maxAtlasBytes - bitmaps.size()) {
        throw std::runtime_error("Glyph bitmaps exceed the 16 MiB staging limit");
    }
    const auto offset = bitmaps.size();
    bitmaps.resize(offset + size);
    std::uint64_t coverage{};
    try {
        coverage = detail::unpackGrayBitmap(bitmap, std::span{bitmaps}.subspan(offset, size));
    } catch (const std::runtime_error& error) {
        throw std::runtime_error(glyph + ": " + error.what());
    }
    if ((codePoint == firstAscii) != (coverage == 0)) {
        throw std::runtime_error("Unexpected empty or non-empty bitmap for " + glyph);
    }
    return {slot->bitmap_left, slot->bitmap_top, static_cast<int>(bitmap.width),
            static_cast<int>(bitmap.rows), offset, coverage};
}

} // namespace

GlyphAtlas generateGlyphAtlas(const std::string& fontPath, int fontPixels)
{
    if (fontPixels < minFontPixels || fontPixels > maxFontPixels) {
        throw std::runtime_error("Font pixel size must be between 1 and 256");
    }

    FT_Library rawLibrary{};
    requireFt(FT_Init_FreeType(&rawLibrary), "Initializing FreeType");
    const std::unique_ptr<std::remove_pointer_t<FT_Library>, decltype(&FT_Done_FreeType)>
        library{rawLibrary, FT_Done_FreeType};

    FT_Face rawFace{};
    requireFt(FT_New_Face(library.get(), fontPath.c_str(), 0, &rawFace),
              "Opening font '" + fontPath + "'");
    const std::unique_ptr<std::remove_pointer_t<FT_Face>, decltype(&FT_Done_Face)>
        face{rawFace, FT_Done_Face};

    if (!FT_IS_SCALABLE(face.get()) || !FT_IS_FIXED_WIDTH(face.get())) {
        throw std::runtime_error("Expected a scalable monospace font");
    }
    requireFt(FT_Select_Charmap(face.get(), FT_ENCODING_UNICODE), "Selecting the Unicode character map");
    requireFt(FT_Set_Pixel_Sizes(face.get(), 0, static_cast<FT_UInt>(fontPixels)),
              "Setting font pixel size");

    GlyphAtlas atlas;
    atlas.family = face->family_name ? face->family_name : "(unknown)";
    atlas.style = face->style_name ? face->style_name : "(unknown)";
    // Read the hinted advance from a glyph. The size metric is only an estimate.
    const auto space = FT_Get_Char_Index(face.get(), firstAscii);
    if (space == 0) {
        throw std::runtime_error("Font is missing ASCII 32");
    }
    requireFt(FT_Load_Glyph(face.get(), space, FT_LOAD_NO_BITMAP | FT_LOAD_TARGET_NORMAL),
              "Loading space metrics");
    atlas.advance = pixelCeiling(face->glyph->advance.x);
    if (atlas.advance <= 0) {
        throw std::runtime_error("Font has no positive horizontal advance");
    }

    int left = 0;
    int right = atlas.advance;
    int top = std::max(0, pixelCeiling(face->size->metrics.ascender));
    int bottom = std::max(0, -pixelCeiling(face->size->metrics.descender));
    std::array<RasterizedGlyph, asciiGlyphCount> glyphs{};
    std::vector<std::uint8_t> bitmaps;
    for (int i = 0; i < asciiGlyphCount; ++i) {
        auto& glyph = glyphs[i];
        glyph = rasterize(face.get(), firstAscii + i, atlas.advance, bitmaps);
        if (glyph.coverage != 0) {
            left = std::min(left, glyph.left);
            right = std::max(right, glyph.left + glyph.width);
            top = std::max(top, glyph.top);
            bottom = std::max(bottom, glyph.height - glyph.top);
        }
    }

    atlas.penX = -left;
    atlas.baseline = top;
    atlas.cellWidth = right - left;
    atlas.cellHeight = top + bottom;
    if (atlas.cellWidth > maxGlyphExtent || atlas.cellHeight <= 0 || atlas.cellHeight > maxGlyphExtent) {
        throw std::runtime_error("Logical glyph cell exceeds supported dimensions");
    }
    atlas.width = GlyphAtlas::columns * atlas.strideX();
    atlas.height = GlyphAtlas::rows * atlas.strideY();
    const auto byteCount = static_cast<std::size_t>(atlas.width) * atlas.height;
    if (byteCount > maxAtlasBytes) {
        throw std::runtime_error("Glyph atlas exceeds the 16 MiB pixel buffer limit");
    }
    atlas.pixels.resize(byteCount);

    const double maxCoverage = 255.0 * atlas.cellWidth * atlas.cellHeight;
    for (int i = 0; i < asciiGlyphCount; ++i) {
        const auto& glyph = glyphs[i];
        const int x = i % GlyphAtlas::columns * atlas.strideX() + GlyphAtlas::padding;
        const int y = i / GlyphAtlas::columns * atlas.strideY() + GlyphAtlas::padding;
        atlas.glyphs[i] = {firstAscii + i, x, y, static_cast<double>(glyph.coverage) / maxCoverage};
        if (glyph.coverage == 0) {
            continue;
        }

        const int glyphX = x + atlas.penX + glyph.left;
        const int glyphY = y + atlas.baseline - glyph.top;
        for (int row = 0; row < glyph.height; ++row) {
            const auto source = bitmaps.data() + glyph.offset + row * glyph.width;
            const auto destination = atlas.pixels.data() + (glyphY + row) * atlas.width + glyphX;
            std::copy_n(source, glyph.width, destination);
        }
    }
    return atlas;
}

} // namespace ascii_engine
