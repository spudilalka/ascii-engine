#include "scene_preview.hpp"
#include "scene/flow_scene.hpp"
#include "render/gl_error.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>

namespace ascii_engine {
namespace {

struct WindowState {
    bool paused{};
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
bool handleEvent(const SDL_Event& event, WindowState& state, Interaction& interaction, double seconds)
{
    const bool accepting = state.drawable && !state.paused && !state.suspended && state.size != GridSize{};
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
        break;
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        if (!accepting)
            break;
        const bool moving = event.type == SDL_EVENT_MOUSE_MOTION;
        const Point logical =
            moving ? Point{event.motion.x, event.motion.y} : Point{event.button.x, event.button.y};
        interaction.pointer(state.geometry.map(logical), seconds, moving);
        if (!moving) {
            if (auto button = mouseButton(event.button.button))
                interaction.button(*button, event.type == SDL_EVENT_MOUSE_BUTTON_DOWN, seconds);
        }
        break;
    }
    case SDL_EVENT_KEY_DOWN:
        if (event.key.key == SDLK_ESCAPE) {
            return false;
        }
        if (event.key.key == SDLK_SPACE && !event.key.repeat) {
            state.paused = !state.paused;
            interaction.cancelInput();
            state.refreshPointer = true;
        } else if (!event.key.repeat && accepting) {
            constexpr std::array<SDL_Keycode, 5> keys{SDLK_H,SDLK_M,SDLK_C,SDLK_B,SDLK_R};
            auto it=std::ranges::find(keys,event.key.key);
            if(it!=keys.end()){
                auto& value=interaction.config.enabled[it-keys.begin()];
                value=!value;
            }
            state.refreshPointer = true;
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

enum class Edit { Other, Handled, Redraw, ResetInput };

struct Library {
    fs::path root;
    Catalog scenes;
    size_t selected{};
    std::optional<Preset> overrideProfile;

    Edit key(SDL_Keycode key, FlowScene& scene, Interaction& input)
    {
        const auto& active = scene.active();
        if (key == SDLK_F6) {
            try {
                scenes = discover(root);
                std::cout << "Discovered " << scenes.size() << " scenes\n";
            } catch (const std::exception& e) {
                std::cerr << e.what() << '\n';
            }
            return Edit::Handled;
        }
        if (key == SDLK_TAB || key == SDLK_MINUS || key == SDLK_EQUALS || key == SDLK_HOME) {
            if (active.parameters.empty())
                return Edit::Handled;
            if (key == SDLK_TAB) {
                selected = (selected + 1) % active.parameters.size();
                std::cout << "Parameter: " << active.parameters[selected].label << '\n';
                return Edit::Handled;
            }
            if (key == SDLK_HOME)
                scene.resetParameters();
            else
                scene.adjustParameter(selected, key == SDLK_MINUS ? -1 : 1);
            return Edit::Redraw;
        }
        const bool reload = key == SDLK_F5;
        const Package* target = &active;
        auto profile = overrideProfile;
        if (!reload) {
            auto it = scenes.end();
            switch (key) {
            case SDLK_0:
            case SDLK_1:
            case SDLK_2:
                it = scenes.find(key == SDLK_1 ? "water" : "flow");
                profile = key == SDLK_0 ? Preset::None : key == SDLK_1 ? Preset::Water : Preset::Flow;
                break;
            case SDLK_PAGEUP:
            case SDLK_PAGEDOWN:
                if (!scenes.empty()) {
                    if (key == SDLK_PAGEDOWN) {
                        it = scenes.upper_bound(active.id);
                        if (it == scenes.end())
                            it = scenes.begin();
                    } else {
                        it = scenes.lower_bound(active.id);
                        if (it == scenes.begin())
                            it = scenes.end();
                        --it;
                    }
                }
                profile.reset();
                break;
            default:
                return Edit::Other;
            }
            if (it == scenes.end()) {
                std::cerr << "Requested scene unavailable\n";
                return Edit::Handled;
            }
            target = &it->second;
        }
        const auto start = FrameSchedule::Clock::now();
        if (!scene.activate(*target, reload)) {
            std::cerr << "Keeping scene " << active.id << '\n';
            return Edit::Handled;
        }
        selected = 0;
        overrideProfile = profile;
        const auto desired = profile.value_or(scene.active().interaction);
        const auto ms =
            std::chrono::duration<double, std::milli>(FrameSchedule::Clock::now() - start).count();
        std::cout << (reload ? "Reloaded " : "Switched to ") << scene.active().id << " in " << ms << " ms"
                  << std::endl;
        if (reload && desired == input.config.preset)
            return Edit::Redraw;
        input.switchPreset(desired);
        return Edit::ResetInput;
    }
};

} // namespace

int runScenePreview(SDL_Window* window, GlyphAtlas& atlas, const AnimationSettings& settings,
                    GridColors colors, bool smokeTest)
{
    using Clock = FrameSchedule::Clock;
    using namespace std::chrono;
    const int cellWidth = atlas.cellWidth;
    const int cellHeight = atlas.cellHeight;
    AsciiGridRenderer renderer;
    FlowScene scene;
    auto root = settings.sceneDirectory.empty() ? defaultScenes() : fs::path(settings.sceneDirectory);
    Library library{root, discover(root), 0, {}};
    auto id=settings.sceneId;
    if (id.empty())
        id = settings.interaction.preset == Preset::Water ? "water" : "flow";
    auto initial = library.scenes.find(id);
    if (initial == library.scenes.end()) {
        std::cerr << "Unknown scene: " << id << '\n';
        return EXIT_FAILURE;
    }
    if (settings.explicitInteraction || settings.sceneId.empty())
        library.overrideProfile = settings.interaction.preset;
    if (!renderer.initialize(atlas) || !scene.initialize(atlas, settings.scale, initial->second)) {
        return EXIT_FAILURE;
    }
    atlas = {};
    std::cout << "Scene: " << scene.active().id << ", target " << settings.fps << " FPS, speed "
              << settings.speed << ", scale " << settings.scale << '\n';

    WindowState state;
    Interaction interaction(settings.interaction);
    interaction.switchPreset(library.overrideProfile.value_or(scene.active().interaction));
    bool gridDirty = true;
    Interaction lastPresented = interaction;
    InteractionFrame visible;
    visible.preset = interaction.config.preset;
    const auto start = Clock::now();
    FrameSchedule schedule(settings.fps, start);
    auto lastSample = start;
    int smokeFrames = 0;
    bool reported = false;
    while (true) {
        if (state.geometryChanged) {
            if (!SDL_GetWindowSizeInPixels(window, &state.width, &state.height)) {
                std::cerr << "Querying scene drawable size: " << SDL_GetError() << '\n';
                return EXIT_FAILURE;
            }
            state.drawable = !(SDL_GetWindowFlags(window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN)) &&
                             state.width > 0 && state.height > 0;
            state.size = completeCells(state.width, state.height, cellWidth, cellHeight);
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
                interaction = lastPresented;
                interaction.cancelInput();
            }
            state.geometryChanged = false;
        }

        const auto now = Clock::now();
        const bool animate = state.drawable && state.size != GridSize{} && !state.paused;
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
            const double t = seconds * settings.speed;
            if ((animate || gridDirty || scene.grid().size != state.size) &&
                !scene.generate(state.size, t, visible, interaction.config, seconds)) {
                return EXIT_FAILURE;
            }
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
            renderer.draw(state.width, state.height, colors, scene.grid());
            if (!checkGlError("Drawing animated glyphs") || !SDL_GL_SwapWindow(window)) {
                std::cerr << "Scene presentation failed: " << SDL_GetError() << '\n';
                return EXIT_FAILURE;
            }
            if (!reported && state.size != GridSize{}) {
                std::cout << "Scene framebuffer complete: GL_R8UI " << state.size.columns << 'x'
                          << state.size.rows << ", " << *gridByteCount(state.size) << " bytes, output "
                          << state.width << 'x' << state.height << " pixels\n" << std::flush;
                reported = true;
            }
            if (smokeTest && ++smokeFrames == 3) {
                std::cout << "Scene smoke test: presented three frames at different times.\n";
                return EXIT_SUCCESS;
            }
            if (animate)
                lastPresented = interaction;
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
            const bool wasAccepting = !state.paused && !state.suspended;
            if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
                auto edit = library.key(event.key.key, scene, interaction);
                if (edit == Edit::Redraw || edit == Edit::ResetInput)
                    state.redraw = gridDirty = true;
                if (edit == Edit::ResetInput) {
                    visible = interaction.frame(schedule.seconds(Clock::now()));
                    lastPresented = interaction;
                    state.refreshPointer = true;
                }
                if (edit != Edit::Other)
                    break;
            }
            if (!handleEvent(event, state, interaction, schedule.seconds(Clock::now()))) {
                return smokeTest ? EXIT_FAILURE : EXIT_SUCCESS;
            }
            if (wasAccepting && (state.paused || state.suspended)) {
                // Events since the last submission may be newer than the frozen clock.
                interaction = lastPresented;
                interaction.cancelInput();
            }
            if (state.geometryChanged)
                break; // Map subsequent events using the new pixel size.
            received = n < 63 && SDL_PollEvent(&event);
        }
    }
}

} // namespace ascii_engine
