#include <charconv>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <optional>
#include <string_view>

#include "preview.hpp"
#include "project_info.hpp"

namespace {

using namespace ascii_engine;

int optionError(std::string_view message, std::string_view option)
{
    std::cerr << message << " '" << option << "'. See ascii-engine --help.\n";
    return EXIT_FAILURE;
}

int runFontPreview(int argc, char* argv[], bool smokeTest, bool gridMode)
{
    PreviewOptions options{{}, gridMode ? defaultGridFontPixels : defaultFontPixels, {}};
    bool sizeSeen = false;
    std::optional<GridPattern> pattern;
    std::optional<RgbColor> foreground;
    std::optional<RgbColor> background;

    for (int i = 2; i < argc; i += 2) {
        const std::string_view key{argv[i]};
        const bool shared = key == "--font" || key == "--font-size";
        const bool gridOption = key == "--pattern" || key == "--foreground" || key == "--background";
        if (!shared && !(gridMode && gridOption)) {
            return optionError("Unknown or conflicting preview option", key);
        }
        if (i + 1 == argc || std::string_view{argv[i + 1]}.starts_with("--") || argv[i + 1][0] == '\0') {
            return optionError("Missing value for option", key);
        }
        const std::string_view value{argv[i + 1]};

        if (key == "--font") {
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
    if (gridMode) {
        GridOptions grid;
        grid.pattern = pattern.value_or(grid.pattern);
        grid.colors.foreground = foreground.value_or(grid.colors.foreground);
        grid.colors.background = background.value_or(grid.colors.background);
        options.grid = grid;
    }

    try {
        return runPreview(smokeTest, &options);
    } catch (const std::exception& error) {
        std::cerr << (gridMode ? "Grid" : "Atlas") << " preview failed: " << error.what() << '\n';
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
    if (option == "--atlas-preview" || option == "--atlas-smoke-test") {
        return runFontPreview(argc, argv, option == "--atlas-smoke-test", false);
    }
    if (option == "--grid-preview" || option == "--grid-smoke-test") {
        return runFontPreview(argc, argv, option == "--grid-smoke-test", true);
    }
    if (argc != 2) {
        return optionError("Unexpected extra argument", argv[2]);
    }
    if (option == "--version") {
        std::cout << ascii_engine::project_name << ' ' << ascii_engine::project_version << '\n';
        return EXIT_SUCCESS;
    }
    if (option == "--help") {
        std::cout << "Usage: ascii-engine [--help | --version | --smoke-test]\n"
                     "       ascii-engine --atlas-preview|--atlas-smoke-test --font PATH [--font-size PIXELS]\n"
                     "       ascii-engine --grid-preview|--grid-smoke-test --font PATH [--font-size PIXELS]\n"
                     "                    [--pattern mapping|wave] [--foreground RRGGBB] [--background RRGGBB]\n"
                     "  No options opens the plain Wayland preview.\n"
                     "  Smoke tests present one frame and exit.\n"
                     "  Font size defaults to 24 for the atlas and 16 for the grid.\n"
                     "  The grid defaults to wave with foreground EBEBEB and background 141414.\n";
        return EXIT_SUCCESS;
    }
    if (option == "--smoke-test") {
        return ascii_engine::runPreview(true);
    }
    return optionError("Unknown option", option);
}
