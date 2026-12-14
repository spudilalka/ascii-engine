#pragma once

#include "scene/interaction.hpp"

#include <array>
#include <string_view>

namespace ascii_engine {

enum class WallpaperInput { None, Surface, Hyprland };
inline constexpr std::array<std::string_view, 3> wallpaperInputNames{"none", "surface", "hyprland"};

constexpr std::optional<WallpaperInput> parseWallpaperInput(std::string_view value)
{
    for (size_t n = 0; n < wallpaperInputNames.size(); ++n)
        if (wallpaperInputNames[n] == value)
            return static_cast<WallpaperInput>(n);
    return {};
}

constexpr std::string_view wallpaperInputName(WallpaperInput mode)
{
    return wallpaperInputNames[static_cast<size_t>(mode)];
}

struct PointerArea {
    int x{}, y{}, width{}, height{};
    std::optional<Point> local(Point global) const
    {
        Point p{global.x - x, global.y - y};
        if (p.x >= 0 && p.y >= 0 && p.x < width && p.y < height)
            return p;
        return {};
    }
};

// Pointer focus is unique. Forgetting it also drops unprocessed motion.
template <typename Target>
struct PointerRoute {
    Target* target{};
    Point position{};
    bool pending{};

    void enter(Target* next, Point point) { target = next; position = point; pending = false; }
    void leave() { target = nullptr; pending = false; }

    void move(Point next)
    {
        if (target) {
            position = next;
            pending = true;
        }
    }

    template <typename Visit>
    void flush(Visit visit)
    {
        if (pending) {
            pending = false;
            visit(*target, position);
        }
    }
};

} // namespace ascii_engine
