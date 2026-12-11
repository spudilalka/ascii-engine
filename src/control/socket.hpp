#pragma once
#include "control/protocol.hpp"

#include <filesystem>
#include <functional>
#include <memory>

namespace ascii_engine::ipc {
std::filesystem::path endpoint(std::string_view instance, bool createDirectory = false);

class Server {
public:
    Server(const std::filesystem::path& path, std::function<bool()> wake);
    ~Server();
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;
    void dispatchOne(const std::function<Json::Value(const Json::Value&)>& handler);

private:
    struct State;
    std::unique_ptr<State> state_;
};

Json::Value exchange(const std::filesystem::path& path, const Json::Value& request);
} // namespace ascii_engine::ipc
