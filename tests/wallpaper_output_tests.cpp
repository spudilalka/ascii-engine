#include "wallpaper_outputs.hpp"

#include <cstdlib>
#include <iostream>

using namespace ascii_engine;

namespace {
bool rejects(std::span<const std::string> requested, std::span<const std::string> available)
{
    try {
        const WallpaperSelection selection(requested, available);
        return false;
    } catch (const std::runtime_error&) {
        return true;
    }
}

bool verifySelection()
{
    const std::string names[]{"DP-1", "HDMI-A-1"};
    const std::string all[]{"all"}, duplicates[]{"DP-1", "DP-1"}, repeatedAll[]{"all", "all"},
                      conflict[]{"all", "DP-1"}, missing[]{"DP-2"};
    const WallpaperSelection explicitSelection(names, names);
    const WallpaperSelection automatic({}, std::span(names).first(1));
    const WallpaperSelection hotplug(all, {});
    return explicitSelection.includes("DP-1") && explicitSelection.includes("HDMI-A-1") &&
           !explicitSelection.includes("DP-2") && automatic.includes("DP-1") &&
           !automatic.includes("HDMI-A-1") && hotplug.all() && hotplug.includes("DP-2") &&
           rejects({}, names) && rejects(duplicates, names) && rejects(repeatedAll, names) &&
           rejects(conflict, names) && rejects(missing, names);
}

bool verifyLifecycle()
{
    WallpaperOutputState first, second;
    if (first.canCreateLayer())
        return false;
    first.ready = second.ready = true;
    if (!first.canCreateLayer() || !second.canCreateLayer())
        return false;
    first.removed = true;
    if (first.canCreateLayer() || !second.canCreateLayer())
        return false;
    first = {};
    first.ready = true;
    second.closed = true;
    return first.canCreateLayer() && !second.canCreateLayer();
}

bool verifyDeadlines()
{
    using namespace std::chrono_literals;
    const WallpaperTime now(100ms);
    const auto delayed = wallpaperDeadline(true, true, now - 10ms);
    const auto ready = wallpaperDeadline(true, false, now);
    const auto paused = wallpaperDeadline(false, false, now);
    const auto future = wallpaperDeadline(true, false, now + 30ms);
    return delayed == WallpaperTime::max() && paused == WallpaperTime::max() &&
           std::min({delayed, ready, paused, future}) == now && std::min(delayed, future) == now + 30ms;
}
} // namespace

int main()
{
    if (!verifySelection() || !verifyLifecycle() || !verifyDeadlines()) {
        std::cerr << "Wallpaper output selection, lifecycle or scheduling failed\n";
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
