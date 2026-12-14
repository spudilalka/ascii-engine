#pragma once

#include <algorithm>
#include <chrono>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace ascii_engine {

class WallpaperSelection {
public:
    WallpaperSelection(std::span<const std::string> requested, std::span<const std::string> available)
    {
        if (requested.empty()) {
            if (available.size() != 1)
                throw std::runtime_error("Specify --output NAME or --output all. Use --list-outputs to see names");
            names_.push_back(available.front());
            return;
        }
        for (const auto& name : requested) {
            if (name == "all") {
                if (requested.size() != 1)
                    throw std::runtime_error("--output all cannot be repeated or combined with output names");
                all_ = true;
            } else {
                if (std::ranges::find(names_, name) != names_.end())
                    throw std::runtime_error("Duplicate Wayland output: " + name);
                if (std::ranges::find(available, name) == available.end())
                    throw std::runtime_error("Wayland output unavailable: " + name + ". Use --list-outputs");
                names_.push_back(name);
            }
        }
    }

    bool includes(std::string_view name) const
    {
        return all_ || std::ranges::find(names_, name) != names_.end();
    }

    bool all() const { return all_; }
    const std::vector<std::string>& names() const { return names_; }

private:
    std::vector<std::string> names_;
    bool all_{};
};

struct WallpaperOutputState {
    bool ready{}, removed{}, closed{};
    bool canCreateLayer() const { return ready && !removed && !closed; }
};

using WallpaperTime = std::chrono::steady_clock::time_point;

inline WallpaperTime wallpaperDeadline(bool wantsFrame, bool pendingCallback, WallpaperTime nextFrame)
{
    return wantsFrame && !pendingCallback ? nextFrame : WallpaperTime::max();
}

} // namespace ascii_engine
