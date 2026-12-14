#include "control/socket.hpp"

#include <iostream>

namespace ascii_engine::ipc {
int runClient(int argc, char** argv)
{
    try {
        int pos = 2;
        std::string_view instance = "default";
        if (pos < argc && std::string_view(argv[pos]) == "--instance") {
            if (++pos >= argc)
                throw std::runtime_error("Missing instance name");
            instance = argv[pos++];
        }
        if (pos >= argc)
            throw std::runtime_error("Missing runtime command");
        const std::string_view command = argv[pos++];
        const int count = argc - pos;
        Json::Value args(Json::objectValue);
        const auto typed = [](std::string_view text) {
            // Wrap scalars because the strict parser expects a JSON object or array.
            auto values = parse("[" + std::string(text) + "]");
            if (values.size() != 1)
                throw std::runtime_error("Expected one JSON value");
            return Json::Value(values[0]);
        };
        if (command == "set-scene" && count == 1)
            args["id"] = argv[pos];
        else if ((command == "set-fps" || command == "set-speed" || command == "set-font-size") && count == 1)
            args["value"] = typed(argv[pos]);
        else if ((command == "set-foreground" || command == "set-background" || command == "set-font" ||
                  command == "set-wallpaper-input") &&
                 count == 1)
            args["value"] = argv[pos];
        else if (command == "set-parameter" && count == 2) {
            args["id"] = argv[pos];
            args["value"] = typed(argv[pos + 1]);
        } else if (command == "set-interaction" && count == 2) {
            args["name"] = argv[pos];
            const std::string_view value = argv[pos + 1];
            if (args["name"].asString() == "preset")
                args["value"] = argv[pos + 1];
            else if (value == "on" || value == "off")
                args["value"] = value == "on";
            else
                args["value"] = typed(value);
        } else if (count || command.starts_with("set-")) {
            throw std::runtime_error("Invalid command arguments; see docs/ipc-protocol.md");
        }
        auto request = object(
            {{"version", version}, {"id", "cli"}, {"command", std::string(command)}, {"args", args}});
        auto response = exchange(endpoint(instance), request);
        if (!response.isObject() || response["id"] != "cli" || !response["version"].isInt() ||
            response["version"].asInt() != static_cast<int>(version) || !response["ok"].isBool())
            throw std::runtime_error("Invalid IPC response envelope");
        std::cout << encode(response);
        return response["ok"].asBool() ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << "IPC: " << error.what() << '\n';
        return 1;
    }
}
} // namespace ascii_engine::ipc
