#include "control/hyprland_pointer.hpp"
#include "control/protocol.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <stdexcept>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace ascii_engine {
namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

bool waitSocket(int fd, short events, Clock::time_point deadline)
{
    while (Clock::now() < deadline) {
        const auto timeout = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
        pollfd socket{fd, events, 0};
        const auto result = poll(&socket, 1, static_cast<int>(std::max(0ms, timeout).count()));
        if (result > 0)
            return socket.revents & (events | POLLHUP);
        if (result == 0 || errno != EINTR)
            return false;
    }
    return false;
}

bool same(std::optional<Point> a, std::optional<Point> b)
{
    return a.has_value() == b.has_value() && (!a || (a->x == b->x && a->y == b->y));
}

} // namespace

std::filesystem::path hyprlandSocket()
{
    const auto* root = std::getenv("XDG_RUNTIME_DIR");
    const auto* signature = std::getenv("HYPRLAND_INSTANCE_SIGNATURE");
    if (!root || !signature || !*signature || !std::filesystem::path(root).is_absolute())
        return {};
    const std::string_view name{signature};
    if (name.find('/') != std::string_view::npos || name == "." || name == "..")
        return {};
    return std::filesystem::path(root) / "hypr" / name / ".socket.sock";
}

std::optional<Point> parseHyprlandCursor(std::string_view response)
{
    if (response.empty() || response.size() > 512)
        return {};
    Json::Value state;
    try {
        state = ipc::parse(response);
    } catch (const std::exception&) {
        return {};
    }
    if (!state.isObject() || !state["x"].isNumeric() || !state["y"].isNumeric())
        return {};
    const double x = state["x"].asDouble(), y = state["y"].asDouble();
    constexpr double maxCoordinate = 16'777'216;
    if (!std::isfinite(x) || !std::isfinite(y) || std::abs(x) > maxCoordinate || std::abs(y) > maxCoordinate)
        return {};
    return Point{static_cast<float>(x), static_cast<float>(y)};
}

std::optional<Point> queryHyprlandCursor(const std::filesystem::path& socket)
{
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    const auto& path = socket.native();
    if (path.empty() || path.size() >= sizeof(address.sun_path))
        return {};
    std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
    struct Socket {
        int fd;
        ~Socket() { if (fd >= 0) close(fd); }
    } peer{::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0)};
    if (peer.fd < 0)
        return {};
    const auto deadline = Clock::now() + 100ms;
    if (connect(peer.fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) < 0) {
        if (errno != EINPROGRESS || !waitSocket(peer.fd, POLLOUT, deadline))
            return {};
        int error{};
        socklen_t size = sizeof(error);
        if (getsockopt(peer.fd, SOL_SOCKET, SO_ERROR, &error, &size) < 0 || error)
            return {};
    }
    constexpr std::string_view command{"j/cursorpos"};
    size_t sent{};
    while (sent < command.size() && Clock::now() < deadline) {
        const auto len = send(peer.fd, command.data() + sent, command.size() - sent, MSG_NOSIGNAL);
        if (len > 0)
            sent += len;
        else if (len == 0 || (errno != EINTR && (errno != EAGAIN || !waitSocket(peer.fd, POLLOUT, deadline))))
            return {};
    }
    if (sent != command.size())
        return {};
    std::array<char, 513> response{};
    size_t used{};
    while (used < response.size() && waitSocket(peer.fd, POLLIN, deadline)) {
        const auto len = recv(peer.fd, response.data() + used, response.size() - used, 0);
        if (len == 0)
            return parseHyprlandCursor({response.data(), used});
        if (len > 0)
            used += len;
        else if (errno != EINTR && errno != EAGAIN)
            break;
    }
    return {};
}

HyprlandPointer::HyprlandPointer(std::filesystem::path socket)
    : socket_(std::move(socket)), wake_(eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC))
{
    if (wake_ < 0)
        throw std::runtime_error("Cannot create Hyprland pointer event descriptor");
    try {
        worker_ = std::jthread([this](std::stop_token stop) { pollCursor(stop); });
    } catch (...) {
        close(wake_);
        throw;
    }
}

HyprlandPointer::~HyprlandPointer()
{
    worker_.request_stop();
    worker_.join();
    close(wake_);
}

void HyprlandPointer::setEnabled(bool enabled)
{
    std::lock_guard lock(mutex_);
    if (enabled_ == enabled)
        return;
    enabled_ = enabled;
    ++revision_;
    sample_.reset();
    changed_.notify_one();
}

std::optional<std::optional<Point>> HyprlandPointer::take()
{
    std::lock_guard lock(mutex_);
    uint64_t counter;
    while (read(wake_, &counter, sizeof(counter)) < 0 && errno == EINTR) {}
    auto sample = sample_;
    sample_.reset();
    return sample;
}

void HyprlandPointer::pollCursor(std::stop_token stop)
{
    std::unique_lock lock(mutex_);
    auto next = Clock::time_point::min();
    unsigned revision{};
    std::optional<Point> previous;
    bool havePrevious{};
    while (!stop.stop_requested() && changed_.wait(lock, stop, [this] { return enabled_; })) {
        if (revision != revision_) {
            revision = revision_;
            havePrevious = false;
        }
        if (Clock::now() < next) {
            changed_.wait_until(lock, stop, next, [&] { return revision != revision_; });
            continue;
        }
        const auto start = Clock::now();
        lock.unlock();
        const auto point = queryHyprlandCursor(socket_);
        lock.lock();
        next = start + (point ? 34ms : 1000ms);
        if (stop.stop_requested())
            return;
        if (revision != revision_ || (havePrevious && same(previous, point)))
            continue;
        previous = point;
        havePrevious = true;
        const bool pending = sample_.has_value();
        sample_.emplace(point);
        if (!pending) {
            const uint64_t value = 1;
            while (write(wake_, &value, sizeof(value)) < 0 && errno == EINTR) {}
        }
    }
}

} // namespace ascii_engine
