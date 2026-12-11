#include "control/socket.hpp"

#include <array>
#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>
#include <semaphore>
#include <stdexcept>

#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

using namespace ascii_engine::ipc;
using namespace std::chrono_literals;
namespace fs = std::filesystem;
namespace {
void check(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}
struct Fixture {
    std::string path = (fs::current_path() / "ipc-XXXXXX").string();
    Fixture() { check(mkdtemp(path.data()), "Create fixture"); }
    ~Fixture()
    {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
};
struct Client {
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    std::string input;
    explicit Client(const fs::path& path)
    {
        sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        check(path.native().size() < sizeof(addr.sun_path), "Test socket path too long");
        std::strcpy(addr.sun_path, path.c_str());
        timeval timeout{2, 0};
        check(fd >= 0 && setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0 &&
                  connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0,
              "Connect test client");
    }
    ~Client() { close(fd); }
    void sendLine(std::string_view data)
    {
        while (!data.empty()) {
            auto n = send(fd, data.data(), data.size(), MSG_NOSIGNAL);
            check(n > 0, "Write test client");
            data.remove_prefix(static_cast<size_t>(n));
        }
    }
    Json::Value readLine()
    {
        auto pos = input.find('\n');
        while (pos == std::string::npos) {
            char data[512];
            auto n = recv(fd, data, sizeof(data), 0);
            check(n > 0, "Read test reply");
            input.append(data, static_cast<size_t>(n));
            pos = input.find('\n');
        }
        auto value = parse(std::string_view(input).substr(0, pos));
        input.erase(0, pos + 1);
        return value;
    }
};
Json::Value request(std::string id, int version = 1)
{
    return object({{"id", std::move(id)}, {"version", version}, {"command", "ping"}, {"args", object({})}});
}
void rejected(const fs::path& path)
{
    try {
        Server duplicate(path, [] { return true; });
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error("Unexpected second server");
}
} // namespace

int main()
{
    try {
        Fixture dir;
        const fs::path path = fs::path(dir.path) / "dev.sock";
        check(parse(encode(request("one"))) == request("one"), "JSON round trip");
        std::counting_semaphore<32> arrived(0);
        auto dispatch = [&](Server& server) {
            check(arrived.try_acquire_for(2s), "Missing command wake");
            server.dispatchOne([](const Json::Value& r) { return success(r["id"], "pong"); });
        };
        {
            Server server(path, [&] {
                arrived.release();
                return true;
            });
            struct stat file{};
            check(lstat(path.c_str(), &file) == 0 && S_ISSOCK(file.st_mode) &&
                      (file.st_mode & 0777) == 0600 && file.st_uid == geteuid(),
                  "Socket mode and ownership");
            rejected(path);
            {
                Client client(path);
                const auto first = encode(request("first"));
                client.sendLine(std::string_view(first).substr(0, 7));
                check(!arrived.try_acquire_for(20ms), "Unframed request executed");
                client.sendLine(first.substr(7) + encode(request("second")));
                dispatch(server);
                check(client.readLine()["id"] == "first", "First message");
                dispatch(server);
                check(client.readLine()["id"] == "second", "Coalesced message");
                client.sendLine(encode(request("old", 2)) + "{bad}\n{}\n{\"id\":\"\xc0\xaf\"}\n");
                check(client.readLine()["error"]["code"] == "version", "Version error");
                check(client.readLine()["error"]["code"] == "invalid_request", "JSON error");
                check(client.readLine()["error"]["code"] == "invalid_request", "Envelope error");
                check(client.readLine()["error"]["message"] == "Invalid UTF-8", "UTF-8 error");
                client.sendLine(std::string(maxRequest + 1, 'x') + "\n");
                check(client.readLine()["error"]["code"] == "too_large", "Oversize error");
            }
            {
                Client left(path);
                left.sendLine(encode(request("gone")));
                check(arrived.try_acquire_for(2s), "Disconnected command never arrived");
            }
            server.dispatchOne([](const Json::Value& r) { return success(r["id"], true); });
            std::array<std::unique_ptr<Client>, 5> clients;
            for (size_t i = 0; i < clients.size(); ++i) {
                clients[i] = std::make_unique<Client>(path);
                clients[i]->sendLine(encode(request("queue")));
                if (i < 4)
                    check(arrived.try_acquire_for(2s), "Missing queue wake");
            }
            check(clients.back()->readLine()["error"]["code"] == "busy", "Bounded command queue");
            for (int i = 0; i < 4; ++i)
                server.dispatchOne([](const Json::Value& r) { return success(r["id"], true); });
            for (int i = 0; i < 4; ++i)
                check(clients[i]->readLine()["ok"].asBool(), "Queued response");
        }
        check(!fs::exists(path), "Socket cleanup");
        {
            int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
            sockaddr_un addr{};
            addr.sun_family = AF_UNIX;
            std::strcpy(addr.sun_path, path.c_str());
            check(bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0, "Bind stale endpoint");
            close(fd);
            Server server(path, [] { return false; });
            check(exchange(path, request("no-wake"))["error"]["code"] == "unavailable",
                  "Failed event wake");
        }
        std::ofstream(path) << "keep";
        rejected(path);
        check(fs::is_regular_file(path), "Existing unrelated file removed");
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
