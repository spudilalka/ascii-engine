#pragma once
#include "scene/agent_parameters.hpp"
#include <filesystem>
#include <map>
#include <variant>
#include <string>
#include <vector>

namespace ascii_engine {
namespace fs = std::filesystem;
struct Parameter {
    std::string id, label, description;
    Value initial;
    double low, high, step;
    bool accepts(Value value) const;
    Value adjust(Value value, int direction) const;
};
struct Package {
    fs::path directory, entry;
    std::string id, name, description;
    Preset interaction;
    std::optional<fs::path> preview;
    std::vector<fs::path> assets;
    float defaultScale = 1.0f;
    std::vector<Parameter> parameters;
    std::optional<AgentDeclaration> agents;
};
using Catalog = std::map<std::string, Package>;
fs::path defaultScenes();
Package readPackage(const fs::path& directory);
Catalog discover(const fs::path& root);
std::string shaderSource(const Package& package, std::vector<fs::path>* sourceFiles = nullptr);
} // namespace ascii_engine
