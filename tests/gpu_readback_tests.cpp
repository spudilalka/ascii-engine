#include "control/runtime.hpp"
#include "font/glyph_atlas.hpp"
#include "render/ascii_grid_renderer.hpp"
#include "render/atlas_preview.hpp"

#include "scene/flow_scene.hpp"
#include <fstream>
#include <unistd.h>
#include <numbers>
#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {

using namespace ascii_engine;

void require(bool condition, std::string_view message)
{
    if (!condition) {
        throw std::runtime_error(std::string(message));
    }
}

struct WaylandContext {
    ~WaylandContext()
    {
        if (context) {
            SDL_GL_DestroyContext(context);
        }
        if (window) {
            SDL_DestroyWindow(window);
        }
        SDL_Quit();
    }

    void initialize()
    {
        if (!SDL_SetHintWithPriority(SDL_HINT_VIDEO_DRIVER, "wayland", SDL_HINT_OVERRIDE) ||
            !SDL_Init(SDL_INIT_VIDEO)) {
            throw std::runtime_error(SDL_GetError());
        }
        const auto* driver = SDL_GetCurrentVideoDriver();
        require(driver && std::string_view{driver} == "wayland", "SDL did not select Wayland");
        if (!SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES) ||
            !SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3) ||
            !SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0)) {
            throw std::runtime_error(SDL_GetError());
        }
        window = SDL_CreateWindow("ascii-engine GPU correctness test", 320, 240,
                                  SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
        if (!window) {
            throw std::runtime_error(SDL_GetError());
        }
        context = SDL_GL_CreateContext(window);
        if (!context) {
            throw std::runtime_error(SDL_GetError());
        }

        const auto* version = reinterpret_cast<const char*>(glGetString(GL_VERSION));
        const auto* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
        require(version && std::string_view{version}.starts_with("OpenGL ES ") && renderer,
                "Missing OpenGL ES context");
        std::cout << "Backend: " << driver << "\nGPU: " << renderer << "\nContext: " << version << '\n';
    }

    SDL_Window* window{};
    SDL_GLContext context{};
};

struct Texture {
    Texture() { glGenTextures(1, &name); }
    ~Texture() { glDeleteTextures(1, &name); }
    Texture(const Texture&) = delete;
    Texture& operator=(const Texture&) = delete;

    GLuint name{};
};

struct ReadbackTarget {
    ReadbackTarget() { glGenFramebuffers(1, &name); }
    ~ReadbackTarget() { glDeleteFramebuffers(1, &name); }

    void resize(int width, int height)
    {
        glBindTexture(GL_TEXTURE_2D, texture.name);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA,
                     GL_UNSIGNED_BYTE, nullptr);
        glBindFramebuffer(GL_FRAMEBUFFER, name);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture.name, 0);
        require(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE,
                "Test framebuffer is incomplete");
        require(glGetError() == GL_NO_ERROR, "Test framebuffer allocation failed");
    }

    Texture texture;
    GLuint name{};
};

template <typename Expected>
void compareFrame(int width, int height, Expected expected, std::string_view label)
{
    require(glGetError() == GL_NO_ERROR, "GLES error before framebuffer readback");
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(width) * height * 4);
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    require(glGetError() == GL_NO_ERROR, "Framebuffer readback failed");

    int maximum = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const auto colors = expected(x, y);
            const auto offset = 4 * ((height - 1 - y) * width + x);
            for (int channel = 0; channel < 3; ++channel) {
                maximum = std::max(maximum, std::abs(rgba[offset + channel] - colors[channel]));
            }
            require(rgba[offset + 3] == 255, "Unexpected framebuffer alpha");
        }
    }

    std::cout << label << ": " << width << 'x' << height << ", " << width * height
              << " pixels, maximum RGB difference " << maximum << '\n';
    // GL_RGBA8 is linear, and fixed-point rasterization/dithering can vary by one level.
    require(maximum <= 1, "Framebuffer colors or glyph positions differ from the reference");
}

void verifyAtlas(const GlyphAtlas& atlas, ReadbackTarget& target)
{
    AtlasPreview preview;
    require(preview.initialize(atlas), "Atlas preview initialization failed");
    const int width = 2 * atlas.width + 3;
    const int height = 2 * atlas.height + 5;
    target.resize(width, height);
    preview.draw(width, height);

    compareFrame(width, height, [&](int x, int y) {
        // This fixture puts the second odd margin pixel at the top in the atlas preview.
        const int dx = x - 1;
        const int dy = y - 3;
        int coverage = 0;
        if (dx >= 0 && dy >= 0 && dx < 2 * atlas.width && dy < 2 * atlas.height) {
            coverage = atlas.pixels[dy / 2 * atlas.width + dx / 2];
        }
        const auto gray = static_cast<int>(std::lround(0.08 * 255 + 0.84 * coverage));
        return std::array<int, 3>{gray, gray, gray};
    }, "Atlas preview");
}

void verifyGrid(const GlyphAtlas& atlas, ReadbackTarget& target)
{
    AsciiGridRenderer renderer;
    require(renderer.initialize(atlas), "Grid renderer initialization failed");
    constexpr GridColors colors{{241, 160, 35}, {19, 40, 73}};
    constexpr GridSize size{3, 2};
    constexpr std::array<std::uint8_t, 6> first{0, 38, 94, 71, 74, 80}; // space, F, ~, g, j, p
    constexpr std::array<std::uint8_t, 6> changed{71, 0, 74, 94, 80, 38};
    constexpr std::array<std::uint8_t, 2> resized{80, 38};
    constexpr std::array<std::uint8_t, 1> invalid{255};

    const auto check = [&](GridView reference, int width, int height, std::string_view label,
                           GridTextureView external = {}) {
        target.resize(width, height);
        if (external.name) {
            renderer.draw(width, height, colors, external);
        } else {
            renderer.draw(width, height, colors);
        }
        const int columns = std::min(reference.size.columns, width / atlas.cellWidth);
        const int rows = std::min(reference.size.rows, height / atlas.cellHeight);
        const int left = (width - columns * atlas.cellWidth) / 2;
        const int top = (height - rows * atlas.cellHeight) / 2;

        compareFrame(width, height, [&](int x, int y) {
            int coverage = 0;
            // Use the generated cell rectangles rather than the shader's atlas stride formula.
            for (int row = 0; row < rows; ++row) {
                for (int column = 0; column < columns; ++column) {
                    const int localX = x - (left + column * atlas.cellWidth);
                    const int localY = y - (top + row * atlas.cellHeight);
                    if (localX >= 0 && localY >= 0 &&
                        localX < atlas.cellWidth && localY < atlas.cellHeight) {
                        const auto glyph = reference.indices[row * reference.size.columns + column];
                        if (glyph < atlas.glyphs.size()) {
                            const auto& cell = atlas.glyphs[glyph];
                            coverage = atlas.pixels[(cell.y + localY) * atlas.width + cell.x + localX];
                        }
                    }
                }
            }
            const auto mix = [coverage](int background, int foreground) {
                return static_cast<int>(std::lround(background + (foreground - background) * coverage / 255.0));
            };
            return std::array<int, 3>{mix(19, 241), mix(40, 160), mix(73, 35)};
        }, label);
    };

    const int width = 3 * atlas.cellWidth + 3;
    const int height = 2 * atlas.cellHeight + 5;
    glPixelStorei(GL_UNPACK_ALIGNMENT, 8);
    require(renderer.update({size, first}), "Initial grid upload failed");
    GLint alignment{};
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &alignment);
    require(alignment == 8, "Grid upload changed the caller's unpack alignment");
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    check({size, first}, width, height, "Asymmetric first grid");

    require(renderer.update({size, changed}), "Same-size update failed");
    check({size, changed}, width, height, "Same-size update");
    check({size, changed}, 2 * atlas.cellWidth + 1, height, "Grid cropped to complete cells");
    check({size, changed}, atlas.cellWidth - 1, height, "Too small for one cell");

    require(!renderer.update({{1, 1}, invalid}), "Invalid CPU index was uploaded");
    check({size, changed}, width, height, "Invalid upload preserved grid");
    require(renderer.update({{2, 1}, resized}), "Resize upload failed");
    check({{2, 1}, resized}, width, height, "New texture size");
    require(renderer.update({{}, {}}), "Empty grid update failed");
    check({{}, {}}, width, height, "Empty grid");

    const Texture external;
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, external.name);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_R8UI, 1, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, 1, GL_RED_INTEGER, GL_UNSIGNED_BYTE, invalid.data());
    check({{1, 1}, invalid}, width, height, "External grid with an out-of-range index",
          {external.name, {1, 1}});
    glBindTexture(GL_TEXTURE_2D, external.name);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, 1, GL_RED_INTEGER, GL_UNSIGNED_BYTE, resized.data());
    check({{1, 1}, std::span{resized}.first(1)}, width, height, "Borrowed GPU texture",
          {external.name, {1, 1}});
}


void verifyFlow(const GlyphAtlas& atlas, ReadbackTarget& target)
{
    FlowScene scene;
    AsciiGridRenderer renderer;
    require(renderer.initialize(atlas) && scene.initialize(atlas, 1.25F, readPackage(defaultScenes()/"flow")), "Flow initialization failed");
    const auto lookup = makeDensityLookup(atlas);
    const auto ramp = makeLowDensityRamp(atlas, lookup);
    InteractionFrame input;
    InteractionConfig config;
    std::optional<double> fixedLevel;
    const auto readGrid = [&](GridSize size, double t) {
        require(scene.generate(size, t, input, config), "Flow generation failed");
        const auto view = scene.grid();
        require(view.name && view.size == size, "Generated grid dimensions differ");
        GLuint readFbo{};
        glGenFramebuffers(1, &readFbo);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, readFbo);
        glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, view.name, 0);
        require(glCheckFramebufferStatus(GL_READ_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE,
                "Integer read framebuffer is incomplete");
        // GLES 3 guarantees RGBA_INTEGER / UNSIGNED_INT for unsigned integer color buffers.
        std::vector<GLuint> rgba(*gridByteCount(size) * 4);
        glReadPixels(0, 0, size.columns, size.rows, GL_RGBA_INTEGER, GL_UNSIGNED_INT, rgba.data());
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        glDeleteFramebuffers(1, &readFbo);
        require(glGetError() == GL_NO_ERROR, "Reading integer scene attachment failed");

        std::vector<GLuint> indices;
        const double w = size.columns * atlas.cellWidth;
        const double h = size.rows * atlas.cellHeight;
        constexpr double tau = 2 * std::numbers::pi;
        for (int y = 0; y < size.rows; ++y) {
            for (int x = 0; x < size.columns; ++x) {
                const double cx = (x + .5) * atlas.cellWidth, cy = (y + .5) * atlas.cellHeight;
                const double dx = cx - input.cursor.x, dy = cy - input.cursor.y;
                const double hover = input.influence * config.strength *
                                     std::exp(-(dx * dx + dy * dy) / (config.radius * config.radius));
                const bool vortex = input.preset == Preset::Flow;
                const double px = (cx + hover * (vortex ? -dy : dx) - w / 2) * 1.25 / std::min(w, h);
                const double py = (cy + hover * (vortex ? dx : dy) - h / 2) * 1.25 / std::min(w, h);
                const double phase = 2 * py + 0.45 * std::sin(tau * (1.2 * px + 0.10 * t)) +
                                     0.30 * std::cos(tau * (px - py - 0.15 * t)) + 0.20 * t;
                double level = .5 + .5 * std::sin(tau * phase);
                const bool water = input.preset == Preset::Water;
                if (water)
                    level = .035 + .026 * level + .15 * std::abs(hover);
                double signal = 0;
                for (int i = 0; i < input.count; ++i) {
                    const auto* v = input.waves.data() + 4 * i;
                    const bool shock = v[3] < 0;
                    const double age = v[2], front = age * config.speed * (shock ? 1.6 : 1);
                    const double offset = std::hypot(cx - v[0], cy - v[1]) - front;
                    const double u = offset / (config.width * (shock ? .55 : 1));
                    const double fade = std::clamp((waveLifetime - age) / .65, 0., 1.);
                    if (std::abs(u) < 3.5)
                        signal += std::abs(v[3]) * config.amplitude * fade * fade * (3 - 2 * fade) *
                                  std::exp(-config.damping * age - u * u) *
                                  std::cos(tau * offset / (config.wavelength * (shock ? 1.45 : 1)));
                }
                level +=
                    (water ? std::abs(signal) : signal) / (1 + std::abs(signal)) * (water ? 1.45 : .55);
                auto expected = [&](double value) {
                    if (water && value > 0.0 && value < std::max(ramp[0], ramp[2])) {
                        constexpr int bayer[4][4]{{0, 8, 2, 10}, {12, 4, 14, 6},
                                                  {3, 11, 1, 9}, {15, 7, 13, 5}};
                        const double threshold = (bayer[y % 4][x % 4] + 0.5) / 16;
                        if (value < ramp[0])
                            value = value / ramp[0] > threshold ? ramp[1] : 0.0;
                        else
                            value = (value - ramp[0]) / (ramp[2] - ramp[0]) > threshold ? ramp[3] : ramp[1];
                    }
                    return lookup[std::lround(63 * std::clamp(value, 0., 1.))];
                };
                const auto value = rgba[4 * (y * size.columns + x)];
                require(value < asciiGlyphCount, "Invalid procedural glyph index");
                // Allow float rounding either side of a lookup or dither threshold.
                const double intensity = fixedLevel.value_or(level);
                require(value == expected(intensity) || value == expected(intensity - 0.000002) ||
                            value == expected(intensity + 0.000002),
                        "Scene formula, dark ramp or orientation differs");
                indices.push_back(value);
            }
        }
        return indices;
    };

    const GridSize size{17, 11};
    const auto first = readGrid(size, 0.75);
    require(first == readGrid(size, 0.75), "Fixed-time scene changed");
    const auto later = readGrid(size, 2.5);
    require(first != later, "Animation did not change the grid");
    const int width = size.columns * atlas.cellWidth;
    const int height = size.rows * atlas.cellHeight;
    target.resize(width, height);
    renderer.draw(width, height, {{224, 90, 51}, {16, 32, 64}}, scene.grid());
    compareFrame(width, height, [&](int x, int y) {
        const auto index = later[(y / atlas.cellHeight) * size.columns + x / atlas.cellWidth];
        const auto& glyph = atlas.glyphs[index];
        const int coverage = atlas.pixels[(glyph.y + y % atlas.cellHeight) * atlas.width +
                                         glyph.x + x % atlas.cellWidth];
        const auto mix = [coverage](int a, int b) {
            return static_cast<int>(std::lround(a + (b - a) * coverage / 255.0));
        };
        return std::array<int, 3>{mix(16, 224), mix(32, 90), mix(64, 51)};
    }, "Animated borrowed grid with custom colors");
    require(scene.activate(readPackage(defaultScenes()/"water"),false),"Load water");
    input.preset = Preset::Water;
    const auto calm = readGrid(size, .75);
    input.count = 1;
    input.waves = {atlas.cellWidth * .5f, atlas.cellHeight * 2.5f, 0, 1.25f};
    const auto impact = readGrid(size, .75);
    input.waves[2] = .6f;
    const auto ring = readGrid(size, .75);
    require(ring != impact && ring != calm && ring == readGrid(size, .75), "Ripple expansion/determinism");
    input.waves[2] = waveLifetime;
    require(readGrid(size, .75) == calm, "Expired wave failed to fade");
    input.waves[2] = .6f;
    input.count = 2;
    input.waves[4] = width - 1;
    input.waves[5] = height - 1;
    input.waves[6] = .35f;
    input.waves[7] = -1.25f;
    require(readGrid(size, .75) != ring, "Shockwave superposition");
    input.cursor = {atlas.cellWidth * .5f, atlas.cellHeight * .5f};
    input.influence = .9f;
    readGrid(size, .75);
    require(scene.activate(readPackage(defaultScenes()/"flow"),false),"Load flow");
    input.preset = Preset::Flow;
    readGrid(size, .75);
    input = {};
    require(readGrid(size, .75) == first, "Restoring disabled flow");
    require(scene.generate({}, 3) && scene.grid().size == GridSize{}, "Empty procedural grid failed");
    require(readGrid({7, 19}, 4).size() == 133, "Resized integer grid failed");
    auto flow = scene.active();
    auto missing = flow;
    missing.directory /= "absent";
    require(!scene.activate(missing, false) && readGrid(size, .75) == first, "Failed switch changed flow");
    auto orbit = readPackage(defaultScenes() / "orbit");
    require(scene.activate(orbit, false) && scene.generate(size, 1), "External example");
    require(!scene.setParameter(0, true) && !scene.setParameter(0, 1000) && scene.setParameter(0, 5),
            "Typed live updates");
    require(scene.activate(orbit, true) && scene.generate(size, 1), "Example reload");

    std::string pattern = (fs::current_path() / "reload-test-XXXXXX").string();
    require(mkdtemp(pattern.data()) != nullptr, "Create reload fixture");
    struct Cleanup {
        fs::path path;
        ~Cleanup()
        {
            std::error_code ec;
            fs::remove_all(path, ec);
        }
    } tmp{pattern};
    fs::copy(flow.directory, tmp.path / "flow", fs::copy_options::recursive);
    auto copy = readPackage(tmp.path / "flow");
    auto entry = copy.directory / copy.entry;
    std::ofstream(entry) << "float scene(vec2 p){return param_brightness;}";
    require(scene.activate(copy, false) && scene.setParameter(0, .4f), "Load parameter fixture");
    fixedLevel = .4;
    const auto before = readGrid(size, 1);
    std::ofstream(entry) << "float scene(vec2 p){ broken shader }";
    require(!scene.activate(copy, true) && readGrid(size, 1) == before, "Failed reload changed pixels");
    std::ofstream(entry) << "float scene(vec2 p){return param_brightness * 0.5;}";
    fixedLevel = .2;
    require(scene.activate(copy, true) && readGrid(size, 1) != before,
            "Reload lost value or failed to update pixels");
}

std::vector<GLuint> readIndices(GridTextureView view)
{
    GLuint fbo{};
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, view.name, 0);
    require(glCheckFramebufferStatus(GL_READ_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE,
            "Agent grid attachment");
    std::vector<GLuint> cells(*gridByteCount(view.size) * 4);
    glReadPixels(0, 0, view.size.columns, view.size.rows, GL_RGBA_INTEGER, GL_UNSIGNED_INT, cells.data());
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    for (size_t i = 0; i < cells.size() / 4; ++i) {
        cells[i] = cells[i * 4];
        require(cells[i] < asciiGlyphCount, "Invalid fish glyph index");
    }
    cells.resize(cells.size() / 4);
    require(glGetError() == GL_NO_ERROR, "Agent grid readback failed");
    return cells;
}

void verifyWaterAcrossFontSizes(const char* font)
{
    const auto atlas = generateGlyphAtlas(font, 16);
    const auto water = readPackage(defaultScenes() / "water");
    const auto koi = readPackage(defaultScenes() / "koi-pond");
    FlowScene scene;
    require(scene.initialize(atlas, 1, water), "Water font test initialization");

    for (const auto& package : {water, koi}) {
        require(scene.activate(package, false), "Activate water font test scene");
        if (package.agents) {
            const auto& definitions = scene.active().parameters;
            const auto count = std::ranges::find(definitions, "fish_count", &Parameter::id);
            const auto wake = std::ranges::find(definitions, "wake_strength", &Parameter::id);
            require(count != definitions.end() && wake != definitions.end() &&
                        scene.setParameter(count - definitions.begin(), 1) &&
                        scene.setParameter(wake - definitions.begin(), 0.f),
                    "Isolate water outside the fish");
        }
        for (int pixels : {8, 10, 16, 24}) {
            const auto fontAtlas = generateGlyphAtlas(font, pixels);
            const auto size = completeCells(780, 460, fontAtlas.cellWidth, fontAtlas.cellHeight);
            require(scene.replaceAtlas(fontAtlas, size), "Change water font size");
            require(scene.generate(size, 0), "Generate still water");
            const auto first = readIndices(scene.grid());
            require(scene.generate(size, 2.5), "Animate water");
            const auto later = readIndices(scene.grid());
            // activeSeconds stays fixed so the fish itself cannot contribute to the delta.
            std::size_t shifted = 0;
            for (size_t i = 0; i < first.size(); ++i)
                shifted += first[i] != later[i];
            std::cout << package.id << " at " << pixels << " px: " << shifted << " of " << first.size()
                      << " cells animated (fish held still)\n";
            require(shifted >= first.size() / 20, "Dark water flattened to a single glyph after font change");

            InteractionFrame input;
            input.count = 1;
            input.waves = {size.columns * fontAtlas.cellWidth * .5f, size.rows * fontAtlas.cellHeight * .5f,
                           .35f, .36f}; // Same gain as a motion ripple.
            require(scene.generate(size, 2.5, input), "Generate a weak ripple");
            const auto disturbed = readIndices(scene.grid());
            std::size_t changed = 0;
            for (std::size_t i = 0; i < later.size(); ++i)
                changed += later[i] != disturbed[i];
            require(changed >= later.size() / 25, "Weak ripple disappeared after font change");
        }
    }
}

void verifyAgents(const GlyphAtlas& atlas)
{
    const auto package = readPackage(defaultScenes() / "koi-pond");
    const GridSize size{156, 100};
    const auto view = AgentView::fit(size.columns * atlas.cellWidth, size.rows * atlas.cellHeight);
    FlowScene scene;
    require(scene.initialize(atlas, 1, package) && scene.agents(), "Koi package initialization");
    auto parameter = [&](std::string_view id) {
        const auto& params = scene.active().parameters;
        const auto found = std::ranges::find(params, id, &Parameter::id);
        require(found != params.end(), "Missing Koi parameter");
        return static_cast<size_t>(found - params.begin());
    };
    const auto count = parameter("fish_count");
    require(!scene.setParameter(count, 25) && !scene.setParameter(count, true) &&
                scene.setParameter(count, 1),
            "Agent count validation");
    require(scene.setParameter(parameter("water_intensity"), 0.f) &&
                scene.setParameter(parameter("wake_strength"), 0.f),
            "Render parameter update");
    require(scene.generate(size, 0, {}, {}, 0), "Initial koi");
    const auto single = readIndices(scene.grid());
    const auto pose = scene.agents()->frame().pose;
    auto pixel = [&](float along, float side) {
        const float x = view.origin.x + view.pixelsPerUnit * (pose[0] + along * pose[2] - side * pose[3]);
        const float y = view.origin.y + view.pixelsPerUnit * (pose[1] + along * pose[3] + side * pose[2]);
        const int row = std::clamp(static_cast<int>(y / atlas.cellHeight), 0, size.rows - 1);
        const int column = std::clamp(static_cast<int>(x / atlas.cellWidth), 0, size.columns - 1);
        return static_cast<size_t>(row) * size.columns + column;
    };
    require(single[pixel(.065f, 0)] != 0 && single[pixel(0, .12f)] == 0, "Fish center or orientation");
    require(std::ranges::count_if(single, [](auto index) { return index != 0; }) > 30,
            "Fish coverage too small");
    require(scene.setParameter(count, 8) && scene.generate(size, 0, {}, {}, 0), "Eight koi");
    const auto school = readIndices(scene.grid());
    require(school != single && scene.agents()->state().size() == 8, "Multiple fish not drawn");

    InteractionFrame ripple;
    ripple.count = 1;
    ripple.waves = {view.origin.x + view.pixelsPerUnit * .77f, view.origin.y + view.pixelsPerUnit * .62f,
                    .25f, 2.f};
    require(scene.generate(size, 0, ripple, {}, 0), "Koi composed with ripple");
    require(readIndices(scene.grid()) != school, "Ripple did not change pond cells");
    require(scene.generate(size, .07, {}, {}, .07) && readIndices(scene.grid()) != school,
            "Fish did not animate");
    const auto frozen = scene.agents()->frame();
    require(scene.generate(size, .07, {}, {}, .07) && scene.agents()->frame().pose == frozen.pose,
            "Paused koi drifted");

    std::string pattern = (fs::current_path() / "koi-test-XXXXXX").string();
    require(mkdtemp(pattern.data()), "Create test scene package");
    struct Cleanup {
        fs::path path;
        ~Cleanup()
        {
            std::error_code ec;
            fs::remove_all(path, ec);
        }
    } tmp{pattern};
    fs::copy(package.directory, tmp.path / "koi-pond", fs::copy_options::recursive);
    const auto fixture = readPackage(tmp.path / "koi-pond");
    const auto shader = fixture.directory / fixture.entry;
    std::ofstream(shader) << "#include \"fish.glsl\"\nfloat scene(vec2 p){"
                             "vec2 center=vec2(0.53,0.36)*gridSize*cellPixels;"
                             "return koi((p-center)/100.0,vec4(t,1.0,0.3,0.1));}";
    require(scene.activate(fixture, true) && scene.agents()->frame().pose == frozen.pose,
            "Reload lost agent state");
    require(scene.generate(size, 0, {}, {}, .07), "Generate tail fixture");
    const auto tail = readIndices(scene.grid());
    require(scene.generate(size, 1.8, {}, {}, .07) && readIndices(scene.grid()) != tail,
            "Fixed-position fish shape did not bend");
    const auto bent = readIndices(scene.grid());
    std::ofstream(shader) << "float scene(vec2 p){invalid GLSL}";
    require(!scene.activate(fixture, true) && scene.agents()->frame().pose == frozen.pose &&
                scene.generate(size, 1.8, {}, {}, .07) && readIndices(scene.grid()) == bent,
            "Failed reload changed displayed program or simulation");

    require(scene.activate(readPackage(defaultScenes() / "water"), false) && !scene.agents() &&
                scene.generate(size, 0),
            "Stateless Water after koi");
    require(scene.activate(package, false) && scene.generate(size, 0) &&
                scene.agents()->frame().pose != frozen.pose,
            "Selecting koi did not reinitialize");
}

void verifyOutputTargets(const GlyphAtlas& atlas, const char* font)
{
    FlowScene scene;
    FlowScene::Target first, second;
    const GridSize size{110, 66};
    require(scene.initialize(atlas, 1, readPackage(defaultScenes() / "koi-pond")), "Shared scene initialization");
    require(scene.generate(first, size, 0, {}, {}, 0) && scene.generate(second, size, 0, {}, {}, 0),
            "Generate independent targets");
    const auto initial = readIndices(first.grid());
    require(first.grid().name != second.grid().name && readIndices(second.grid()) == initial,
            "Targets share grid storage or initialization diverged");
    require(scene.generate(first, size, 0, {}, {}, 1.5) && readIndices(first.grid()) != initial &&
                scene.generate(second, size, 0, {}, {}, 0) && readIndices(second.grid()) == initial,
            "Rendering one target advanced the other target's simulation");

    const auto fontCandidate = generateGlyphAtlas(font, 18);
    const GridSize firstSize{150, 80}, secondSize{90, 55};
    const auto before = first.grid().name;
    const FlowScene::AtlasTarget invalid[]{{first, firstSize}, {second, {std::numeric_limits<int>::max(), 90}}};
    require(!scene.replaceAtlasForTargets(fontCandidate, invalid) && first.grid().name == before &&
                readIndices(second.grid()) == initial,
            "Failed atlas preparation changed an existing target");
    const FlowScene::AtlasTarget valid[]{{first, firstSize}, {second, secondSize}};
    require(scene.replaceAtlasForTargets(fontCandidate, valid) &&
                scene.generate(first, firstSize, 0, {}, {}, 1.5) &&
                scene.generate(second, secondSize, 0, {}, {}, 0) &&
                readIndices(first.grid()).size() == *gridByteCount(firstSize) &&
                readIndices(second.grid()).size() == *gridByteCount(secondSize),
            "Font replacement did not update both targets");
}

void verifyRuntime(const GlyphAtlas& atlas, const char* font)
{
    FlowScene scene;
    AnimationSettings settings;
    RuntimeControl runtime(scene, settings, {});
    runtime.initialize(atlas);
    runtime.font = font;
    runtime.fontSize = 24;
    runtime.width = 320;
    runtime.height = 240;
    runtime.grid = completeCells(320, 240, atlas.cellWidth, atlas.cellHeight);
    auto call = [&](const char* name, Json::Value args = ipc::object({})) {
        return runtime.request(ipc::object({{"id", "fixture"}, {"command", name}, {"args", args}}));
    };
    const auto before = call("get-state")["result"];
    require(before["scene"]["id"] == "flow" && before["font"]["cellWidth"].asInt() == atlas.cellWidth &&
            before["grid"]["columns"].asInt() == runtime.grid.columns, "Initial runtime snapshot");
    require(!call("set-scene", ipc::object({{"id", "missing"}}))["ok"].asBool() &&
            call("get-state")["result"] == before, "Rejected scene changed state");
    require(call("set-scene", ipc::object({{"id", "orbit"}}))["ok"].asBool(), "Runtime scene switch");
    require(call("pause")["ok"].asBool() &&
            call("set-parameter", ipc::object({{"id", "reverse"}, {"value", true}}))["ok"].asBool(),
            "Runtime boolean edit while paused");
    require(!call("set-parameter", ipc::object({{"id", "bands"}, {"value", 50}}))["ok"].asBool(),
            "Out-of-range runtime parameter");
    const auto after = call("get-state")["result"];
    require(after["paused"].asBool() && after["parameters"][0]["value"].asInt() == 8 &&
            after["parameters"][1]["value"].asBool() && before["scene"]["id"] == "flow",
            "Typed parameters and independent snapshots");
    runtime.sampleSeconds = 6;
    const double phase = runtime.sceneTime(6);
    require(call("set-speed", ipc::object({{"value", .8}}))["ok"].asBool() &&
            std::abs(runtime.sceneTime(6) - phase) < 1e-8 &&
            std::abs(runtime.sceneTime(7) - phase - .8) < 1e-8, "Speed change jumps in time");
    require(call("set-fps", ipc::object({{"value", 60}}))["ok"].asBool() && runtime.fps == 60,
            "Runtime target FPS");
    require(call("set-scene", ipc::object({{"id", "koi-pond"}}))["ok"].asBool(), "Load koi for font swap");
    require(call("set-parameter", ipc::object({{"id", "fish_count"}, {"value", 16}}))["ok"].asBool(),
            "Select agent count");
    require(!call("set-parameter", ipc::object({{"id", "fish_count"}, {"value", 4}, {"scene", "flow"}}))["ok"]
                 .asBool(),
            "Stale Studio edit was accepted");
    runtime.interaction.config.enabled[Movement] = false;
    require(scene.generate(runtime.grid, phase, {}, {}, 6), "Generate original font grid");
    const auto original = readIndices(scene.grid());
    const auto originalTexture = scene.grid().name;
    const auto* agents = scene.agents();
    const auto pose = agents->frame().pose;
    require(!call("set-parameter", ipc::object({{"id", "fish_count"}, {"value", 4}, {"scene", "koi-pond"},
                                                {"revision", before["sceneRevision"]}}))["ok"].asBool(),
            "A previous activation of the same scene was accepted");
    const auto beforeFont = call("get-state")["result"];
    const double beforeFontTime = runtime.sceneTime(6);
    require(!call("set-font-size", ipc::object({{"value", 257}}))["ok"].asBool() &&
                !call("set-font", ipc::object({{"value", "/nonexistent/ascii-engine-test.ttf"}}))["ok"]
                     .asBool() &&
                call("get-state")["result"] == beforeFont && readIndices(scene.grid()) == original,
            "Rejected font disturbed working render state");
    require(!scene.replaceAtlas(atlas, {runtime.glyphRenderer().maxTextureSize() + 1, 1}) &&
                scene.grid().name == originalTexture && readIndices(scene.grid()) == original,
            "Invalid target texture dimensions discarded the active grid");

    require(call("set-font-size", ipc::object({{"value", 16}}))["ok"].asBool() && runtime.fontSize == 16 &&
                runtime.cellWidth != atlas.cellWidth && scene.agents() == agents &&
                agents->frame().pose == pose && runtime.sceneTime(6) == beforeFontTime && runtime.paused &&
                !runtime.interaction.config.enabled[Movement] && std::get<int>(scene.parameter(0)) == 16 &&
                runtime.grid == completeCells(320, 240, runtime.cellWidth, runtime.cellHeight),
            "Font size transaction lost runtime state or geometry");
    require(scene.generate(runtime.grid, phase, {}, {}, 6) && scene.grid().name != originalTexture &&
                !readIndices(scene.grid()).empty(),
            "Rebuilt scene grid");

    std::string pattern = (fs::current_path() / "font-test-XXXXXX").string();
    require(mkdtemp(pattern.data()), "Create font test fixture");
    struct Cleanup {
        fs::path path;
        ~Cleanup()
        {
            std::error_code e;
            fs::remove_all(path, e);
        }
    } tmp{pattern};
    const auto copy = tmp.path / "copy.ttf";
    fs::copy_file(font, copy);
    require(call("set-font", ipc::object({{"value", copy.string()}}))["ok"].asBool() &&
                runtime.font == copy && scene.agents() == agents && agents->frame().pose == pose,
            "Font file transaction lost runtime state");
}

} // namespace

int main(int argc, char* argv[])
{
    try {
        require(argc == 2 && argv[1][0] != '\0', "Set ASCII_ENGINE_TEST_FONT to an installed monospace font");
        const auto atlas = generateGlyphAtlas(argv[1], 24);
        require(atlas.cellWidth > 1, "Use a font that produces a cell wider than one pixel at size 24");
        WaylandContext context;
        context.initialize();
        ReadbackTarget target;
        verifyAtlas(atlas, target);
        verifyGrid(atlas, target);
        verifyFlow(atlas, target);
        verifyRuntime(atlas, argv[1]);
        verifyAgents(atlas);
        verifyOutputTargets(atlas, argv[1]);
        verifyWaterAcrossFontSizes(argv[1]);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
