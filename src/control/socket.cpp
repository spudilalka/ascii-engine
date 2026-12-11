#include "control/socket.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>

#include <fcntl.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace ascii_engine::ipc {
namespace {
using Path = std::filesystem::path;
using Clock = std::chrono::steady_clock;
constexpr size_t maxClients = 8, maxPending = 4;
[[noreturn]] void sysError(const char* message)
{
    throw std::system_error(errno, std::generic_category(), message);
}
class Fd {
public:
    Fd() = default;
    explicit Fd(int fd) : value_(fd) {}
    ~Fd()
    {
        if (value_ >= 0)
            close(value_);
    }
    Fd(Fd&& other) noexcept : value_(std::exchange(other.value_, -1)) {}
    Fd& operator=(Fd&& other) noexcept
    {
        std::swap(value_, other.value_);
        return *this;
    }
    int get() const { return value_; }

private:
    int value_ = -1;
};
sockaddr_un address(const Path& path)
{
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    const auto& name = path.native();
    if (!path.is_absolute() || name.size() >= sizeof(addr.sun_path) || name.find('\0') != std::string::npos)
        throw std::runtime_error("Invalid or too long Unix socket path");
    std::memcpy(addr.sun_path, name.c_str(), name.size() + 1);
    return addr;
}
Fd newSocket()
{
    Fd fd(socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0));
    if (fd.get() < 0)
        sysError("socket");
    return fd;
}
bool ownedDirectory(const Path& path)
{
    struct stat info{};
    return lstat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode) && info.st_uid == geteuid() &&
           (info.st_mode & 0777) == 0700 && std::filesystem::canonical(path) == path;
}
bool identify(const Path& path, struct stat& info)
{
    if (lstat(path.c_str(), &info) == 0)
        return true;
    if (errno == ENOENT)
        return false;
    sysError("lstat");
}
bool sameFile(const Path& path, const struct stat& expected)
{
    struct stat current{};
    return lstat(path.c_str(), &current) == 0 && current.st_dev == expected.st_dev &&
           current.st_ino == expected.st_ino && S_ISSOCK(current.st_mode) && current.st_uid == geteuid();
}
void signal(int fd)
{
    const uint64_t one = 1;
    while (write(fd, &one, sizeof(one)) < 0 && errno == EINTR) {
    }
}
void waitFor(int fd, short events, Clock::time_point deadline)
{
    using namespace std::chrono;
    do {
        const auto ms = ceil<milliseconds>(deadline - Clock::now()).count();
        if (ms <= 0)
            break;
        pollfd p{fd, events, 0};
        const int result = poll(&p, 1, static_cast<int>(ms));
        if (result > 0)
            return;
        if (result < 0 && errno != EINTR)
            sysError("poll");
    } while (Clock::now() < deadline);
    throw std::runtime_error("IPC timed out");
}
} // namespace

Path endpoint(std::string_view instance, bool createDirectory)
{
    if (instance.empty() || instance.size() > 32 ||
        instance.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") !=
            std::string_view::npos)
        throw std::runtime_error("Invalid IPC instance name");
    const auto* env = std::getenv("XDG_RUNTIME_DIR");
    if (!env || !Path(env).is_absolute() || !ownedDirectory(Path(env)))
        throw std::runtime_error("XDG_RUNTIME_DIR must be a private, owned absolute directory");
    Path directory = Path(env) / "ascii-engine";
    if (createDirectory && mkdir(directory.c_str(), 0700) < 0 && errno != EEXIST)
        sysError("mkdir IPC directory");
    if (!ownedDirectory(directory))
        throw std::runtime_error("IPC directory unavailable or not private");
    auto path = directory / (std::string(instance) + ".sock");
    address(path);
    return path;
}

struct Server::State {
    struct Ticket {
        Json::Value request;
        std::string response;
    };
    struct Client {
        Fd fd;
        std::shared_ptr<Ticket> ticket;
        std::string input, output;
        size_t written{};
        bool closeAfterWrite{};
    };

    Path path;
    Fd lock, listener, notification;
    struct stat socketFile{};
    bool bound{};
    std::function<bool()> wake;
    std::atomic<bool> stopping{};
    std::mutex mutex;
    std::deque<std::shared_ptr<Ticket>> pending;
    std::thread worker;
    std::array<Client, maxClients> clients;

    ~State()
    {
        stopping = true;
        if (worker.joinable()) {
            signal(notification.get());
            worker.join();
        }
        if (bound && sameFile(path, socketFile))
            unlink(path.c_str());
    }

    void open(const Path& file)
    {
        if (!ownedDirectory(file.parent_path()))
            throw std::runtime_error("IPC socket requires a private directory");
        path = file;
        auto addr = address(path);
        auto lockPath = path;
        lockPath += ".lock";
        lock = Fd(::open(lockPath.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600));
        if (lock.get() < 0)
            sysError("open instance lock");
        struct stat info{};
        if (fstat(lock.get(), &info) < 0)
            sysError("fstat lock");
        if (!S_ISREG(info.st_mode) || info.st_uid != geteuid() || (info.st_mode & 0777) != 0600 ||
            info.st_nlink != 1)
            throw std::runtime_error("Unsafe IPC instance lock");
        if (flock(lock.get(), LOCK_EX | LOCK_NB) < 0)
            sysError("Lock IPC instance");
        if (identify(path, info)) {
            if (!S_ISSOCK(info.st_mode) || info.st_uid != geteuid())
                throw std::runtime_error("Refusing to replace existing IPC path");
            auto probe = newSocket();
            if (connect(probe.get(), reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0 ||
                errno != ECONNREFUSED || !sameFile(path, info))
                throw std::runtime_error("IPC endpoint is active or ambiguous");
            if (unlink(path.c_str()) < 0)
                sysError("Remove stale IPC socket");
        }
        listener = newSocket();
        if (bind(listener.get(), reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0)
            sysError("bind IPC socket");
        bound = identify(path, socketFile);
        if (!bound || chmod(path.c_str(), 0600) < 0 || listen(listener.get(), maxClients) < 0)
            sysError("Initialize IPC listener");
        notification = Fd(eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK));
        if (notification.get() < 0)
            sysError("eventfd");
    }

    void submit(Client& client)
    {
        if (client.ticket || !client.output.empty())
            return;
        const auto end = client.input.find('\n');
        if ((end == std::string::npos && client.input.size() > maxRequest) ||
            (end != std::string::npos && end > maxRequest)) {
            client.closeAfterWrite = true;
            client.output = encode(failure({}, "too_large", "Request exceeds 8192 bytes"));
            return;
        }
        if (end == std::string::npos)
            return;
        auto line = client.input.substr(0, end);
        client.input.erase(0, end + 1);
        Json::Value id;
        try {
            auto request = parse(line);
            if (!validRequest(request))
                throw std::runtime_error("Invalid request envelope");
            id = request["id"];
            if (request["version"].asInt() != static_cast<int>(version)) {
                client.output = encode(failure(id, "version", "Only protocol version 1 is supported"));
                return;
            }
            auto ticket = std::make_shared<Ticket>(Ticket{std::move(request), {}});
            std::lock_guard guard(mutex);
            if (pending.size() >= maxPending) {
                client.output = encode(failure(id, "busy", "Command queue is full"));
            } else {
                pending.push_back(ticket);
                if (wake())
                    client.ticket = std::move(ticket);
                else {
                    pending.pop_back();
                    client.output = encode(failure(id, "unavailable", "Render event queue is unavailable"));
                }
            }
        } catch (const std::exception& e) {
            client.output = encode(failure(id, "invalid_request", e.what()));
        }
    }

    void acceptClients()
    {
        for (auto& client : clients) {
            if (client.fd.get() >= 0)
                continue;
            Fd fd(accept4(listener.get(), nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK));
            if (fd.get() < 0)
                return;
            ucred peer{};
            socklen_t length = sizeof(peer);
            if (getsockopt(fd.get(), SOL_SOCKET, SO_PEERCRED, &peer, &length) == 0 && peer.uid == geteuid())
                client.fd = std::move(fd);
        }
    }

    void service(Client& client, short events)
    {
        const int fd = client.fd.get();
        if (events & (POLLERR | POLLHUP | POLLNVAL)) {
            client = Client{};
            return;
        }
        if (events & POLLIN) {
            std::array<char, 4096> data;
            const auto n = recv(fd, data.data(), data.size(), 0);
            if (n > 0)
                client.input.append(data.data(), static_cast<size_t>(n));
            else if (n == 0 || (errno != EAGAIN && errno != EINTR)) {
                client = Client{};
                return;
            }
        }
        if (client.ticket) {
            std::lock_guard guard(mutex);
            if (!client.ticket->response.empty()) {
                client.output = std::move(client.ticket->response);
                client.ticket.reset();
            }
        }
        if (events & POLLOUT) {
            const auto n = send(fd, client.output.data() + client.written,
                                client.output.size() - client.written, MSG_NOSIGNAL);
            if (n < 0 && errno != EAGAIN && errno != EINTR) {
                client = Client{};
                return;
            }
            if (n > 0)
                client.written += static_cast<size_t>(n);
            if (client.written == client.output.size()) {
                if (client.closeAfterWrite) {
                    client = Client{};
                    return;
                }
                client.output.clear();
                client.written = 0;
            }
        }
        submit(client);
    }

    void loop()
    {
        while (!stopping) {
            std::array<pollfd, maxClients + 2> pollset{};
            const bool room =
                std::ranges::any_of(clients, [](const auto& client) { return client.fd.get() < 0; });
            pollset[0] = {room ? listener.get() : -1, POLLIN, 0};
            pollset[1] = {notification.get(), POLLIN, 0};
            for (size_t i = 0; i < clients.size(); ++i) {
                const auto& client = clients[i];
                const short events = client.ticket ? 0 : client.output.empty() ? POLLIN : POLLOUT;
                pollset[2 + i] = {client.fd.get(), events, 0};
            }
            const int ready = poll(pollset.data(), pollset.size(), -1);
            if (ready < 0) {
                if (errno == EINTR)
                    continue;
                break;
            }
            if (stopping)
                break;
            if (pollset[1].revents & POLLIN) {
                uint64_t counter;
                [[maybe_unused]] auto n = read(notification.get(), &counter, sizeof(counter));
            }
            for (size_t i = 0; i < clients.size(); ++i)
                if (clients[i].fd.get() >= 0)
                    service(clients[i], pollset[2 + i].revents);
            if (pollset[0].revents & POLLIN)
                acceptClients();
        }
    }
};

Server::Server(const Path& path, std::function<bool()> wake) : state_(std::make_unique<State>())
{
    state_->wake = std::move(wake);
    state_->open(path);
    state_->worker = std::thread([state = state_.get()] { state->loop(); });
}
Server::~Server() = default;

void Server::dispatchOne(const std::function<Json::Value(const Json::Value&)>& handler)
{
    std::shared_ptr<State::Ticket> ticket;
    {
        std::lock_guard guard(state_->mutex);
        if (state_->pending.empty())
            return;
        ticket = std::move(state_->pending.front());
        state_->pending.pop_front();
    }
    std::string response;
    const auto& id = ticket->request["id"];
    try {
        response = encode(handler(ticket->request));
        if (response.size() > maxResponse)
            response = encode(failure(id, "too_large", "Response exceeds 256 KiB"));
    } catch (const std::exception& e) {
        response = encode(failure(id, "internal", e.what()));
    }
    {
        std::lock_guard guard(state_->mutex);
        ticket->response = std::move(response);
    }
    signal(state_->notification.get());
}

Json::Value exchange(const Path& path, const Json::Value& request)
{
    auto addr = address(path);
    auto fd = newSocket();
    auto deadline = Clock::now() + std::chrono::seconds(5);
    if (connect(fd.get(), reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
        if (errno != EINPROGRESS)
            sysError("Connect IPC");
        waitFor(fd.get(), POLLOUT, deadline);
        int error{};
        socklen_t length = sizeof(error);
        if (getsockopt(fd.get(), SOL_SOCKET, SO_ERROR, &error, &length) < 0)
            sysError("getsockopt");
        if (error)
            throw std::system_error(error, std::generic_category(), "Connect IPC");
    }
    ucred peer{};
    socklen_t length = sizeof(peer);
    if (getsockopt(fd.get(), SOL_SOCKET, SO_PEERCRED, &peer, &length) < 0 || peer.uid != geteuid())
        throw std::runtime_error("Unexpected IPC server credentials");
    auto message = encode(request);
    if (message.size() > maxRequest + 1)
        throw std::runtime_error("Request too large");
    for (size_t sent = 0; sent < message.size();) {
        waitFor(fd.get(), POLLOUT, deadline);
        const auto n = send(fd.get(), message.data() + sent, message.size() - sent, MSG_NOSIGNAL);
        if (n > 0)
            sent += static_cast<size_t>(n);
        else if (n == 0 || (errno != EAGAIN && errno != EINTR))
            sysError("Write request");
    }
    std::string input;
    for (;;) {
        waitFor(fd.get(), POLLIN, deadline);
        std::array<char, 4096> buffer;
        const auto n = recv(fd.get(), buffer.data(), buffer.size(), 0);
        if (n == 0)
            throw std::runtime_error("IPC connection closed before response");
        if (n < 0) {
            if (errno == EAGAIN || errno == EINTR)
                continue;
            sysError("Read response");
        }
        input.append(buffer.data(), static_cast<size_t>(n));
        if (input.size() > maxResponse)
            throw std::runtime_error("Response too large");
        if (auto newline = input.find('\n'); newline != std::string::npos)
            return parse(std::string_view(input).substr(0, newline));
    }
}
} // namespace ascii_engine::ipc
