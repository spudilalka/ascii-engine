#pragma once

#include <ft2build.h>
#include FT_FREETYPE_H

#include <cstdint>
#include <span>

namespace ascii_engine::detail {

// Copies the byte-per-pixel grayscale bitmap into tightly packed, top-down rows.
std::uint64_t unpackGrayBitmap(const FT_Bitmap& bitmap, std::span<std::uint8_t> pixels);

} // namespace ascii_engine::detail
