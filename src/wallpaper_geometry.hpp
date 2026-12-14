#pragma once

#include <cstdint>
#include <limits>
#include <optional>

namespace ascii_engine {

struct WallpaperBufferSize {
    int width;
    int height;
};

constexpr std::optional<WallpaperBufferSize> wallpaperBufferSize(uint32_t width, uint32_t height, int scale)
{
    if (scale < 1 || width == 0 || height == 0)
        return std::nullopt;
    const auto limit = static_cast<uint32_t>(std::numeric_limits<int>::max() / scale);
    if (width > limit || height > limit)
        return std::nullopt;
    return WallpaperBufferSize{static_cast<int>(width) * scale, static_cast<int>(height) * scale};
}

} // namespace ascii_engine
