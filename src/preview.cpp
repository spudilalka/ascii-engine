#include "preview.hpp"
#include "scene_preview.hpp"

#include "font/glyph_atlas.hpp"
#include "render/atlas_preview.hpp"
#include "render/ascii_grid_renderer.hpp"
#include "render/gl_error.hpp"

#include <GLES3/gl3.h>
#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace ascii_engine {
namespace {

struct SdlLifetime {
    ~SdlLifetime() { SDL_Quit(); }
};

using Window = std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)>;
using Context = std::unique_ptr<std::remove_pointer_t<SDL_GLContext>,
                                decltype(&SDL_GL_DestroyContext)>;

struct Size {
    int width{};
    int height{};
};

void reportSdlError(std::string_view operation)
{
    std::cerr << operation << ": " << SDL_GetError() << '\n';
}

constexpr int requestedMajor = 3;
constexpr int requestedMinor = 0;

bool configureContext()
{
    constexpr struct {
        SDL_GLAttr attribute;
        int value;
        const char* name;
    } attributes[] = {
        {SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES, "profile"},
        {SDL_GL_CONTEXT_MAJOR_VERSION, requestedMajor, "major version"},
        {SDL_GL_CONTEXT_MINOR_VERSION, requestedMinor, "minor version"},
        {SDL_GL_DOUBLEBUFFER, 1, "double buffering"},
        {SDL_GL_ACCELERATED_VISUAL, 1, "hardware acceleration"},
        {SDL_GL_DEPTH_SIZE, 0, "depth buffer"},
        {SDL_GL_STENCIL_SIZE, 0, "stencil buffer"},
        {SDL_GL_MULTISAMPLEBUFFERS, 0, "multisample buffers"},
        {SDL_GL_MULTISAMPLESAMPLES, 0, "multisample samples"},
    };

    for (const auto& [attribute, value, name] : attributes) {
        if (!SDL_GL_SetAttribute(attribute, value)) {
            std::cerr << "Cannot set context attribute " << name << ": " << SDL_GetError() << '\n';
            return false;
        }
    }
    return true;
}

std::string_view graphicsString(GLenum name)
{
    const auto* value = reinterpret_cast<const char*>(glGetString(name));
    return value ? std::string_view{value} : std::string_view{};
}

bool isSoftwareRenderer(std::string_view renderer)
{
    std::string lower{renderer};
    std::ranges::transform(lower, lower.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });

    constexpr std::array<std::string_view, 7> softwareNames{
        "llvmpipe", "softpipe", "swiftshader", "swrast", "lavapipe",
        "software rasterizer", "software renderer",
    };
    return std::ranges::any_of(softwareNames, [&lower](std::string_view name) {
        return lower.contains(name);
    });
}

bool reportContext()
{
    const auto version = graphicsString(GL_VERSION);
    const auto vendor = graphicsString(GL_VENDOR);
    const auto renderer = graphicsString(GL_RENDERER);
    const auto shaderVersion = graphicsString(GL_SHADING_LANGUAGE_VERSION);
    std::cout << "GL_VENDOR: " << vendor << '\n'
              << "GL_RENDERER: " << renderer << '\n'
              << "GL_VERSION: " << version << '\n'
              << "GL_SHADING_LANGUAGE_VERSION: " << shaderVersion << '\n';

    if (!checkGlError("Querying GL strings")) {
        return false;
    }
    if (!version.starts_with("OpenGL ES ")) {
        std::cerr << "Expected an OpenGL ES 3.0 or newer context. GL_VERSION is " << version << '\n';
        return false;
    }

    GLint major{};
    GLint minor{};
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);
    if (!checkGlError("Querying OpenGL ES version")) {
        return false;
    }
    std::cout << "Actual context: OpenGL ES profile " << major << '.' << minor << '\n';
    if (major < requestedMajor || (major == requestedMajor && minor < requestedMinor)) {
        std::cerr << "OpenGL ES 3.0 or newer is required.\n";
        return false;
    }
    if (vendor.empty() || renderer.empty() || shaderVersion.empty()) {
        std::cerr << "The driver returned incomplete graphics information.\n";
        return false;
    }
    if (isSoftwareRenderer(renderer)) {
        std::cerr << "Software rendering is unsupported. Detected renderer: " << renderer << '\n';
        return false;
    }
    return true;
}

bool reportWindowSize(SDL_Window* window)
{
    Size logical;
    Size pixels;
    if (!SDL_GetWindowSize(window, &logical.width, &logical.height)) {
        reportSdlError("Querying logical window size");
        return false;
    }
    if (!SDL_GetWindowSizeInPixels(window, &pixels.width, &pixels.height)) {
        reportSdlError("Querying framebuffer size");
        return false;
    }

    std::cout << "Logical window: " << logical.width << 'x' << logical.height << '\n'
              << "Framebuffer: " << pixels.width << 'x' << pixels.height << " pixels\n";
    return true;
}

void configureSwapInterval()
{
    if (!SDL_GL_SetSwapInterval(1)) {
        reportSdlError("Warning: requesting swap interval 1");
    }

    int interval{};
    if (SDL_GL_GetSwapInterval(&interval)) {
        std::cout << "Swap interval: " << interval << " (requested 1)\n";
    } else {
        std::cout << "Swap interval: unavailable (requested 1)\n";
        reportSdlError("Warning: querying swap interval");
    }
}

class GridPreview {
public:
    explicit GridPreview(GridOptions options) : options_{options} {}

    bool initialize(const GlyphAtlas& atlas)
    {
        cellWidth_ = atlas.cellWidth;
        cellHeight_ = atlas.cellHeight;
        palette_ = makeWavePalette(atlas);
        return renderer_.initialize(atlas);
    }

    bool draw(int width, int height)
    {
        const auto size = completeCells(width, height, cellWidth_, cellHeight_);
        if (size != current_) {
            const auto bytes = gridByteCount(size);
            if (!bytes || size.columns > renderer_.maxTextureSize() ||
                size.rows > renderer_.maxTextureSize()) {
                std::cerr << "Framebuffer requires an unsupported grid size.\n";
                return false;
            }
            indices_.resize(*bytes);
            if (options_.pattern == GridPattern::Mapping) {
                fillMapping(indices_);
            } else {
                fillWave(size, cellWidth_, cellHeight_, palette_, indices_);
            }
            if (!renderer_.update({size, indices_})) {
                return false;
            }
            if (!current_) {
                const auto [fr, fg, fb] = options_.colors.foreground;
                const auto [br, bg, bb] = options_.colors.background;
                std::cout << std::format(
                    "Grid framebuffer: {}x{} pixels\nGrid: {}x{} cells, {}\n"
                    "Grid texture: GL_R8UI, {} bytes (GL_RED_INTEGER / GL_UNSIGNED_BYTE)\n"
                    "Grid colors: foreground {:02X}{:02X}{:02X}, background {:02X}{:02X}{:02X}\n",
                    width, height, size.columns, size.rows,
                    options_.pattern == GridPattern::Mapping ? "mapping" : "wave", *bytes,
                    fr, fg, fb, br, bg, bb);
            }
            current_ = size;
        }
        renderer_.draw(width, height, options_.colors);
        return true;
    }

private:
    AsciiGridRenderer renderer_;
    GridOptions options_;
    WavePalette palette_{};
    std::optional<GridSize> current_;
    std::vector<std::uint8_t> indices_;
    int cellWidth_{};
    int cellHeight_{};
};

enum class FrameResult { Presented, Skipped, Error };

FrameResult drawFrame(SDL_Window* window, const AtlasPreview* atlas, GridPreview* grid)
{
    if (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) {
        return FrameResult::Skipped;
    }

    Size pixels;
    if (!SDL_GetWindowSizeInPixels(window, &pixels.width, &pixels.height)) {
        reportSdlError("Querying drawable size before rendering");
        return FrameResult::Error;
    }
    if (pixels.width <= 0 || pixels.height <= 0) {
        return FrameResult::Skipped;
    }

    if (grid) {
        if (!grid->draw(pixels.width, pixels.height)) {
            return FrameResult::Error;
        }
    } else if (atlas) {
        atlas->draw(pixels.width, pixels.height);
    } else {
        glViewport(0, 0, pixels.width, pixels.height);
        glClearColor(0.08F, 0.08F, 0.08F, 1.0F);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    if (!checkGlError("Drawing the preview frame")) {
        return FrameResult::Error;
    }
    if (!SDL_GL_SwapWindow(window)) {
        reportSdlError("Presenting the preview frame");
        return FrameResult::Error;
    }
    return FrameResult::Presented;
}

int waitForEvents(SDL_Window* window, const AtlasPreview* atlas, GridPreview* grid)
{
    SDL_Event event;
    while (SDL_WaitEvent(&event)) {
        switch (event.type) {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            return EXIT_SUCCESS;
        case SDL_EVENT_KEY_DOWN:
            if (event.key.key == SDLK_ESCAPE) {
                return EXIT_SUCCESS;
            }
            break;
        case SDL_EVENT_WINDOW_EXPOSED:
        case SDL_EVENT_WINDOW_RESIZED:
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        case SDL_EVENT_WINDOW_RESTORED:
        case SDL_EVENT_WINDOW_SHOWN:
            if (drawFrame(window, atlas, grid) == FrameResult::Error) {
                return EXIT_FAILURE;
            }
            break;
        default:
            break;
        }
    }

    reportSdlError("Waiting for a preview event");
    return EXIT_FAILURE;
}

void reportAtlas(const GlyphAtlas& atlas)
{
    const auto [minimum, maximum] = std::ranges::minmax_element(atlas.glyphs, {}, &GlyphCell::density);
    std::cout << "Font family and style: " << atlas.family << " / " << atlas.style << '\n'
              << "Glyph count: " << atlas.glyphs.size() << '\n'
              << "Glyph advance: " << atlas.advance << " pixels\n"
              << "Logical cell: " << atlas.cellWidth << 'x' << atlas.cellHeight << " pixels\n"
              << "Cell pen x: " << atlas.penX << ", baseline y: " << atlas.baseline << " pixels\n"
              << "Cell stride: " << atlas.strideX() << 'x' << atlas.strideY()
              << " pixels, padding " << GlyphAtlas::padding << " pixel per edge\n"
              << "Atlas: " << atlas.width << 'x' << atlas.height << " pixels, "
              << atlas.pixels.size() << " CPU bytes\n"
              << "Glyph density: " << minimum->density << " to " << maximum->density
              << " (A: " << atlas.glyphs['A' - firstAscii].density
              << ", g: " << atlas.glyphs['g' - firstAscii].density << ")\n";
}

} // namespace

int runPreview(bool smokeTest, const PreviewOptions* options)
{
    std::optional<GlyphAtlas> cpuAtlas;
    if (options) {
        std::cout << "Font path: " << options->fontPath << '\n'
                  << "Font pixel size: " << options->fontPixels << '\n';
        cpuAtlas.emplace(generateGlyphAtlas(options->fontPath, options->fontPixels));
        reportAtlas(*cpuAtlas);
    }

    const int sdlVersion = SDL_GetVersion();
    std::cout << "SDL runtime: " << SDL_VERSIONNUM_MAJOR(sdlVersion) << '.'
              << SDL_VERSIONNUM_MINOR(sdlVersion) << '.' << SDL_VERSIONNUM_MICRO(sdlVersion) << '\n'
              << "Requested context: OpenGL ES " << requestedMajor << '.' << requestedMinor << '\n';

    // Require a native Wayland window even when XWayland is available.
    if (!SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "wayland", SDL_HINT_OVERRIDE)) {
        reportSdlError("Selecting the Wayland video driver");
        return EXIT_FAILURE;
    }

    const SdlLifetime sdl;
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        reportSdlError("Initializing SDL video on Wayland");
        return EXIT_FAILURE;
    }
    const char* driver = SDL_GetCurrentVideoDriver();
    std::cout << "SDL video driver: " << (driver ? driver : "unknown") << '\n';
    if (!driver || std::string_view{driver} != "wayland") {
        std::cerr << "A native Wayland video driver is required.\n";
        return EXIT_FAILURE;
    }

    if (!configureContext()) {
        return EXIT_FAILURE;
    }

    Window window{SDL_CreateWindow("ascii-engine — Preview", 960, 540,
                                   SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE |
                                       SDL_WINDOW_HIGH_PIXEL_DENSITY),
                  SDL_DestroyWindow};
    if (!window) {
        reportSdlError("Creating the Wayland preview window");
        return EXIT_FAILURE;
    }

    Context context{SDL_GL_CreateContext(window.get()), SDL_GL_DestroyContext};
    if (!context) {
        reportSdlError("Creating an OpenGL ES context");
        return EXIT_FAILURE;
    }

    if (!reportContext() || !reportWindowSize(window.get())) {
        return EXIT_FAILURE;
    }

    configureSwapInterval();
    if (options && options->scene) {
        return runScenePreview(window.get(), *cpuAtlas, *options->scene, options->sceneColors, smokeTest);
    }
    std::optional<AtlasPreview> atlas;
    std::optional<GridPreview> grid;
    if (cpuAtlas) {
        bool initialized;
        if (options->grid) {
            grid.emplace(*options->grid);
            initialized = grid->initialize(*cpuAtlas);
        } else {
            atlas.emplace();
            initialized = atlas->initialize(*cpuAtlas);
        }
        if (!initialized) {
            return EXIT_FAILURE;
        }
        cpuAtlas.reset();
    }

    const AtlasPreview* content = atlas ? &*atlas : nullptr;
    auto* gridContent = grid ? &*grid : nullptr;
    const auto firstFrame = drawFrame(window.get(), content, gridContent);
    if (firstFrame == FrameResult::Error) {
        return EXIT_FAILURE;
    }
    if (smokeTest) {
        if (firstFrame != FrameResult::Presented) {
            std::cerr << "Smoke test failed because the preview has no drawable area.\n";
            return EXIT_FAILURE;
        }
        const char* label = gridContent ? "Grid smoke test" : (content ? "Atlas smoke test" : "Smoke test");
        std::cout << label
                  << ": presented one frame successfully.\n";
        return EXIT_SUCCESS;
    }

    std::cout.flush();
    return waitForEvents(window.get(), content, gridContent);
}

} // namespace ascii_engine
