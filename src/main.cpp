#include <charconv>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <string_view>

#include "font/glyph_atlas.hpp"
#include "preview.hpp"
#include "project_info.hpp"

namespace {

int optionError(std::string_view message, std::string_view option)
{
    std::cerr << message << " '" << option << "'. See ascii-engine --help.\n";
    return EXIT_FAILURE;
}

int runAtlas(int argc, char* argv[], bool smokeTest)
{
    ascii_engine::AtlasOptions atlas{{}, ascii_engine::defaultFontPixels};
    bool sizeSeen = false;
    for (int i = 2; i < argc; i += 2) {
        const std::string_view key{argv[i]};
        if (key != "--font" && key != "--font-size") {
            return optionError("Unknown or conflicting atlas option", key);
        }
        if (i + 1 == argc || std::string_view{argv[i + 1]}.starts_with("--") || argv[i + 1][0] == '\0') {
            return optionError("Missing value for option", key);
        }
        const std::string_view value{argv[i + 1]};
        if (key == "--font") {
            if (!atlas.fontPath.empty()) {
                return optionError("Repeated option", key);
            }
            atlas.fontPath = value;
            continue;
        }

        if (sizeSeen) {
            return optionError("Repeated option", key);
        }
        sizeSeen = true;
        const auto end = value.data() + value.size();
        const auto [parsed, error] = std::from_chars(value.data(), end, atlas.fontPixels);
        if (error != std::errc{} || parsed != end || atlas.fontPixels < ascii_engine::minFontPixels ||
            atlas.fontPixels > ascii_engine::maxFontPixels) {
            std::cerr << "Invalid --font-size '" << value << "'. Expected an integer from "
                      << ascii_engine::minFontPixels << " to " << ascii_engine::maxFontPixels << ".\n";
            return EXIT_FAILURE;
        }
    }
    if (atlas.fontPath.empty()) {
        return optionError("Missing required option", "--font");
    }

    try {
        return ascii_engine::runPreview(smokeTest, &atlas);
    } catch (const std::exception& error) {
        std::cerr << "Atlas preview failed: " << error.what() << '\n';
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
        return runAtlas(argc, argv, option == "--atlas-smoke-test");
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
                     "       ascii-engine --atlas-preview --font PATH [--font-size PIXELS]\n"
                     "       ascii-engine --atlas-smoke-test --font PATH [--font-size PIXELS]\n"
                     "  (no options)      Open the interactive Wayland preview.\n"
                     "  --help            Show this help.\n"
                     "  --version         Show the program version.\n"
                     "  --smoke-test      Open the preview, present one frame, and exit.\n"
                     "  --atlas-preview   Display the printable ASCII glyph atlas.\n"
                     "  --atlas-smoke-test  Display the atlas for one frame and exit.\n"
                     "  --font-size       Pixel size for either atlas mode (default 24).\n";
        return EXIT_SUCCESS;
    }
    if (option == "--smoke-test") {
        return ascii_engine::runPreview(true);
    }

    return optionError("Unknown option", option);
}
