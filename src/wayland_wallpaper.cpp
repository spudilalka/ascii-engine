#include "wayland_wallpaper.hpp"
#include "render/graphics_context.hpp"
#include "scene_player.hpp"
#include "wallpaper_geometry.hpp"
#include "wlr-layer-shell-client.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <wayland-client.h>
#include <wayland-egl.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <climits>
#include <csignal>
#include <iostream>
#include <map>
#include <memory>
#include <poll.h>
#include <pthread.h>
#include <stdexcept>
#include <string>
#include <system_error>

#include <sys/eventfd.h>
#include <sys/signalfd.h>
#include <unistd.h>

namespace ascii_engine {
namespace {
using namespace std::chrono;
using Clock = ScenePlayer::Clock;

[[noreturn]] void systemError(const char* message)
{
    throw std::system_error(errno, std::generic_category(), message);
}
[[noreturn]] void eglError(const char* message)
{
    throw std::runtime_error(std::string(message) + " (EGL error " + std::to_string(eglGetError()) + ")");
}
void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

struct Fd {
    int value;
    explicit Fd(int fd) : value(fd)
    {
        if (fd < 0)
            systemError("Creating event descriptor");
    }
    ~Fd() { close(value); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
};

class SignalMask {
public:
    SignalMask()
    {
        sigemptyset(&set);
        sigaddset(&set, SIGINT);
        sigaddset(&set, SIGTERM);
        if (const int error = pthread_sigmask(SIG_BLOCK, &set, &previous_))
            throw std::system_error(error, std::generic_category(), "Blocking termination signals");
    }
    ~SignalMask() { pthread_sigmask(SIG_SETMASK, &previous_, nullptr); }
    sigset_t set{};
private:
    sigset_t previous_{};
};

class Wayland {
public:
    explicit Wayland(int signalFd)
        : display(wl_display_connect(nullptr), wl_display_disconnect), signalFd_(signalFd)
    {
        require(bool(display), "Cannot connect to the Wayland compositor");
        registry = wl_display_get_registry(display.get());
        require(registry, "Cannot obtain Wayland registry");
        static constexpr wl_registry_listener events{global, removed};
        wl_registry_add_listener(registry, &events, this);
    }

    ~Wayland()
    {
        if (frame) wl_callback_destroy(frame);
        if (layer) zwlr_layer_surface_v1_destroy(layer);
        if (surface) wl_surface_destroy(surface);
        if (shell) {
            if (zwlr_layer_shell_v1_get_version(shell) >= ZWLR_LAYER_SHELL_V1_DESTROY_SINCE_VERSION)
                zwlr_layer_shell_v1_destroy(shell);
            else
                wl_proxy_destroy(reinterpret_cast<wl_proxy*>(shell));
        }
        for (auto& [id, output] : outputs)
            wl_output_release(output.object);
        if (compositor) wl_compositor_destroy(compositor);
        if (registry) wl_registry_destroy(registry);
        // Send destroy requests before disconnecting when the connection is still open.
        wl_display_flush(display.get());
    }

    struct Output {
        wl_output* object{};
        std::string name;
        int scale{1};
        int pendingScale{1};
        bool removed{};
    };

    bool discover()
    {
        // The first sync gets registry globals. A second gets the output information
        // requested by binds performed during the first dispatch.
        return roundTrip() && roundTrip();
    }

    Output* select(std::string_view name)
    {
        Output* candidate{};
        for (auto& [id, output] : outputs) {
            if (output.removed || output.name.empty() || (!name.empty() && output.name != name))
                continue;
            if (candidate)
                throw std::runtime_error("Multiple matching outputs. Specify one with --output NAME");
            candidate = &output;
        }
        if (!candidate)
            throw std::runtime_error("Wayland output unavailable. Use --list-outputs to see connector names");
        return candidate;
    }

    void createLayer(Output& output)
    {
        require(compositor && shell, "Wayland compositor lacks wl_compositor or zwlr_layer_shell_v1");
        selected = &output;
        surface = wl_compositor_create_surface(compositor);
        require(surface, "Cannot create wallpaper surface");
        layer = zwlr_layer_shell_v1_get_layer_surface(shell, surface, output.object,
                                                     ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND, "ascii-engine");
        require(layer, "Cannot create background layer");
        static constexpr zwlr_layer_surface_v1_listener events{configure, closed};
        zwlr_layer_surface_v1_add_listener(layer, &events, this);
        zwlr_layer_surface_v1_set_anchor(layer, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                                        ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
                                        ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                                        ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
        zwlr_layer_surface_v1_set_size(layer, 0, 0);
        zwlr_layer_surface_v1_set_exclusive_zone(layer, -1);
        zwlr_layer_surface_v1_set_keyboard_interactivity(layer, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
        auto* input = wl_compositor_create_region(compositor);
        require(input, "Cannot create wallpaper input region");
        wl_surface_set_input_region(surface, input);
        wl_region_destroy(input);
        wl_surface_commit(surface);
        const auto deadline = Clock::now() + seconds{5};
        while (!configured && !stopped) {
            if (Clock::now() >= deadline) throw std::runtime_error("Timed out waiting for initial layer configure");
            wait(deadline);
        }
    }

    void setGeometry(int scale)
    {
        wl_surface_set_buffer_scale(surface, scale);
        auto* opaque = wl_compositor_create_region(compositor);
        require(opaque, "Cannot create wallpaper opaque region");
        wl_region_add(opaque, 0, 0, static_cast<int32_t>(width), static_cast<int32_t>(height));
        wl_surface_set_opaque_region(surface, opaque);
        wl_region_destroy(opaque);
    }

    void requestFrame()
    {
        frame = wl_surface_frame(surface);
        require(frame, "Cannot request Wayland frame callback");
        static constexpr wl_callback_listener events{frameDone};
        wl_callback_add_listener(frame, &events, this);
    }

    // Returns true when an IPC eventfd token is ready. The caller consumes one token
    // and applies one command before rechecking the frame deadline.
    bool wait(Clock::time_point deadline = Clock::time_point::max(), int ipcFd = -1)
    {
        auto* wl = display.get();
        if (wl_display_prepare_read(wl) != 0) {
            dispatchPending();
            return false; // A queued configure or callback can change the next deadline.
        }
        const int flushed = wl_display_flush(wl);
        if (flushed < 0 && errno != EAGAIN) {
            wl_display_cancel_read(wl);
            systemError("Flushing Wayland display");
        }
        pollfd descriptors[]{{wl_display_get_fd(wl), static_cast<short>(POLLIN | (flushed < 0 ? POLLOUT : 0)), 0},
                             {signalFd_, POLLIN, 0}, {ipcFd, POLLIN, 0}};
        const int timeout = deadline == Clock::time_point::max()
                                ? -1
                                : static_cast<int>(std::clamp<int64_t>(
                                      ceil<milliseconds>(deadline - Clock::now()).count(), 0, INT_MAX));
        const int ready = poll(descriptors, std::size(descriptors), timeout);
        const int pollError = errno;
        if (ready > 0 && (descriptors[0].revents & POLLIN)) {
            if (wl_display_read_events(wl) < 0)
                systemError("Reading Wayland display");
        } else
            wl_display_cancel_read(wl);
        if (ready < 0 && pollError != EINTR)
            throw std::system_error(pollError, std::generic_category(), "Polling wallpaper events");
        if (descriptors[1].revents & POLLIN) {
            // Consume any pending termination signals before the old mask is restored.
            signalfd_siginfo signal;
            while (read(signalFd_, &signal, sizeof(signal)) == sizeof(signal)) {}
            stopped = true;
            return false;
        }
        if (descriptors[0].revents & (POLLERR | POLLHUP | POLLNVAL))
            throw std::runtime_error("Wayland compositor disconnected");
        dispatchPending();
        return !stopped && (descriptors[2].revents & POLLIN);
    }

    std::unique_ptr<wl_display, decltype(&wl_display_disconnect)> display;
    std::map<uint32_t, Output> outputs;
    Output* selected{};
    wl_surface* surface{};
    wl_callback* frame{};
    bool configured{}, stopped{}, resized{true};
    uint32_t width{}, height{};

private:
    void dispatchPending()
    {
        if (wl_display_dispatch_pending(display.get()) < 0)
            systemError("Dispatching Wayland events");
    }

    bool roundTrip()
    {
        bool done{};
        auto* callback = wl_display_sync(display.get());
        require(callback, "Cannot synchronize Wayland registry");
        auto cleanup = std::unique_ptr<wl_callback, decltype(&wl_callback_destroy)>(callback, wl_callback_destroy);
        static constexpr wl_callback_listener events{
            [](void* data, wl_callback*, uint32_t) { *static_cast<bool*>(data) = true; }
        };
        wl_callback_add_listener(callback, &events, &done);
        const auto deadline = Clock::now() + seconds{5};
        while (!done && !stopped) {
            if (Clock::now() >= deadline) throw std::runtime_error("Timed out enumerating Wayland globals");
            wait(deadline);
        }
        return !stopped;
    }

    static void global(void* data, wl_registry* registry, uint32_t id, const char* interface, uint32_t version)
    {
        auto& self = *static_cast<Wayland*>(data);
        const std::string_view name = interface;
        if (name == wl_compositor_interface.name && version >= 3 && !self.compositor)
            self.compositor = static_cast<wl_compositor*>(wl_registry_bind(registry, id, &wl_compositor_interface,
                                                                         std::min(version, 4u)));
        else if (name == zwlr_layer_shell_v1_interface.name && !self.shell) {
            const auto supported = static_cast<uint32_t>(zwlr_layer_shell_v1_interface.version);
            self.shell = static_cast<zwlr_layer_shell_v1*>(wl_registry_bind(registry, id, &zwlr_layer_shell_v1_interface,
                                                                          std::min(version, supported)));
        } else if (name == wl_output_interface.name && version >= 4) {
            auto& output = self.outputs[id];
            output.object = static_cast<wl_output*>(wl_registry_bind(registry, id, &wl_output_interface, 4));
            static constexpr wl_output_listener events{
                [](void*, wl_output*, int32_t, int32_t, int32_t, int32_t, int32_t, const char*, const char*, int32_t) {},
                [](void*, wl_output*, uint32_t, int32_t, int32_t, int32_t) {},
                [](void* data, wl_output*) { auto& o = *static_cast<Output*>(data); o.scale = o.pendingScale; },
                [](void* data, wl_output*, int32_t scale) { static_cast<Output*>(data)->pendingScale = std::max(1, scale); },
                [](void* data, wl_output*, const char* name) { static_cast<Output*>(data)->name = name; },
                [](void*, wl_output*, const char*) {}
            };
            wl_output_add_listener(output.object, &events, &output);
        }
    }

    static void removed(void* data, wl_registry*, uint32_t id)
    {
        auto& self = *static_cast<Wayland*>(data);
        if (const auto it = self.outputs.find(id); it != self.outputs.end()) {
            it->second.removed = true;
            if (&it->second == self.selected) {
                std::cerr << "Wallpaper output was removed\n";
                self.stopped = true;
            }
        }
    }

    static void configure(void* data, zwlr_layer_surface_v1* layer, uint32_t serial, uint32_t w, uint32_t h)
    {
        auto& self = *static_cast<Wayland*>(data);
        zwlr_layer_surface_v1_ack_configure(layer, serial);
        self.configured = true;
        self.width = w;
        self.height = h;
        self.resized = true;
    }

    static void closed(void* data, zwlr_layer_surface_v1*)
    {
        static_cast<Wayland*>(data)->stopped = true;
    }

    static void frameDone(void* data, wl_callback* callback, uint32_t)
    {
        wl_callback_destroy(callback);
        static_cast<Wayland*>(data)->frame = nullptr;
    }

    wl_registry* registry{};
    wl_compositor* compositor{};
    zwlr_layer_shell_v1* shell{};
    zwlr_layer_surface_v1* layer{};
    int signalFd_;
};

class EglWindow {
public:
    ~EglWindow()
    {
        if (initialized_) {
            eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            if (surface_ != EGL_NO_SURFACE) eglDestroySurface(display_, surface_);
            if (context_ != EGL_NO_CONTEXT) eglDestroyContext(display_, context_);
            eglTerminate(display_);
            eglReleaseThread();
        }
        if (window_) wl_egl_window_destroy(window_);
    }

    void open(Wayland& wl, int width, int height)
    {
        display_ = eglGetPlatformDisplay(EGL_PLATFORM_WAYLAND_KHR, wl.display.get(), nullptr);
        if (display_ == EGL_NO_DISPLAY || !eglInitialize(display_, nullptr, nullptr))
            eglError("Opening Wayland EGL display");
        initialized_ = true;
        if (!eglBindAPI(EGL_OPENGL_ES_API)) eglError("Selecting GLES");
        constexpr EGLint attrs[]{EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
                                 EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 0,
                                 EGL_DEPTH_SIZE, 0, EGL_STENCIL_SIZE, 0, EGL_SAMPLES, 0, EGL_NONE};
        EGLConfig config{};
        EGLint count{};
        if (!eglChooseConfig(display_, attrs, &config, 1, &count) || !count)
            eglError("Choosing EGL window configuration");
        constexpr EGLint contextAttrs[]{EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
        context_ = eglCreateContext(display_, config, EGL_NO_CONTEXT, contextAttrs);
        if (context_ == EGL_NO_CONTEXT) eglError("Creating EGL context");
        window_ = wl_egl_window_create(wl.surface, width, height);
        require(window_, "Cannot create Wayland EGL window");
        surface_ = eglCreatePlatformWindowSurface(display_, config, window_, nullptr);
        if (surface_ == EGL_NO_SURFACE || !eglMakeCurrent(display_, surface_, surface_, context_))
            eglError("Creating EGL window surface");
        require(reportContext(), "Wallpaper requires a hardware GLES context");
        std::cout << "Native EGL: " << eglQueryString(display_, EGL_VENDOR) << '\n';
        if (!eglSwapInterval(display_, 0))
            std::cerr << "EGL swap interval 0 unavailable. Driver throttling remains active\n";
    }

    void resize(int width, int height) { wl_egl_window_resize(window_, width, height, 0, 0); }
    void swap()
    {
        if (!eglSwapBuffers(display_, surface_))
            eglError("Submitting wallpaper frame");
    }

private:
    EGLDisplay display_{EGL_NO_DISPLAY};
    EGLContext context_{EGL_NO_CONTEXT};
    EGLSurface surface_{EGL_NO_SURFACE};
    wl_egl_window* window_{};
    bool initialized_{};
};

bool notify(int fd)
{
    const uint64_t value = 1;
    ssize_t result;
    do { result = write(fd, &value, sizeof(value)); } while (result < 0 && errno == EINTR);
    return result == sizeof(value);
}

void updateSize(Wayland& wl, int& scale, int& width, int& height)
{
    scale = wl.selected->scale;
    const auto buffer = wallpaperBufferSize(wl.width, wl.height, scale);
    require(buffer.has_value(), "Compositor supplied invalid wallpaper dimensions");
    width = buffer->width;
    height = buffer->height;
}

} // namespace

int listWaylandOutputs()
{
    SignalMask mask;
    const Fd signalFd(signalfd(-1, &mask.set, SFD_NONBLOCK | SFD_CLOEXEC));
    Wayland wl(signalFd.value);
    if (!wl.discover()) return 0;
    std::map<std::string, int> named;
    for (const auto& [id, output] : wl.outputs)
        if (!output.removed && !output.name.empty())
            named.emplace(output.name, output.scale);
    for (const auto& [name, scale] : named)
        std::cout << name << " (scale " << scale << ")\n";
    if (named.empty()) throw std::runtime_error("No named outputs. wl_output version 4 is required");
    return 0;
}

int runWallpaper(const PreviewOptions& options, std::string_view output)
{
    SignalMask mask;
    const Fd signalFd(signalfd(-1, &mask.set, SFD_NONBLOCK | SFD_CLOEXEC));
    Wayland wl(signalFd.value);
    if (!wl.discover()) return 0;
    auto* selected = wl.select(output);
    wl.createLayer(*selected);
    if (wl.stopped) return 0;

    int scale{}, width{}, height{};
    updateSize(wl, scale, width, height);
    EglWindow egl;
    egl.open(wl, width, height);
    auto atlas = generateGlyphAtlas(options.fontPath, options.fontPixels);
    ScenePlayer player(atlas, options);
    player.runtime.backend = "wayland-wallpaper";
    player.runtime.output = selected->name;
    player.runtime.pointerAvailable = false;
    Fd commands(eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK | EFD_SEMAPHORE));
    auto server = openSceneServer(options, [&commands] { return notify(commands.value); });

    while (!wl.stopped) {
        if (wl.resized || scale != selected->scale) {
            updateSize(wl, scale, width, height);
            wl.setGeometry(scale);
            egl.resize(width, height);
            player.resize(width, height, true);
            player.runtime.logicalWidth = static_cast<int>(wl.width);
            player.runtime.logicalHeight = static_cast<int>(wl.height);
            player.runtime.bufferScale = scale;
            wl.resized = false;
            std::cout << "Wallpaper " << selected->name << ": " << wl.width << 'x' << wl.height
                      << " logical, " << width << 'x' << height << " framebuffer, scale " << scale << std::endl;
        }
        player.sync();
        const auto now = Clock::now();
        if (player.wantsFrame() && !wl.frame && now >= player.deadline()) {
            player.draw(now);
            wl.requestFrame();
            egl.swap();
            player.presented();
        }
        const auto deadline = player.wantsFrame() && !wl.frame ? player.deadline() : Clock::time_point::max();
        if (wl.wait(deadline, server ? commands.value : -1)) {
            uint64_t token{};
            if (read(commands.value, &token, sizeof(token)) == sizeof(token))
                player.dispatch(*server);
        }
    }
    return 0;
}

} // namespace ascii_engine
