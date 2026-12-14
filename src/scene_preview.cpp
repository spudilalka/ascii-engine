#include "scene_preview.hpp"
#include "control/runtime.hpp"
#include "control/socket.hpp"
#include "render/gl_error.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>

namespace ascii_engine {
namespace {

struct WindowState {
    bool redraw = true;
    bool geometryChanged = true;
    bool drawable{};
    int width{};
    int height{};
    GridSize size{};
    Geometry geometry;
    bool suspended{};
    bool refreshPointer = true;
};

std::optional<Button> mouseButton(Uint8 value)
{
    switch (value) {
    case SDL_BUTTON_LEFT:
        return Button::Left;
    case SDL_BUTTON_RIGHT:
        return Button::Right;
    case SDL_BUTTON_MIDDLE:
        return Button::Middle;
    default:
        return {};
    }
}
bool handleEvent(const SDL_Event& event, WindowState& state, Interaction& interaction, double seconds,
                 bool paused, FlowScene& scene)
{
    const bool accepting = state.drawable && !paused && !state.suspended && state.size != GridSize{};
    switch (event.type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        return false;
    case SDL_EVENT_WINDOW_MOUSE_ENTER:
        state.refreshPointer = true;
        break;
    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        state.refreshPointer = false;
        interaction.cancelInput();
        scene.discardAgentInput();
        break;
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        if (!accepting)
            break;
        const bool moving = event.type == SDL_EVENT_MOUSE_MOTION;
        const Point logical =
            moving ? Point{event.motion.x, event.motion.y} : Point{event.button.x, event.button.y};
        const auto pixel = state.geometry.map(logical);
        interaction.pointer(pixel, seconds, moving);
        if (moving && pixel && interaction.config.preset != Preset::None &&
            interaction.config.enabled[Movement])
            scene.agentInput(AgentInput::Motion, *pixel, state.size, seconds);
        if (!moving) {
            const bool down = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
            if (auto button = mouseButton(event.button.button)) {
                const bool triggered = interaction.button(*button, down, seconds);
                if (triggered && down && pixel && *button != Button::Middle)
                    scene.agentInput(*button == Button::Left ? AgentInput::Feed : AgentInput::Panic, *pixel,
                                     state.size, seconds);
            }
        }
        break;
    }
    case SDL_EVENT_KEY_DOWN:
        if (event.key.key == SDLK_ESCAPE) {
            return false;
        }
        break;
    case SDL_EVENT_WINDOW_EXPOSED:
    case SDL_EVENT_WINDOW_RESIZED:
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_MINIMIZED:
    case SDL_EVENT_WINDOW_MAXIMIZED:
    case SDL_EVENT_WINDOW_RESTORED:
    case SDL_EVENT_WINDOW_SHOWN:
    case SDL_EVENT_WINDOW_HIDDEN:
        if (event.type == SDL_EVENT_WINDOW_MINIMIZED || event.type == SDL_EVENT_WINDOW_HIDDEN) {
            state.suspended = true;
            interaction.cancelInput();
        }
        state.geometryChanged = true;
        state.redraw = true;
        break;
    default:
        break;
    }
    return true;
}

bool commandKey(SDL_Keycode key, RuntimeControl& runtime)
{
    switch (key) {
    case SDLK_SPACE:
        runtime.setPaused(!runtime.paused);
        break;
    case SDLK_F5:
        runtime.reload();
        break;
    case SDLK_F6:
        runtime.rescan();
        break;
    case SDLK_PAGEUP:
    case SDLK_PAGEDOWN:
        runtime.cycle(key == SDLK_PAGEDOWN);
        break;
    case SDLK_TAB:
        runtime.chooseParameter();
        break;
    case SDLK_MINUS:
    case SDLK_EQUALS:
        runtime.adjustParameter(key == SDLK_MINUS ? -1 : 1);
        break;
    case SDLK_HOME:
        runtime.resetParameters();
        break;
    case SDLK_0:
        runtime.select("flow", Preset::None);
        break;
    case SDLK_1:
        runtime.select("water", Preset::Water);
        break;
    case SDLK_2:
        runtime.select("flow", Preset::Flow);
        break;
    default: {
        constexpr std::array<SDL_Keycode, 5> keys{SDLK_H, SDLK_M, SDLK_C, SDLK_B, SDLK_R};
        auto it = std::ranges::find(keys, key);
        if (it == keys.end())
            return false;
        runtime.toggleTrigger(it - keys.begin());
        break;
    }
    }
    return true;
}

} // namespace

int runScenePreview(SDL_Window* window, GlyphAtlas& atlas, const PreviewOptions& options, bool smokeTest)
{
    using Clock = FrameSchedule::Clock;
    using namespace std::chrono;
    FlowScene scene;
    const auto& settings = *options.scene;
    RuntimeControl runtime(scene, settings, options.sceneColors);
    runtime.initialize(atlas);
    atlas = {};
    runtime.font = fs::absolute(options.fontPath).string();
    runtime.fontSize = options.fontPixels;
    auto& interaction = runtime.interaction;
    std::unique_ptr<ipc::Server> server;
    Uint32 wakeEvent{};
    if (!settings.ipcInstance.empty()) {
        wakeEvent = SDL_RegisterEvents(1);
        if (!wakeEvent)
            throw std::runtime_error(SDL_GetError());
        const auto path = ipc::endpoint(settings.ipcInstance, true);
        server = std::make_unique<ipc::Server>(path, [wakeEvent] {
            SDL_Event event{};
            event.type = wakeEvent;
            return SDL_PushEvent(&event);
        });
        std::cout << "IPC socket " << path << std::endl;
    }
    std::cout << "Scene: " << scene.active().id << ", target " << settings.fps << " FPS, speed "
              << settings.speed << ", scale " << settings.scale << '\n';

    WindowState state;
    bool gridDirty = true;
    Interaction lastPresented = interaction;
    InteractionFrame visible;
    visible.preset = interaction.config.preset;
    const auto start = Clock::now();
    int scheduledFps = runtime.fps;
    FrameSchedule schedule(scheduledFps, start);
    auto lastSample = start;
    int smokeFrames = 0;
    bool reported = false;
    while (true) {
        if (state.geometryChanged) {
            const int cellWidth = runtime.cellWidth;
            const int cellHeight = runtime.cellHeight;
            if (!SDL_GetWindowSizeInPixels(window, &state.width, &state.height)) {
                std::cerr << "Querying scene drawable size: " << SDL_GetError() << '\n';
                return EXIT_FAILURE;
            }
            state.drawable = !(SDL_GetWindowFlags(window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN)) &&
                             state.width > 0 && state.height > 0;
            const auto newSize = completeCells(state.width, state.height, cellWidth, cellHeight);
            if (newSize != state.size)
                scene.discardAgentInput();
            state.size = newSize;
            int lw{}, lh{};
            if (!SDL_GetWindowSize(window, &lw, &lh))
                return EXIT_FAILURE;
            state.geometry = {lw,
                              lh,
                              state.width,
                              state.height,
                              state.size.columns * cellWidth,
                              state.size.rows * cellHeight};
            state.suspended = !state.drawable;
            state.refreshPointer = true;
            if (!state.drawable || state.size == GridSize{}) {
                const auto config = interaction.config;
                interaction = lastPresented;
                interaction.config = config;
                interaction.cancelInput();
                scene.discardAgentInput();
            }
            runtime.width = state.width;
            runtime.height = state.height;
            runtime.grid = state.size;
            state.geometryChanged = false;
        }

        const auto now = Clock::now();
        if (runtime.fps != scheduledFps) {
            scheduledFps = runtime.fps;
            schedule.setFps(scheduledFps, now);
        }
        const bool animate = state.drawable && state.size != GridSize{} && !runtime.paused;
        if (smokeTest && (!animate || now - start > seconds{5})) {
            std::cerr << "Scene smoke test needs a drawable grid and three frames within five seconds.\n";
            return EXIT_FAILURE;
        }
        // Hold the last displayed sample when pausing or losing the drawable.
        schedule.setRunning(animate, animate ? now : lastSample);
        if (state.drawable && (animate || state.redraw) && now >= schedule.deadline()) {
            const double seconds = schedule.seconds(now);
            if (animate) {
                if (state.refreshPointer) {
                    float x{}, y{};
                    if (SDL_GetMouseFocus() == window) {
                        SDL_GetMouseState(&x, &y);
                        interaction.pointer(state.geometry.map({x, y}), seconds, false);
                    } else
                        interaction.cancelInput();
                    state.refreshPointer = false;
                }
                visible = interaction.frame(seconds);
            }
            const double t = runtime.sceneTime(seconds);
            if ((animate || gridDirty || scene.grid().size != state.size) &&
                !scene.generate(state.size, t, visible, interaction.config, seconds)) {
                return EXIT_FAILURE;
            }
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
            runtime.glyphRenderer().draw(state.width, state.height, runtime.colors, scene.grid());
            if (!checkGlError("Drawing animated glyphs") || !SDL_GL_SwapWindow(window)) {
                std::cerr << "Scene presentation failed: " << SDL_GetError() << '\n';
                return EXIT_FAILURE;
            }
            if (!reported && state.size != GridSize{}) {
                std::cout << "Scene framebuffer complete: GL_R8UI " << state.size.columns << 'x'
                          << state.size.rows << ", " << *gridByteCount(state.size) << " bytes, output "
                          << state.width << 'x' << state.height << " pixels\n"
                          << std::flush;
                reported = true;
            }
            if (smokeTest && ++smokeFrames == 3) {
                std::cout << "Scene smoke test: presented three frames at different times.\n";
                return EXIT_SUCCESS;
            }
            if (animate)
                lastPresented = interaction;
            runtime.sampleSeconds = seconds;
            lastSample = now;
            schedule.submitted(now);
            state.redraw = false;
            gridDirty = false;
        }

        SDL_Event event;
        bool received;
        if (state.drawable && (animate || state.redraw)) {
            const auto wait = ceil<milliseconds>(schedule.deadline() - Clock::now()).count();
            received = SDL_WaitEventTimeout(&event, static_cast<int>(std::max<std::int64_t>(0, wait)));
        } else {
            received = SDL_WaitEvent(&event);
            if (!received) {
                std::cerr << "Waiting for scene window: " << SDL_GetError() << '\n';
                return EXIT_FAILURE;
            }
        }
        for (int n = 0; received && n < 64; ++n) {
            const bool wasPaused = runtime.paused;
            bool handled = false;
            if (server && event.type == wakeEvent) {
                server->dispatchOne([&](const Json::Value& request) { return runtime.request(request); });
                handled = true;
            } else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
                try {
                    handled = commandKey(event.key.key, runtime);
                } catch (const std::exception& error) {
                    std::cerr << error.what() << '\n';
                    handled = true;
                }
            }
            if (!handled && !handleEvent(event, state, interaction, schedule.seconds(Clock::now()),
                                         runtime.paused, scene))
                return smokeTest ? EXIT_FAILURE : EXIT_SUCCESS;
            if (runtime.resetInput) {
                visible = interaction.frame(runtime.sampleSeconds);
                lastPresented = interaction;
                state.refreshPointer = true;
                runtime.resetInput = false;
            }
            if (runtime.fontChanged) {
                state.geometryChanged = true;
                runtime.fontChanged = false;
            }
            if (runtime.dirty) {
                state.redraw = gridDirty = true;
                runtime.dirty = false;
            }
            if ((!wasPaused && runtime.paused) || state.suspended) {
                // Keep control settings while restoring the last visible simulation.
                const auto config = interaction.config;
                interaction = lastPresented;
                interaction.config = config;
                interaction.cancelInput();
                scene.discardAgentInput();
            }
            if (wasPaused != runtime.paused)
                state.refreshPointer = true;
            if (handled)
                break; // Bound expensive commands between scheduling checks.
            if (state.geometryChanged)
                break; // Map subsequent events using the new pixel size.
            received = n < 63 && SDL_PollEvent(&event);
        }
    }
}

} // namespace ascii_engine
