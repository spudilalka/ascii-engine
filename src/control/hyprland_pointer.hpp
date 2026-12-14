#pragma once

#include "scene/interaction.hpp"

#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <thread>

namespace ascii_engine {

std::filesystem::path hyprlandSocket();
std::optional<Point> parseHyprlandCursor(std::string_view response);
std::optional<Point> queryHyprlandCursor(const std::filesystem::path& socket);

class HyprlandPointer {
public:
    explicit HyprlandPointer(std::filesystem::path socket);
    ~HyprlandPointer();
    void setEnabled(bool enabled);
    int fd() const { return wake_; }
    // The outer optional signals a new sample. An empty inner value means no position.
    std::optional<std::optional<Point>> take();

private:
    void pollCursor(std::stop_token stop);
    std::filesystem::path socket_;
    int wake_{};
    std::mutex mutex_;
    std::condition_variable_any changed_;
    bool enabled_{};
    unsigned revision_{};
    std::optional<std::optional<Point>> sample_;
    std::jthread worker_;
};

} // namespace ascii_engine
