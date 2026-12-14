#include "wallpaper_geometry.hpp"

#include <cstdlib>
#include <iostream>

int main()
{
    using ascii_engine::wallpaperBufferSize;
    constexpr auto fullHd = wallpaperBufferSize(1920, 1080, 1);
    constexpr auto scaled = wallpaperBufferSize(1920, 1080, 2);
    constexpr auto limit = static_cast<uint32_t>(std::numeric_limits<int>::max());
    if (!fullHd || fullHd->width != 1920 || fullHd->height != 1080 ||
        !scaled || scaled->width != 3840 || scaled->height != 2160 ||
        !wallpaperBufferSize(limit / 2, 1, 2) ||
        wallpaperBufferSize(limit / 2 + 1, 1, 2) || wallpaperBufferSize(1, limit, 2) ||
        wallpaperBufferSize(0, 1080, 1) || wallpaperBufferSize(1920, 0, 1) ||
        wallpaperBufferSize(1920, 1080, 0) || wallpaperBufferSize(1920, 1080, -1)) {
        std::cerr << "Wallpaper buffer scaling or dimension validation failed\n";
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
