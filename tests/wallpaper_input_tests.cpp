#include "control/hyprland_pointer.hpp"
#include "wallpaper_input.hpp"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

using namespace ascii_engine;

namespace {
void require(bool success, const char* what)
{
    if (!success)
        throw std::runtime_error(what);
}

void verifyModesAndRoutes()
{
    require(parseWallpaperInput("none") == WallpaperInput::None &&
                parseWallpaperInput("surface") == WallpaperInput::Surface &&
                parseWallpaperInput("hyprland") == WallpaperInput::Hyprland &&
                !parseWallpaperInput("unknown"),
            "Wallpaper input mode selection");

    const PointerArea left{-1920, -40, 1920, 1080}, right{0, -40, 1280, 720};
    const auto local = left.local({-1820, 20});
    const Geometry scaled{1920, 1080, 3840, 2160, 3820, 2140};
    const auto cell = local ? scaled.map(*local) : std::nullopt;
    require(cell && cell->x == 190 && cell->y == 110 && !scaled.map({0, 0}) &&
                !left.local({0, 0}) && right.local({0, 0}),
            "Negative origins, monitor boundary, integer scaling and grid margins");

    PointerRoute<int> route;
    int a{}, b{};
    auto deliver = [](int& target, Point point) { target += static_cast<int>(point.x); };
    route.enter(&a, {});
    route.move({3, 0});
    route.move({8, 0});
    route.flush(deliver);
    route.flush(deliver);
    route.move({9, 0});
    route.leave(); // Removing the target drops its pending motion.
    route.enter(&b, {});
    route.flush(deliver);
    route.move({2, 0});
    route.flush(deliver);
    require(a == 8 && b == 2, "Coalescing, target removal and cross-output routing");
}

void verifyButtons()
{
    InteractionConfig config;
    config.preset = Preset::Water;
    config.enabled[Release] = true;
    Interaction left(config), right(config);
    left.pointer(Point{20, 30}, 0, false, true);
    require(left.button(Button::Left, true, .01) && left.button(Button::Right, true, .02) &&
                !left.button(Button::Left, true, .03),
            "Independent holds and duplicate press");
    const auto both = left.frame(.1);
    require(both.count == 2 && both.waves[3] > 0 && both.waves[7] < 0 && right.frame(.1).count == 0,
            "A click must only affect its focused output");
    left.pointer({}, .11, false, true);
    require(!left.button(Button::Left, false, .12), "Release outside the originating surface");
    left.pointer(Point{23, 30}, .2, true, true);
    require(left.frame(.5).count == 2 && !left.button(Button::Right, false, .51) &&
                left.button(Button::Left, true, .52) && left.button(Button::Left, false, .53),
            "Out-of-bounds implicit grab release cancels the correct hold");
    require(!left.button(Button::Middle, true, .54) && !left.button(Button::Middle, false, .55),
            "Middle button honors the existing disabled wave binding");
    left.button(Button::Left, true, .56);
    const int before = left.frame(.57).count;
    left.cancelInput(); // Used by leave, pause and mode transitions.
    left.pointer(Point{27, 30}, .9, false);
    require(left.frame(1).count == before, "Canceled held button reappeared after resume or mode change");
}

void verifyHyprland()
{
    require(!parseHyprlandCursor("") && !parseHyprlandCursor("{\"x\":1}") &&
                !parseHyprlandCursor("{\"x\":1,\"x\":2,\"y\":4}") &&
                !parseHyprlandCursor("{\"x\":\"2\",\"y\":4}") &&
                !parseHyprlandCursor("{\"x\":1,\"y\":2}garbage") &&
                !parseHyprlandCursor(std::string(513, ' ')) &&
                !parseHyprlandCursor(std::string(50, '[') + "0" + std::string(50, ']')),
            "Reject malformed Hyprland responses");
    const auto position = parseHyprlandCursor("{\"x\":-1605,\"y\":42.5}\n");
    require(position && position->x == -1605 && position->y == 42.5f, "Parse negative fractional positions");
    require(!queryHyprlandCursor("missing-hyprland-socket"), "Missing compositor socket");
    require(!queryHyprlandCursor(std::string(140, 'x')), "Oversized compositor socket path");

    std::string directory = (std::filesystem::current_path() / "pointer-test-XXXXXX").string();
    require(mkdtemp(directory.data()), "Create compositor socket fixture");
    struct Cleanup {
        std::string& directory;
        ~Cleanup()
        {
            std::error_code error;
            std::filesystem::remove_all(directory, error);
        }
    } cleanup{directory};
    const auto path = directory + "/s";
    const int server = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    require(server >= 0, "Create compositor listener");
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    require(path.size() < sizeof(address.sun_path), "Fixture socket path length");
    std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
    require(bind(server, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0 &&
                listen(server, 2) == 0,
            "Bind compositor listener");
    std::jthread fixture([server] {
        for (int i = 0; i < 3; ++i) {
            pollfd incoming{server, POLLIN, 0};
            if (poll(&incoming, 1, 1000) <= 0)
                break;
            const int client = accept(server, nullptr, nullptr);
            if (client >= 0) {
                std::array<char, 11> request{};
                const auto bytes = recv(client, request.data(), request.size(), MSG_WAITALL);
                if (bytes == 11 && std::string_view(request.data(), 11) == "j/cursorpos") {
                    if (i == 2) {
                        std::this_thread::sleep_for(std::chrono::milliseconds{150});
                    } else {
                        const std::string_view reply = i == 0 ? "{\"x\":25,\"y\":-6}" : "not JSON";
                        send(client, reply.data(), reply.size(), MSG_NOSIGNAL);
                    }
                }
                close(client);
            }
        }
        close(server);
    });
    const auto valid = queryHyprlandCursor(path);
    const auto malformed = queryHyprlandCursor(path);
    const auto timeout = queryHyprlandCursor(path);
    require(valid && valid->x == 25 && valid->y == -6, "Valid query through a Unix socket");
    require(!malformed && !timeout, "Malformed reply or timeout through a Unix socket");
}

} // namespace

int main()
{
    try {
        verifyModesAndRoutes();
        verifyButtons();
        verifyHyprland();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
