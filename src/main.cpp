#include <charconv>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <optional>
#include <string_view>
#include <vector>

#include "preview.hpp"
#include "wayland_wallpaper.hpp"
#include "control/protocol.hpp"
#include "scene/package.hpp"
#include "project_info.hpp"

namespace {

using namespace ascii_engine;

int optionError(std::string_view message, std::string_view option)
{
    std::cerr << message << " '" << option << "'. See ascii-engine --help.\n";
    return EXIT_FAILURE;
}

int runFontPreview(int argc, char* argv[], bool smokeTest, bool gridMode, bool sceneMode = false, bool wallpaper = false)
{
    PreviewOptions options{};
    options.fontPixels = gridMode || sceneMode ? defaultGridFontPixels : defaultFontPixels;
    std::optional<int> fps;
    std::optional<float> speed;
    std::optional<float> scale;
    InteractionConfig interaction;
    std::string sceneId, sceneDir, ipcInstance;
    std::vector<std::string> outputs;
    std::optional<WallpaperInput> input;
    bool explicitInteraction = false;
    bool sizeSeen = false;
    std::optional<GridPattern> pattern;
    std::optional<RgbColor> foreground;
    std::optional<RgbColor> background;

    for (int i = 2; i < argc; i += 2) {
        const std::string_view key{argv[i]};
        const bool shared = key == "--font" || key == "--font-size";
        const bool gridOption = key == "--pattern" || key == "--foreground" || key == "--background";
        const bool sceneOption = key == "--fps" || (!smokeTest && (key == "--speed" || key == "--scale" ||
                                key == "--foreground" || key == "--background"));
        const bool interactionOption = sceneMode && !smokeTest && isInteractionOption(key);
        bool packageOption = sceneMode && (key == "--scene" || key == "--scene-dir" || (!smokeTest && key == "--ipc"));
        const bool outputOption = wallpaper && key == "--output";
        const bool inputOption = wallpaper && key == "--wallpaper-input";
        if (!inputOption && !outputOption && !packageOption && !interactionOption && !shared && !(gridMode && gridOption) &&
            !(sceneMode && sceneOption)) {
            return optionError("Unknown or conflicting preview option", key);
        }
        if (i + 1 == argc || std::string_view{argv[i + 1]}.starts_with("--") || argv[i + 1][0] == '\0') {
            return optionError("Missing value for option", key);
        }
        const std::string_view value{argv[i + 1]};

        if (inputOption) {
            if (input)
                return optionError("Repeated option", key);
            input = parseWallpaperInput(value);
            if (!input)
                return optionError("Expected none, surface or hyprland", value);
        } else if (outputOption) {
            outputs.emplace_back(value);
        } else if (packageOption) {
            auto& dest = key == "--scene" ? sceneId : key == "--scene-dir" ? sceneDir : ipcInstance;
            if(!dest.empty())return optionError("Repeated option",key);
            dest=value;
        } else if (interactionOption) {
            if (key == "--interaction")
                explicitInteraction = true;
            for (int previous = 2; previous < i; previous += 2)
                if (argv[previous] == key)
                    return optionError("Repeated option", key);
            if (!setInteractionOption(interaction, key, value))
                return optionError("Invalid interaction option value", value);
        } else if (key == "--font") {
            if (!options.fontPath.empty()) {
                return optionError("Repeated option", key);
            }
            options.fontPath = value;
        } else if (key == "--font-size") {
            if (sizeSeen) {
                return optionError("Repeated option", key);
            }
            sizeSeen = true;
            const auto end = value.data() + value.size();
            const auto [parsed, error] = std::from_chars(value.data(), end, options.fontPixels);
            if (error != std::errc{} || parsed != end || options.fontPixels < minFontPixels ||
                options.fontPixels > maxFontPixels) {
                std::cerr << "Invalid --font-size '" << value << "'. Expected an integer from "
                          << minFontPixels << " to " << maxFontPixels << ".\n";
                return EXIT_FAILURE;
            }
        } else if (key == "--fps") {
            if (fps) {
                return optionError("Repeated option", key);
            }
            fps = parseFps(value);
            if (!fps) {
                return optionError("Expected integer FPS from 1 to 120, got", value);
            }
        } else if (key == "--speed" || key == "--scale") {
            auto& parameter = key == "--speed" ? speed : scale;
            if (parameter) {
                return optionError("Repeated option", key);
            }
            parameter = key == "--speed" ? parseSpeed(value) : parseScale(value);
            if (!parameter) {
                return optionError(key == "--speed" ? "Expected speed from 0.01 to 8, got" :
                                   "Expected scale from 0.125 to 8, got", value);
            }
        } else if (key == "--pattern") {
            if (pattern) {
                return optionError("Repeated option", key);
            }
            if (value == "mapping") {
                pattern = GridPattern::Mapping;
            } else if (value == "wave") {
                pattern = GridPattern::Wave;
            } else {
                return optionError("Expected mapping or wave, got", value);
            }
        } else {
            auto& color = key == "--foreground" ? foreground : background;
            if (color) {
                return optionError("Repeated option", key);
            }
            color = parseRgbColor(value);
            if (!color) {
                return optionError("Expected six hexadecimal RRGGBB digits, got", value);
            }
        }
    }
    if (options.fontPath.empty()) {
        return optionError("Missing required option", "--font");
    }
    if (sceneMode) {
        auto& settings = options.scene.emplace();
        settings.sceneId = sceneId;
        settings.ipcInstance = ipcInstance;
        settings.sceneDirectory = sceneDir;
        settings.explicitInteraction = explicitInteraction;
        settings.interaction = interaction;
        settings.fps = fps.value_or(settings.fps);
        settings.speed = speed.value_or(settings.speed);
        settings.scale = scale.value_or(settings.scale);
        options.sceneColors.foreground = foreground.value_or(options.sceneColors.foreground);
        options.sceneColors.background = background.value_or(options.sceneColors.background);
    }
    if (gridMode) {
        GridOptions grid;
        grid.pattern = pattern.value_or(grid.pattern);
        grid.colors.foreground = foreground.value_or(grid.colors.foreground);
        grid.colors.background = background.value_or(grid.colors.background);
        options.grid = grid;
    }

    try {
        if (wallpaper) return runWallpaper(options, outputs, input.value_or(WallpaperInput::None));
        return runPreview(smokeTest, &options);
    } catch (const std::exception& error) {
        std::cerr << (wallpaper ? "Wallpaper" : sceneMode ? "Scene preview" : gridMode ? "Grid preview" : "Atlas preview") << " failed: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}

} // namespace

int main(int argc, char* argv[])
{
    if (argc == 1) {
        return ascii_engine::runPreview(false);
    }

    const std::string_view option{argv[1]};
    if (option == "--ctl") return ascii_engine::ipc::runClient(argc, argv);
    if (option == "--atlas-preview" || option == "--atlas-smoke-test") {
        return runFontPreview(argc, argv, option == "--atlas-smoke-test", false);
    }
    if (option == "--wallpaper")
        return runFontPreview(argc, argv, false, false, true, true);
    if (option == "--list-outputs") {
        if (argc != 2) return optionError("Unexpected extra argument", argv[2]);
        try { return listWaylandOutputs(); }
        catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            return EXIT_FAILURE;
        }
    }
    if (option == "--scene-preview" || option == "--scene-smoke-test") {
        return runFontPreview(argc, argv, option == "--scene-smoke-test", false, true);
    }
    if (option == "--grid-preview" || option == "--grid-smoke-test") {
        return runFontPreview(argc, argv, option == "--grid-smoke-test", true);
    }
    if (option == "--list-scenes") {
        if(argc!=2 && !(argc==4 && std::string_view(argv[2])=="--scene-dir"))
            return optionError("Expected --list-scenes [--scene-dir PATH]", option);
        try{
            const auto scenes = discover(argc == 4 ? fs::path(argv[3]) : defaultScenes());
            for (const auto& [id, p] : scenes)
                std::cout << id << "  " << p.name << "  " << p.description << '\n';
            return scenes.empty() ? EXIT_FAILURE : EXIT_SUCCESS;
        } catch (const std::exception& e) {
            std::cerr << e.what() << '\n';
            return EXIT_FAILURE;
        }
    }
    if (argc != 2) {
        return optionError("Unexpected extra argument", argv[2]);
    }
    if (option == "--version") {
        std::cout << ascii_engine::project_name << ' ' << ascii_engine::project_version << '\n';
        return EXIT_SUCCESS;
    }
    if (option == "--help") {
        std::cout
            << "Usage: ascii-engine [--help | --version | --smoke-test]\n"
               "       ascii-engine --atlas-preview|--atlas-smoke-test --font PATH [--font-size PIXELS]\n"
               "       ascii-engine --grid-preview|--grid-smoke-test --font PATH [--font-size PIXELS]\n"
               "                    [--pattern mapping|wave] [--foreground RRGGBB] [--background RRGGBB]\n"
               "       ascii-engine --scene-preview --font PATH [--font-size PIXELS] [--fps FPS]\n"
               "                    [--speed SPEED] [--scale SCALE] [--foreground RRGGBB] [--background "
               "RRGGBB]\n"
               "       ascii-engine --scene-smoke-test --font PATH [--font-size PIXELS] [--fps FPS]\n"
               "       ascii-engine --list-outputs\n"
               "       ascii-engine --wallpaper [--output NAME ... | --output all] --font PATH [scene preview options]\n"
               "                    [--wallpaper-input none|surface|hyprland]\n"
               "       ascii-engine --ctl [--instance NAME] COMMAND [ARGS]\n"
               "  Add --ipc NAME to a scene preview or wallpaper to enable local control.\n"
               "  --list-scenes [--scene-dir PATH]; scene preview accepts --scene ID and --scene-dir "
               "PATH.\n"
               "  PgUp/PgDn switch, F5 reloads, F6 rescans; Tab selects a parameter, -/= adjusts, Home "
               "resets.\n"
               "  --interaction none|water|flow; 0/1/2 switch presets. H/M/C/B/R toggle "
               "hover/move/click/hold/release.\n"
               "  --hover|--move|--click|--hold|--release on|off; --mouse-radius, --mouse-strength,\n"
               "  --ripple-speed, --ripple-strength, --ripple-wavelength, --ripple-width, "
               "--ripple-damping,\n"
               "  --motion-distance, --motion-interval and --hold-interval accept numeric values.\n"
               "  Space pauses/resumes the flow scene. Escape closes the preview.\n"
               "  No options opens the plain Wayland preview.\n"
               "  Smoke tests exit after one frame, or three for the animated scene.\n"
               "  Font size defaults to 24 for the atlas and 16 for grid and scene previews.\n"
               "  Flow defaults: 30 FPS (1-120), speed 0.5 (0.01-8), scale 1 (0.125-8).\n"
               "  The grid defaults to wave with foreground EBEBEB and background 141414.\n";
        return EXIT_SUCCESS;
    }
    if (option == "--smoke-test") {
        return ascii_engine::runPreview(true);
    }
    return optionError("Unknown option", option);
}
