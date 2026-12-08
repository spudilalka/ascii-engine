#include "font/glyph_atlas.hpp"
#include "font/gray_bitmap.hpp"

#include FT_BITMAP_H

#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <type_traits>

namespace {

using namespace ascii_engine;

void require(bool condition, std::string_view message)
{
    if (!condition) {
        throw std::runtime_error(std::string(message));
    }
}

void requireAtlasError(const std::string& path, int size, std::string_view expected)
{
    try {
        (void)generateGlyphAtlas(path, size);
    } catch (const std::runtime_error& error) {
        require(std::string_view{error.what()}.contains(expected), error.what());
        return;
    }
    throw std::runtime_error("Expected glyph atlas generation to fail");
}

void testBitmapRows()
{
    std::array<unsigned char, 8> topDown{0, 1, 2, 99, 3, 2, 1, 88};
    std::array<unsigned char, 8> bottomUp{3, 2, 1, 88, 0, 1, 2, 99};
    const std::array<std::uint8_t, 6> expected{0, 85, 170, 255, 170, 85};
    std::array<std::uint8_t, 6> actual{};
    FT_Bitmap bitmap{};
    bitmap.rows = 2;
    bitmap.width = 3;
    bitmap.pitch = 4;
    bitmap.buffer = topDown.data();
    bitmap.num_grays = 4;
    bitmap.pixel_mode = FT_PIXEL_MODE_GRAY;
    require(detail::unpackGrayBitmap(bitmap, actual) == 765 && actual == expected,
            "Positive pitch, padded rows, or grayscale normalization is incorrect");

    bitmap.pitch = -4;
    bitmap.buffer = bottomUp.data();
    require(detail::unpackGrayBitmap(bitmap, actual) == 765 && actual == expected,
            "Negative pitch did not preserve the expected top-down row order");

    bitmap.pixel_mode = FT_PIXEL_MODE_MONO;
    try {
        (void)detail::unpackGrayBitmap(bitmap, actual);
    } catch (const std::runtime_error& error) {
        require(std::string_view{error.what()}.contains("grayscale"), error.what());
        return;
    }
    throw std::runtime_error("Unsupported bitmap mode was accepted");
}

void compareFontBitmaps(const GlyphAtlas& atlas, const std::string& path, int size)
{
    FT_Library rawLibrary{};
    require(FT_Init_FreeType(&rawLibrary) == 0, "Cannot initialize reference FreeType");
    const std::unique_ptr<std::remove_pointer_t<FT_Library>, decltype(&FT_Done_FreeType)>
        library{rawLibrary, FT_Done_FreeType};

    FT_Face rawFace{};
    require(FT_New_Face(library.get(), path.c_str(), 0, &rawFace) == 0, "Cannot open reference font");
    const std::unique_ptr<std::remove_pointer_t<FT_Face>, decltype(&FT_Done_Face)>
        face{rawFace, FT_Done_Face};
    require(FT_Select_Charmap(face.get(), FT_ENCODING_UNICODE) == 0, "Cannot select Unicode");
    require(FT_Set_Pixel_Sizes(face.get(), 0, size) == 0, "Cannot set reference font size");

    for (const auto& cell : atlas.glyphs) {
        require(FT_Load_Char(face.get(), static_cast<FT_ULong>(cell.codePoint),
                             FT_LOAD_RENDER | FT_LOAD_NO_BITMAP | FT_LOAD_TARGET_NORMAL) == 0,
                "Cannot render reference glyph");
        const auto* slot = face->glyph;
        const auto& bitmap = slot->bitmap;
        const int width = static_cast<int>(bitmap.width);
        const int height = static_cast<int>(bitmap.rows);
        if (width == 0 || height == 0) {
            require(cell.codePoint == firstAscii, "Reference unexpectedly has an empty glyph");
            continue;
        }

        const int left = atlas.penX + slot->bitmap_left;
        const int top = atlas.baseline - slot->bitmap_top;
        require(left >= 0 && top >= 0 && left + width <= atlas.cellWidth &&
                    top + height <= atlas.cellHeight,
                "Glyph bitmap is clipped by the cell");
        require(atlas.advance * 64 == slot->advance.x, "Incorrect fixed horizontal advance");

        FT_Bitmap reference{};
        FT_Bitmap_Init(&reference);
        reference.pitch = 1;
        const FT_Error conversion = FT_Bitmap_Convert(library.get(), &bitmap, &reference, 1);
        bool equal = conversion == 0 && bitmap.pixel_mode == FT_PIXEL_MODE_GRAY;
        if (equal) {
            for (int y = 0; y < atlas.cellHeight; ++y) {
                for (int x = 0; x < atlas.cellWidth; ++x) {
                    unsigned int expected = 0;
                    if (x >= left && x < left + width && y >= top && y < top + height) {
                        const auto level = reference.buffer[(y - top) * reference.pitch + x - left];
                        const unsigned int maxGray = bitmap.num_grays - 1;
                        expected = (level * 255U + maxGray / 2) / maxGray;
                    }
                    equal &= atlas.pixels[(cell.y + y) * atlas.width + cell.x + x] == expected;
                }
            }
        }
        FT_Bitmap_Done(library.get(), &reference);
        require(equal, "Atlas pixels differ from the reference glyph at the common pen and baseline");
    }
}

void testAtlas(const std::string& path, int size)
{
    const auto atlas = generateGlyphAtlas(path, size);
    require(atlas.glyphs.size() == 95, "Wrong glyph count");
    require(atlas.cellWidth > 0 && atlas.cellHeight > 0 && atlas.baseline >= 0 &&
                atlas.baseline <= atlas.cellHeight && atlas.penX >= 0 &&
                atlas.penX + atlas.advance <= atlas.cellWidth,
            "Invalid logical geometry");
    require(atlas.width == 16 * atlas.strideX() && atlas.height == 6 * atlas.strideY() &&
                atlas.pixels.size() == static_cast<std::size_t>(atlas.width) * atlas.height,
            "Invalid texture geometry or storage");

    for (std::size_t i = 0; i < atlas.glyphs.size(); ++i) {
        const auto& cell = atlas.glyphs[i];
        require(cell.codePoint == static_cast<int>(i) + 32, "Wrong code point order");
        require(cell.x == static_cast<int>(i % 16) * atlas.strideX() + GlyphAtlas::padding &&
                    cell.y == static_cast<int>(i / 16) * atlas.strideY() + GlyphAtlas::padding &&
                    cell.x + atlas.cellWidth < atlas.width &&
                    cell.y + atlas.cellHeight < atlas.height,
                "Invalid logical cell bounds");
        std::uint64_t sum = 0;
        for (int y = 0; y < atlas.cellHeight; ++y) {
            for (int x = 0; x < atlas.cellWidth; ++x) {
                sum += atlas.pixels[(cell.y + y) * atlas.width + cell.x + x];
            }
        }
        require((i == 0) == (sum == 0), "Space is not empty or a visible glyph has no ink");
        const double normalized = static_cast<double>(sum) / (255.0 * atlas.cellWidth * atlas.cellHeight);
        require(cell.density >= 0 && cell.density <= 1 && std::abs(cell.density - normalized) < 1e-12,
                "Incorrect normalized coverage density");
    }

    for (int y = 0; y < atlas.height; ++y) {
        for (int x = 0; x < atlas.width; ++x) {
            const int dx = x % atlas.strideX() - GlyphAtlas::padding;
            const int dy = y % atlas.strideY() - GlyphAtlas::padding;
            const int index = y / atlas.strideY() * 16 + x / atlas.strideX();
            if (dx < 0 || dx >= atlas.cellWidth || dy < 0 || dy >= atlas.cellHeight || index == 95) {
                require(atlas.pixels[y * atlas.width + x] == 0, "Atlas padding or unused cell has ink");
            }
        }
    }
    compareFontBitmaps(atlas, path, size);
}

} // namespace

int main(int argc, char* argv[])
{
    try {
        require(argc == 2, "Expected exactly one test mode or font path");
        if (std::string_view{argv[1]} == "--bitmap") {
            testBitmapRows();
        } else {
            const std::string path{argv[1]};
            require(!path.empty(), "Set -DASCII_ENGINE_TEST_FONT=/path/to/an/installed/mono-font.ttf");
            requireAtlasError("", defaultFontPixels, "Opening font");
            requireAtlasError(path, minFontPixels - 1, "Font pixel size");
            requireAtlasError(path, maxFontPixels + 1, "Font pixel size");
            testAtlas(path, defaultFontPixels);
            testAtlas(path, 40);
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
