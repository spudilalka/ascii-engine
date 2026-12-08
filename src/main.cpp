#include <cstdlib>
#include <iostream>
#include <string_view>

#include "preview.hpp"
#include "project_info.hpp"

int main(int argc, char* argv[])
{
    if (argc == 1) {
        return ascii_engine::runPreview(false);
    }

    const std::string_view option{argv[1]};
    if (argc != 2) {
        std::cerr << "Expected at most one option. See ascii-engine --help.\n";
        return EXIT_FAILURE;
    }
    if (option == "--version") {
        std::cout << ascii_engine::project_name << ' ' << ascii_engine::project_version << '\n';
        return EXIT_SUCCESS;
    }
    if (option == "--help") {
        std::cout << "Usage: ascii-engine [--help | --version | --smoke-test]\n"
                     "  (no options)  Open the interactive Wayland preview.\n"
                     "  --help        Show this help.\n"
                     "  --version     Show the program version.\n"
                     "  --smoke-test  Open the preview, present one frame, and exit.\n";
        return EXIT_SUCCESS;
    }
    if (option == "--smoke-test") {
        return ascii_engine::runPreview(true);
    }

    std::cerr << "Unknown option '" << option << "'. See ascii-engine --help.\n";
    return EXIT_FAILURE;
}
