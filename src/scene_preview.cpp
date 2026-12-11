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
};

bool handleEvent(const SDL_Event& event, WindowState& state)
{
    switch (event.type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
        return false;
    case SDL_EVENT_KEY_DOWN:
        if (event.key.key == SDLK_ESCAPE) {
            return false;
        }
        if (event.key.key == SDLK_SPACE && !event.key.repeat) {
            state.paused = !state.paused;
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
        state.geometryChanged = true;
        state.redraw = true;
        break;
    default:
        break;
    }
    return true;
}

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
    if (!renderer.initialize(atlas) || !scene.initialize(atlas, settings.scale)) {
        return EXIT_FAILURE;
    }
    atlas = {};
    std::cout << "Scene: flow, target " << settings.fps << " FPS, speed " << settings.speed
              << ", scale " << settings.scale << '\n';

    WindowState state;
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
            const double t = schedule.seconds(now) * settings.speed;
            if ((animate || scene.grid().size != state.size) && !scene.generate(state.size, t)) {
                return EXIT_FAILURE;
            }
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
            renderer.draw(state.width, state.height, colors, scene.grid());
            if (!checkGlError("Drawing animated glyphs") || !SDL_GL_SwapWindow(window)) {
                std::cerr << "Scene presentation failed: " << SDL_GetError() << '\n';
                return EXIT_FAILURE;
            }
            if (!reported && state.size != GridSize{}) {
                std::cout << "Flow framebuffer complete: GL_R8UI " << state.size.columns << 'x'
                          << state.size.rows << ", " << *gridByteCount(state.size) << " bytes, output "
                          << state.width << 'x' << state.height << " pixels\n" << std::flush;
                reported = true;
            }
            if (smokeTest && ++smokeFrames == 3) {
                std::cout << "Scene smoke test: presented three frames at different times.\n";
                return EXIT_SUCCESS;
            }
            lastSample = now;
            schedule.submitted(now);
            state.redraw = false;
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
            if (!handleEvent(event, state)) {
                return smokeTest ? EXIT_FAILURE : EXIT_SUCCESS;
            }
            received = n < 63 && SDL_PollEvent(&event);
        }
    }
}

} // namespace ascii_engine
