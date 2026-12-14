#include "scene_preview.hpp"
#include "scene_player.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>

namespace ascii_engine {
namespace {

struct WindowState {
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
    using Clock = ScenePlayer::Clock;
    using namespace std::chrono;
    FlowScene scene;
    RuntimeControl runtime(scene, *options.scene, options.sceneColors);
    initializeScene(runtime, atlas, options);
    ScenePlayer player(runtime, scene.defaultTarget());
    auto& interaction = runtime.interaction;
    const Uint32 wakeEvent = options.scene->ipcInstance.empty() ? 0 : SDL_RegisterEvents(1);
    if (!wakeEvent && !options.scene->ipcInstance.empty())
        throw std::runtime_error(SDL_GetError());
    auto server = openSceneServer(options, [wakeEvent] {
        SDL_Event event{};
        event.type = wakeEvent;
        return SDL_PushEvent(&event);
    });

    WindowState state;
    const auto start = Clock::now();
    int smokeFrames = 0;
    while (true) {
        if (state.geometryChanged) {
            int lw{}, lh{};
            if (!SDL_GetWindowSizeInPixels(window, &state.width, &state.height) ||
                !SDL_GetWindowSize(window, &lw, &lh))
                throw std::runtime_error(SDL_GetError());
            state.drawable = !(SDL_GetWindowFlags(window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN)) &&
                             state.width > 0 && state.height > 0;
            player.resize(state.width, state.height, state.drawable);
            state.size = runtime.grid;
            state.geometry = {lw, lh, state.width, state.height, state.size.columns * runtime.cellWidth,
                              state.size.rows * runtime.cellHeight};
            state.suspended = !state.drawable;
            state.geometryChanged = false;
            state.refreshPointer = true;
        }
        player.sync();
        const auto now = Clock::now();
        if (smokeTest && (!player.running() || now - start > seconds{5}))
            throw std::runtime_error("Scene smoke test needs a drawable grid and three frames within five seconds");
        if (player.wantsFrame() && now >= player.deadline()) {
            if (player.running() && state.refreshPointer) {
                float x{}, y{};
                if (SDL_GetMouseFocus() == window) {
                    SDL_GetMouseState(&x, &y);
                    interaction.pointer(state.geometry.map({x, y}), player.secondsAt(now), false);
                } else
                    interaction.cancelInput();
                state.refreshPointer = false;
            }
            player.draw(now);
            if (!SDL_GL_SwapWindow(window))
                throw std::runtime_error(SDL_GetError());
            player.presented();
            if (smokeTest && ++smokeFrames == 3) {
                std::cout << "Scene smoke test: presented three frames at different times.\n";
                return EXIT_SUCCESS;
            }
        }

        SDL_Event event;
        bool received;
        if (player.wantsFrame()) {
            const auto wait = ceil<milliseconds>(player.deadline() - Clock::now()).count();
            received = SDL_WaitEventTimeout(&event, static_cast<int>(std::max<std::int64_t>(0, wait)));
        } else {
            received = SDL_WaitEvent(&event);
            if (!received)
                throw std::runtime_error(SDL_GetError());
        }
        for (int n = 0; received && n < 64; ++n) {
            const bool wasPaused = runtime.paused;
            const auto fontRevision = runtime.fontRevision;
            const auto inputRevision = runtime.inputRevision;
            bool handled = false;
            if (server && event.type == wakeEvent) {
                player.dispatch(*server);
                handled = true;
            } else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
                try {
                    handled = commandKey(event.key.key, runtime);
                } catch (const std::exception& error) {
                    std::cerr << error.what() << '\n';
                    handled = true;
                }
            }
            if (!handled && !handleEvent(event, state, interaction, player.seconds(), runtime.paused, scene))
                return smokeTest ? EXIT_FAILURE : EXIT_SUCCESS;
            if (runtime.fontRevision != fontRevision)
                state.geometryChanged = true;
            if (runtime.inputRevision != inputRevision || wasPaused != runtime.paused)
                state.refreshPointer = true;
            if (handled || state.geometryChanged)
                break;
            received = n < 63 && SDL_PollEvent(&event);
        }
    }
}

} // namespace ascii_engine
