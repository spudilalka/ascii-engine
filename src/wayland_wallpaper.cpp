#include "wayland_wallpaper.hpp"
#include "control/hyprland_pointer.hpp"
#include "render/graphics_context.hpp"
#include "scene_player.hpp"
#include "wallpaper_geometry.hpp"
#include "wallpaper_outputs.hpp"
#include "wlr-layer-shell-client.h"
#include "xdg-output-client.h"
#ifdef ASCII_WAYLAND_CURSOR_SHAPE
#include "cursor-shape-client.h"
#endif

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
#include <linux/input-event-codes.h>
#include <map>
#include <memory>
#include <poll.h>
#include <pthread.h>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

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
        for (auto& [id, seat] : seats)
            releaseSeat(seat.object);
        if (shell) {
            if (zwlr_layer_shell_v1_get_version(shell) >= ZWLR_LAYER_SHELL_V1_DESTROY_SINCE_VERSION)
                zwlr_layer_shell_v1_destroy(shell);
            else
                wl_proxy_destroy(reinterpret_cast<wl_proxy*>(shell));
        }
        for (auto& [id, output] : outputs)
            releaseOutput(output);
        if (outputManager) zxdg_output_manager_v1_destroy(outputManager);
#ifdef ASCII_WAYLAND_CURSOR_SHAPE
        if (cursorShape) wp_cursor_shape_manager_v1_destroy(cursorShape);
#endif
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
        WallpaperOutputState state;
        zxdg_output_v1* logical{};
        PointerArea area{}, pendingArea{};
    };

    struct Seat {
        wl_seat* object{};
        bool pointer{}, removed{};
    };

    wl_seat* pointerSeat() const
    {
        for (const auto& [id, seat] : seats)
            if (seat.pointer && !seat.removed)
                return seat.object;
        return nullptr;
    }

    static void releaseSeat(wl_seat* seat)
    {
        if (wl_seat_get_version(seat) >= WL_SEAT_RELEASE_SINCE_VERSION)
            wl_seat_release(seat);
        else
            wl_seat_destroy(seat);
    }

    static void releaseOutput(Output& output)
    {
        if (output.logical)
            zxdg_output_v1_destroy(output.logical);
        wl_output_release(output.object);
    }

    bool discover()
    {
        // The first sync gets registry globals. A second gets the output information
        // requested by binds performed during the first dispatch.
        return roundTrip() && roundTrip();
    }

    std::vector<std::string> names() const
    {
        std::vector<std::string> names;
        for (const auto& [id, output] : outputs)
            if (output.state.ready && !output.state.removed && !output.name.empty())
                names.push_back(output.name);
        return names;
    }

    void requireLayerShell() const
    {
        require(compositor && shell, "Wayland compositor lacks wl_compositor or zwlr_layer_shell_v1");
    }

    // Returns true when an IPC eventfd token is ready. The caller consumes one token
    // and applies one command before rechecking the frame deadline.
    bool wait(Clock::time_point deadline = Clock::time_point::max(), int ipcFd = -1, int pointerFd = -1)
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
                             {signalFd_, POLLIN, 0}, {ipcFd, POLLIN, 0}, {pointerFd, POLLIN, 0}};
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
        pointerReady = descriptors[3].revents & POLLIN;
        return !stopped && (descriptors[2].revents & POLLIN);
    }

    std::unique_ptr<wl_display, decltype(&wl_display_disconnect)> display;
    std::map<uint32_t, Output> outputs;
    std::map<uint32_t, Seat> seats;
    zxdg_output_manager_v1* outputManager{};
#ifdef ASCII_WAYLAND_CURSOR_SHAPE
    wp_cursor_shape_manager_v1* cursorShape{};
#endif
    bool stopped{}, pointerReady{};
    wl_compositor* compositor{};
    zwlr_layer_shell_v1* shell{};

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

    void watchLayout(Output& output)
    {
        output.logical = zxdg_output_manager_v1_get_xdg_output(outputManager, output.object);
        static constexpr zxdg_output_v1_listener events{
            [](void* data, zxdg_output_v1*, int32_t x, int32_t y) {
                auto& o = *static_cast<Output*>(data);
                o.pendingArea.x = x;
                o.pendingArea.y = y;
            },
            [](void* data, zxdg_output_v1*, int32_t width, int32_t height) {
                auto& o = *static_cast<Output*>(data);
                o.pendingArea.width = width;
                o.pendingArea.height = height;
            },
            [](void* data, zxdg_output_v1*) { auto& o = *static_cast<Output*>(data); o.area = o.pendingArea; },
            [](void*, zxdg_output_v1*, const char*) {},
            [](void*, zxdg_output_v1*, const char*) {}
        };
        zxdg_output_v1_add_listener(output.logical, &events, &output);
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
        } else if (name == wl_seat_interface.name) {
            auto& seat = self.seats[id];
            seat.object = static_cast<wl_seat*>(wl_registry_bind(registry, id, &wl_seat_interface,
                                                                 std::min(version, 5u)));
            static constexpr wl_seat_listener events{
                [](void* data, wl_seat*, uint32_t caps) {
                    static_cast<Seat*>(data)->pointer = caps & WL_SEAT_CAPABILITY_POINTER;
                },
                [](void*, wl_seat*, const char*) {}
            };
            wl_seat_add_listener(seat.object, &events, &seat);
        } else if (name == zxdg_output_manager_v1_interface.name && !self.outputManager) {
            // Version 2 retains the independent done event for logical geometry.
            self.outputManager = static_cast<zxdg_output_manager_v1*>(wl_registry_bind(
                registry, id, &zxdg_output_manager_v1_interface, std::min(version, 2u)));
            for (auto& [outputId, output] : self.outputs)
                self.watchLayout(output);
#ifdef ASCII_WAYLAND_CURSOR_SHAPE
        } else if (name == wp_cursor_shape_manager_v1_interface.name && !self.cursorShape) {
            self.cursorShape = static_cast<wp_cursor_shape_manager_v1*>(
                wl_registry_bind(registry, id, &wp_cursor_shape_manager_v1_interface, 1));
#endif
        } else if (name == wl_output_interface.name && version >= 4) {
            auto& output = self.outputs[id];
            output.object = static_cast<wl_output*>(wl_registry_bind(registry, id, &wl_output_interface, 4));
            static constexpr wl_output_listener events{
                [](void*, wl_output*, int32_t, int32_t, int32_t, int32_t, int32_t, const char*, const char*, int32_t) {},
                [](void*, wl_output*, uint32_t, int32_t, int32_t, int32_t) {},
                [](void* data, wl_output*) {
                    auto& output = *static_cast<Output*>(data);
                    output.scale = output.pendingScale;
                    output.state.ready = true;
                },
                [](void* data, wl_output*, int32_t scale) { static_cast<Output*>(data)->pendingScale = std::max(1, scale); },
                [](void* data, wl_output*, const char* name) { static_cast<Output*>(data)->name = name; },
                [](void*, wl_output*, const char*) {}
            };
            wl_output_add_listener(output.object, &events, &output);
            if (self.outputManager)
                self.watchLayout(output);
        }
    }

    static void removed(void* data, wl_registry*, uint32_t id)
    {
        auto& self = *static_cast<Wayland*>(data);
        if (const auto it = self.outputs.find(id); it != self.outputs.end())
            it->second.state.removed = true;
        if (const auto it = self.seats.find(id); it != self.seats.end())
            it->second.removed = true;
    }

    wl_registry* registry{};
    int signalFd_;
};

class EglContext {
public:
    ~EglContext()
    {
        if (!initialized_)
            return;
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (context_ != EGL_NO_CONTEXT)
            eglDestroyContext(display, context_);
        eglTerminate(display);
        eglReleaseThread();
    }

    void open(wl_display* wayland)
    {
        display = eglGetPlatformDisplay(EGL_PLATFORM_WAYLAND_KHR, wayland, nullptr);
        if (display == EGL_NO_DISPLAY || !eglInitialize(display, nullptr, nullptr))
            eglError("Opening Wayland EGL display");
        initialized_ = true;
        if (!eglBindAPI(EGL_OPENGL_ES_API))
            eglError("Selecting GLES");
        constexpr EGLint attrs[]{EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
                                 EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 0,
                                 EGL_DEPTH_SIZE, 0, EGL_STENCIL_SIZE, 0, EGL_SAMPLES, 0, EGL_NONE};
        EGLint count{};
        if (!eglChooseConfig(display, attrs, &config, 1, &count) || !count)
            eglError("Choosing EGL window configuration");
        constexpr EGLint contextAttrs[]{EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
        context_ = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttrs);
        if (context_ == EGL_NO_CONTEXT)
            eglError("Creating EGL context");
        // Keep the renderer and IPC command path usable with zero attached outputs.
        if (!eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context_))
            eglError("Making wallpaper GLES context current without a surface");
        require(reportContext(), "Wallpaper requires a hardware GLES context");
        std::cout << "Native EGL: " << eglQueryString(display, EGL_VENDOR) << '\n';
    }

    void bind(EGLSurface surface)
    {
        if (surface == current_)
            return;
        if (!eglMakeCurrent(display, surface, surface, context_))
            eglError("Switching wallpaper EGL surface");
        current_ = surface;
    }

    void destroy(EGLSurface surface) noexcept
    {
        if (surface == EGL_NO_SURFACE)
            return;
        if (current_ == surface) {
            if (!eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context_))
                std::cerr << "Could not detach closing wallpaper EGL surface\n";
            current_ = EGL_NO_SURFACE;
        }
        eglDestroySurface(display, surface);
    }

    EGLDisplay display{EGL_NO_DISPLAY};
    EGLConfig config{};

private:
    EGLContext context_{EGL_NO_CONTEXT};
    EGLSurface current_{EGL_NO_SURFACE};
    bool initialized_{};
};

class Wallpaper {
public:
    Wallpaper(Wayland& wl, Wayland::Output& output, EglContext& egl, RuntimeControl& runtime)
        : wl_(wl), output_(output), egl_(egl), runtime_(runtime), player_(runtime, target_)
    {
    }

    ~Wallpaper()
    {
        egl_.destroy(eglSurface_);
        if (window_) wl_egl_window_destroy(window_);
        if (frame_) wl_callback_destroy(frame_);
        if (layer_) zwlr_layer_surface_v1_destroy(layer_);
        if (surface_) wl_surface_destroy(surface_);
    }

    void open(bool input)
    {
        surface_ = wl_compositor_create_surface(wl_.compositor);
        require(surface_, "Cannot create wallpaper surface");
        wl_surface_set_user_data(surface_, this);
        layer_ = zwlr_layer_shell_v1_get_layer_surface(wl_.shell, surface_, output_.object,
                                                       ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND, "ascii-engine");
        require(layer_, "Cannot create background layer");
        static constexpr zwlr_layer_surface_v1_listener events{configure, closed};
        zwlr_layer_surface_v1_add_listener(layer_, &events, this);
        zwlr_layer_surface_v1_set_anchor(layer_, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP |
                                         ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
                                         ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                                         ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
        zwlr_layer_surface_v1_set_size(layer_, 0, 0);
        zwlr_layer_surface_v1_set_exclusive_zone(layer_, -1);
        zwlr_layer_surface_v1_set_keyboard_interactivity(layer_, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
        applyInputRegion(input);
        wl_surface_commit(surface_);
    }

    void setInputRegion(bool enabled)
    {
        if (inputEnabled_ == enabled)
            return;
        applyInputRegion(enabled);
        if (presented_)
            wl_surface_commit(surface_);
    }

    std::optional<Point> local(Point global) const { return output_.area.local(global); }
    bool acceptsPointer() const
    {
        return !output_.state.removed && !output_.state.closed && player_.acceptsPointer();
    }

    void pointer(Point local, bool motion, bool keepButtons = false)
    {
        if (acceptsPointer())
            player_.pointer(geometry().map(local), motion, keepButtons);
    }

    void button(Point local, Button button, bool down)
    {
        if (acceptsPointer())
            player_.button(geometry().map(local), button, down, true);
    }

    void leave(bool discardPending = false) { player_.leavePointer(discardPending); }

    void sync()
    {
        if (resized_ || scale_ != output_.scale) {
            resize();
            resized_ = false;
        }
        player_.sync();
    }

    Clock::time_point deadline() const
    {
        return wallpaperDeadline(player_.wantsFrame(), frame_ != nullptr, player_.deadline());
    }

    void render(Clock::time_point now)
    {
        egl_.bind(eglSurface_);
        player_.draw(now);
        frame_ = wl_surface_frame(surface_);
        require(frame_, "Cannot request Wayland frame callback");
        static constexpr wl_callback_listener events{frameDone};
        wl_callback_add_listener(frame_, &events, this);
        if (!eglSwapBuffers(egl_.display, eglSurface_))
            eglError("Submitting wallpaper frame");
        player_.presented();
        presented_ = true;
    }

    RuntimeOutput state()
    {
        return {output_.name, logicalWidth_, logicalHeight_, width_, height_, output_.scale, player_.grid(),
                true, drawable_, &target_};
    }

private:
    Geometry geometry() const
    {
        const auto grid = player_.grid();
        return {logicalWidth_, logicalHeight_, width_, height_,
                grid.columns * runtime_.cellWidth, grid.rows * runtime_.cellHeight};
    }

    void applyInputRegion(bool enabled)
    {
        inputEnabled_ = enabled;
        if (enabled) {
            wl_surface_set_input_region(surface_, nullptr);
        } else {
            auto* empty = wl_compositor_create_region(wl_.compositor);
            require(empty, "Cannot create wallpaper input region");
            wl_surface_set_input_region(surface_, empty);
            wl_region_destroy(empty);
        }
    }

    void resize()
    {
        scale_ = output_.scale;
        const auto size = wallpaperBufferSize(pendingWidth_, pendingHeight_, scale_);
        if (!size) {
            logicalWidth_ = logicalHeight_ = width_ = height_ = 0;
            drawable_ = false;
            player_.resize(0, 0, false);
            if (frame_) {
                wl_callback_destroy(frame_);
                frame_ = nullptr;
            }
            return;
        }
        const int logicalWidth = static_cast<int>(pendingWidth_);
        const int logicalHeight = static_cast<int>(pendingHeight_);
        if (drawable_ && width_ == size->width && height_ == size->height &&
            logicalWidth_ == logicalWidth && logicalHeight_ == logicalHeight)
            return;

        logicalWidth_ = logicalWidth;
        logicalHeight_ = logicalHeight;
        width_ = size->width;
        height_ = size->height;
        wl_surface_set_buffer_scale(surface_, scale_);
        auto* opaque = wl_compositor_create_region(wl_.compositor);
        require(opaque, "Cannot create wallpaper opaque region");
        wl_region_add(opaque, 0, 0, logicalWidth_, logicalHeight_);
        wl_surface_set_opaque_region(surface_, opaque);
        wl_region_destroy(opaque);

        if (window_) {
            wl_egl_window_resize(window_, width_, height_, 0, 0);
        } else {
            window_ = wl_egl_window_create(surface_, width_, height_);
            require(window_, "Cannot create Wayland EGL window");
            eglSurface_ = eglCreatePlatformWindowSurface(egl_.display, egl_.config, window_, nullptr);
            if (eglSurface_ == EGL_NO_SURFACE)
                eglError("Creating wallpaper EGL surface");
            egl_.bind(eglSurface_);
            if (!eglSwapInterval(egl_.display, 0))
                std::cerr << "EGL swap interval 0 unavailable for " << output_.name << '\n';
        }
        drawable_ = true;
        player_.resize(width_, height_, true);
        std::cout << "Wallpaper " << output_.name << ": " << logicalWidth_ << 'x' << logicalHeight_
                  << " logical, " << width_ << 'x' << height_ << " framebuffer, scale " << scale_ << std::endl;
    }

    static void configure(void* data, zwlr_layer_surface_v1* layer, uint32_t serial, uint32_t width, uint32_t height)
    {
        auto& self = *static_cast<Wallpaper*>(data);
        zwlr_layer_surface_v1_ack_configure(layer, serial);
        self.pendingWidth_ = width;
        self.pendingHeight_ = height;
        self.resized_ = true;
    }

    static void closed(void* data, zwlr_layer_surface_v1*)
    {
        static_cast<Wallpaper*>(data)->output_.state.closed = true;
    }

    static void frameDone(void* data, wl_callback* callback, uint32_t)
    {
        wl_callback_destroy(callback);
        static_cast<Wallpaper*>(data)->frame_ = nullptr;
    }

    Wayland& wl_;
    Wayland::Output& output_;
    EglContext& egl_;
    RuntimeControl& runtime_;
    FlowScene::Target target_;
    ScenePlayer player_;
    wl_surface* surface_{};
    zwlr_layer_surface_v1* layer_{};
    wl_callback* frame_{};
    wl_egl_window* window_{};
    EGLSurface eglSurface_{EGL_NO_SURFACE};
    uint32_t pendingWidth_{}, pendingHeight_{};
    int logicalWidth_{}, logicalHeight_{}, width_{}, height_{}, scale_{};
    bool resized_{}, drawable_{}, inputEnabled_{}, presented_{};
};

class SurfacePointer {
public:
    explicit SurfacePointer(Wayland& wayland) : wayland_(wayland) {}
    ~SurfacePointer() { setSeat(nullptr); }

    void setSeat(wl_seat* seat)
    {
        if (seat_ == seat)
            return;
        clear(true);
#ifdef ASCII_WAYLAND_CURSOR_SHAPE
        if (cursor_) {
            wp_cursor_shape_device_v1_destroy(cursor_);
            cursor_ = nullptr;
        }
#endif
        if (pointer_) {
            if (wl_pointer_get_version(pointer_) >= WL_POINTER_RELEASE_SINCE_VERSION)
                wl_pointer_release(pointer_);
            else
                wl_pointer_destroy(pointer_);
        }
        seat_ = seat;
        pointer_ = seat ? wl_seat_get_pointer(seat) : nullptr;
        if (!pointer_)
            return;
        static constexpr auto events = [] {
            wl_pointer_listener listener{};
            listener.enter = enter;
            listener.leave = leave;
            listener.motion = motion;
            listener.button = button;
            listener.axis = [](void*, wl_pointer*, uint32_t, uint32_t, wl_fixed_t) {};
            listener.frame = [](void*, wl_pointer*) {};
            listener.axis_source = [](void*, wl_pointer*, uint32_t) {};
            listener.axis_stop = [](void*, wl_pointer*, uint32_t, uint32_t) {};
            listener.axis_discrete = [](void*, wl_pointer*, uint32_t, int32_t) {};
            return listener;
        }();
        wl_pointer_add_listener(pointer_, &events, this);
#ifdef ASCII_WAYLAND_CURSOR_SHAPE
        if (wayland_.cursorShape)
            cursor_ = wp_cursor_shape_manager_v1_get_pointer(wayland_.cursorShape, pointer_);
#endif
    }

    void flush()
    {
        route_.flush([](Wallpaper& target, Point p) { target.pointer(p, true, true); });
    }

    void detach(Wallpaper* target)
    {
        if (target == route_.target)
            clear(true);
    }

    void clear(bool discardPending = false)
    {
        if (route_.target)
            route_.target->leave(discardPending);
        route_.leave();
    }

private:
    static Point point(wl_fixed_t x, wl_fixed_t y)
    {
        return {static_cast<float>(wl_fixed_to_double(x)), static_cast<float>(wl_fixed_to_double(y))};
    }

    static void enter(void* data, wl_pointer*, [[maybe_unused]] uint32_t serial, wl_surface* surface, wl_fixed_t x, wl_fixed_t y)
    {
        auto& self = *static_cast<SurfacePointer*>(data);
        self.clear();
        auto* wallpaper = static_cast<Wallpaper*>(wl_surface_get_user_data(surface));
        self.route_.enter(wallpaper, point(x, y));
        if (wallpaper) {
#ifdef ASCII_WAYLAND_CURSOR_SHAPE
            if (self.cursor_)
                wp_cursor_shape_device_v1_set_shape(self.cursor_, serial, WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT);
#endif
            wallpaper->pointer(self.route_.position, false);
        }
    }

    static void leave(void* data, wl_pointer*, uint32_t, wl_surface*)
    {
        auto& self = *static_cast<SurfacePointer*>(data);
        self.flush();
        self.clear();
    }

    static void motion(void* data, wl_pointer*, uint32_t, wl_fixed_t x, wl_fixed_t y)
    {
        static_cast<SurfacePointer*>(data)->route_.move(point(x, y));
    }

    static void button(void* data, wl_pointer*, uint32_t, uint32_t, uint32_t code, uint32_t state)
    {
        auto& self = *static_cast<SurfacePointer*>(data);
        if (!self.route_.target)
            return;
        Button button;
        switch (code) {
        case BTN_LEFT: button = Button::Left; break;
        case BTN_RIGHT: button = Button::Right; break;
        case BTN_MIDDLE: button = Button::Middle; break;
        default: return;
        }
        self.flush();
        self.route_.target->button(self.route_.position, button, state == WL_POINTER_BUTTON_STATE_PRESSED);
    }

    [[maybe_unused]] Wayland& wayland_;
#ifdef ASCII_WAYLAND_CURSOR_SHAPE
    wp_cursor_shape_device_v1* cursor_{};
#endif
    wl_seat* seat_{};
    wl_pointer* pointer_{};
    PointerRoute<Wallpaper> route_;
};

bool notify(int fd)
{
    const uint64_t value = 1;
    ssize_t result;
    do { result = write(fd, &value, sizeof(value)); } while (result < 0 && errno == EINTR);
    return result == sizeof(value);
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
        if (output.state.ready && !output.state.removed && !output.name.empty())
            named.emplace(output.name, output.scale);
    for (const auto& [name, scale] : named)
        std::cout << name << " (scale " << scale << ")\n";
    if (named.empty()) throw std::runtime_error("No named outputs. wl_output version 4 is required");
    return 0;
}

int runWallpaper(const PreviewOptions& options, std::span<const std::string> requested, WallpaperInput input)
{
    SignalMask mask;
    const Fd signalFd(signalfd(-1, &mask.set, SFD_NONBLOCK | SFD_CLOEXEC));
    Wayland wl(signalFd.value);
    if (!wl.discover())
        return 0;
    const WallpaperSelection selection(requested, wl.names());
    wl.requireLayerShell();
    const auto cursorSocket = hyprlandSocket();
    const bool globalSupported = wl.outputManager && !cursorSocket.empty();
    if (input == WallpaperInput::Hyprland && !globalSupported)
        throw std::runtime_error("Hyprland input requires a Hyprland session and xdg-output logical geometry");

    EglContext egl;
    egl.open(wl.display.get());
    FlowScene scene;
    RuntimeControl runtime(scene, *options.scene, options.sceneColors);
    runtime.backend = "wayland-wallpaper";
    runtime.pointerAvailable = false;
    auto atlas = generateGlyphAtlas(options.fontPath, options.fontPixels);
    initializeScene(runtime, atlas, options);
    std::map<uint32_t, std::unique_ptr<Wallpaper>> wallpapers;
    SurfacePointer surfacePointer(wl);
    std::unique_ptr<HyprlandPointer> hyprland;
    PointerRoute<Wallpaper> globalRoute;
    std::optional<Point> globalPoint;
    bool globalEnabled{};
    Fd commands(eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK | EFD_SEMAPHORE));
    auto server = openSceneServer(options, [&commands] { return notify(commands.value); });

    const auto dispatch = [&](const Json::Value& request) {
        const std::string_view command = request["command"].asCString();
        if (command == "set-wallpaper-input") {
            const auto& id = request["id"];
            const auto& args = request["args"];
            const auto mode = args["value"].isString() ? parseWallpaperInput(args["value"].asString())
                                                        : std::nullopt;
            if (args.size() != 1 || !mode)
                return ipc::failure(id, "invalid_args", "Expected none, surface or hyprland");
            if (*mode == WallpaperInput::Hyprland && !globalSupported)
                return ipc::failure(id, "unavailable", "Hyprland cursor IPC or logical output geometry unavailable");
            if (*mode != input) {
                surfacePointer.setSeat(nullptr);
                if (hyprland)
                    hyprland->setEnabled(false);
                globalEnabled = false;
                globalRoute.leave();
                globalPoint.reset();
                for (auto& [id, wallpaper] : wallpapers)
                    wallpaper->leave(true);
                input = *mode;
            }
            return ipc::success(id, ipc::object({}));
        }
        if (command != "get-state" && command != "set-font" && command != "set-font-size")
            return runtime.request(request);
        std::vector<RuntimeOutput> outputs;
        for (const auto& [id, output] : wl.outputs) {
            if (!output.state.ready || output.name.empty() || !selection.includes(output.name))
                continue;
            const auto it = wallpapers.find(id);
            outputs.push_back(it != wallpapers.end() ? it->second->state() :
                              RuntimeOutput{.name = output.name, .scale = output.scale, .connected = true});
        }
        for (const auto& name : selection.names()) {
            if (std::ranges::find(outputs, name, &RuntimeOutput::name) == outputs.end())
                outputs.push_back(RuntimeOutput{.name = name});
        }
        std::ranges::sort(outputs, {}, &RuntimeOutput::name);
        auto reply = runtime.request(request, outputs);
        if (command == "get-state" && reply["ok"].asBool()) {
            auto& result = reply["result"];
            result["outputMode"] = selection.all() ? "all" : "explicit";
            Json::Value modes(Json::arrayValue);
            modes.append("none");
            modes.append("surface");
            if (globalSupported)
                modes.append("hyprland");
            result["wallpaperInput"] = ipc::object({
                {"mode", std::string(wallpaperInputName(input))}, {"available", std::move(modes)},
                {"position", input != WallpaperInput::None}, {"buttons", input == WallpaperInput::Surface},
                {"online", input == WallpaperInput::Surface ? wl.pointerSeat() != nullptr : globalPoint.has_value()}
            });
        }
        return reply;
    };

    bool commandReady{};
    while (!wl.stopped) {
        for (auto it = wl.outputs.begin(); it != wl.outputs.end();) {
            auto& [id, output] = *it;
            if (output.state.removed || output.state.closed) {
                if (const auto view = wallpapers.find(id); view != wallpapers.end()) {
                    surfacePointer.detach(view->second.get());
                    if (globalRoute.target == view->second.get())
                        globalRoute.leave();
                    wallpapers.erase(view);
                }
            }
            if (output.state.removed) {
                Wayland::releaseOutput(output);
                it = wl.outputs.erase(it);
                continue;
            }
            if (output.state.canCreateLayer() && !output.name.empty() &&
                selection.includes(output.name) && !wallpapers.contains(id)) {
                auto wallpaper = std::make_unique<Wallpaper>(wl, output, egl, runtime);
                wallpaper->open(input == WallpaperInput::Surface);
                wallpapers.emplace(id, std::move(wallpaper));
            }
            ++it;
        }

        bool anyDrawable{};
        for (auto& [id, wallpaper] : wallpapers) {
            wallpaper->setInputRegion(input == WallpaperInput::Surface);
            wallpaper->sync();
            anyDrawable |= wallpaper->acceptsPointer();
        }

        auto* seat = input == WallpaperInput::Surface ? wl.pointerSeat() : nullptr;
        runtime.pointerAvailable = seat || input == WallpaperInput::Hyprland;
        surfacePointer.setSeat(anyDrawable ? seat : nullptr);
        std::erase_if(wl.seats, [](const auto& item) {
            if (!item.second.removed)
                return false;
            Wayland::releaseSeat(item.second.object);
            return true;
        });
        surfacePointer.flush();

        const auto& config = runtime.interaction.config;
        const bool trackGlobal = input == WallpaperInput::Hyprland && anyDrawable &&
                                 config.preset != Preset::None &&
                                 (config.enabled[Hovering] || config.enabled[Movement]);
        if (trackGlobal != globalEnabled) {
            if (trackGlobal && !hyprland)
                hyprland = std::make_unique<HyprlandPointer>(cursorSocket);
            hyprland->setEnabled(trackGlobal);
            globalEnabled = trackGlobal;
            if (!trackGlobal) {
                if (globalRoute.target)
                    globalRoute.target->leave(true);
                globalRoute.leave();
                globalPoint.reset();
            }
        }

        bool newPoint{};
        if (wl.pointerReady && hyprland) {
            if (auto sample = hyprland->take(); sample && trackGlobal) {
                globalPoint = *sample;
                newPoint = true;
            }
            wl.pointerReady = false;
        }
        Wallpaper* nextTarget{};
        Point local{};
        if (globalPoint) {
            for (auto& [id, wallpaper] : wallpapers) {
                if (!wallpaper->acceptsPointer())
                    continue;
                if (const auto point = wallpaper->local(*globalPoint)) {
                    nextTarget = wallpaper.get();
                    local = *point;
                    break;
                }
            }
        }
        if (globalRoute.target != nextTarget) {
            if (globalRoute.target)
                globalRoute.target->leave();
            globalRoute.enter(nextTarget, local);
            if (nextTarget)
                nextTarget->pointer(local, false);
        } else if (nextTarget && (local.x != globalRoute.position.x || local.y != globalRoute.position.y)) {
            globalRoute.position = local;
            nextTarget->pointer(local, newPoint);
        }

        auto deadline = Clock::time_point::max();
        for (auto& [id, wallpaper] : wallpapers) {
            const auto now = Clock::now();
            if (wallpaper->deadline() <= now)
                wallpaper->render(now);
            deadline = std::min(deadline, wallpaper->deadline());
        }
        if (commandReady) {
            commandReady = false;
            server->dispatchOne(dispatch);
            continue; // Commands can change each player's deadline or drawable settings.
        }
        if (wl.wait(deadline, server ? commands.value : -1, hyprland ? hyprland->fd() : -1)) {
            uint64_t token{};
            if (read(commands.value, &token, sizeof(token)) != sizeof(token))
                continue;
            commandReady = true;
        }
    }
    return 0;
}

} // namespace ascii_engine
