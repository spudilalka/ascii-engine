#include "scene/package.hpp"
#include <toml++/toml.hpp>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>
#include <regex>
#include <set>
#include <sstream>

namespace ascii_engine {
namespace {
void check(bool ok, const std::string& why)
{
    if (!ok)
        throw std::runtime_error(why);
}
fs::path resolve(const fs::path& root, const fs::path& ref)
{
    check(!ref.empty() && !ref.is_absolute(), "Expected a relative file: " + ref.string());
    auto path = root;
    check(!fs::is_symlink(root), "Symlink directory: " + root.string());
    for (const auto& part : ref) {
        check(part != "..", "Parent traversal: " + ref.string());
        path /= part;
        check(!fs::is_symlink(path), "Symlink reference: " + path.string());
    }
    check(fs::is_regular_file(path), "Missing regular file: " + path.string());
    return path.lexically_normal();
}
std::string contents(const fs::path& p)
{
    check(fs::file_size(p) <= 256 * 1024, "File exceeds 256 KiB: " + p.string());
    std::ifstream f(p);
    check(bool(f), "Cannot open " + p.string());
    std::ostringstream out;
    out << f.rdbuf();
    return out.str();
}
std::string field(const toml::table& table, const char* key)
{
    auto s = table[key].value_exact<std::string>();
    check(s && !s->empty(), std::string("Expected nonempty string: ") + key);
    return *s;
}
bool identifier(const std::string& id)
{
    static const std::regex pattern("[a-z][a-z0-9_]{0,47}");
    return std::regex_match(id, pattern) && id.find("__") == std::string::npos;
}
double numeric(const toml::node& node, bool integer)
{
    check(node.is_integer() || (!integer && node.is_floating_point()), "Invalid numeric parameter field");
    const double d = node.as_integer() ? double(node.as_integer()->get()) : node.as_floating_point()->get();
    check(std::isfinite(d), "Non-finite parameter");
    return d;
}
Parameter parameter(const toml::table& t)
{
    Parameter p{};
    p.id = field(t, "id");
    p.label = field(t, "label");
    p.description = t["description"].value_or(std::string{});
    check(identifier(p.id), "Invalid parameter id: " + p.id);
    const auto type = field(t, "type");
    auto def = t.get("default");
    check(def, "Missing default for " + p.id);
    if (type == "bool") {
        check(def->is_boolean() && !t.contains("min") && !t.contains("max") && !t.contains("step"),
              "Invalid bool definition");
        p.initial = def->as_boolean()->get();
        p.low = 0;
        p.high = 1;
        p.step = 1;
        return p;
    }
    const bool integer = type == "int";
    check(integer || type == "float", "Unsupported type " + type);
    const double limit =
        integer ? double(std::numeric_limits<int>::max()) : double(std::numeric_limits<float>::max());
    const double floor = integer ? double(std::numeric_limits<int>::min()) : -limit;
    auto get = [&](const char* key, double fallback) {
        auto n = t.get(key);
        return n ? numeric(*n, integer) : fallback;
    };
    p.low = get("min", floor);
    p.high = get("max", limit);
    p.step = get("step", integer ? 1 : .1);
    const double v = numeric(*def, integer);
    check(p.low >= floor && p.high <= limit && p.low <= v && v <= p.high && p.step > 0 && p.step <= limit,
          "Invalid range/default/step: " + p.id);
    if (integer)
        p.initial = int(v);
    else {
        p.initial = float(v);
        p.low = float(p.low);
        p.high = float(p.high);
        check(float(p.step) > 0, "Step underflow");
    }
    return p;
}
struct Expansion {
    std::set<fs::path> stack, done;
    std::ostringstream out;
    std::vector<fs::path> files;
    void append(const fs::path& root, const fs::path& ref)
    {
        auto file = resolve(root, ref);
        check(!stack.contains(file), "Circular include: " + file.string());
        if (done.contains(file))
            return;
        check(stack.size() < 12 && done.size() < 64, "Shader include limit exceeded");
        stack.insert(file);
        std::istringstream source(contents(file));
        std::string line;
        static const std::regex include(R"inc(^\s*#\s*include\s+"([^"]+)"\s*$)inc");
        static const std::regex directive(R"(^\s*#)");
        files.push_back(file);
        const int sourceId = static_cast<int>(files.size());
        out << "\n#line 1 " << sourceId << "\n";
        int n = 0;
        while (std::getline(source, line)) {
            ++n;
            std::smatch match;
            if (std::regex_match(line, match, include)) {
                std::string path = match[1];
                if (path.starts_with("shared/"))
                    append(ASCII_SHADER_ROOT, path.substr(7));
                else
                    append(root, ref.parent_path() / path);
                out << "\n#line " << n + 1 << " " << sourceId << "\n";
            } else {
                check(!std::regex_search(line, directive),
                      "Unsupported directive at " + file.string() + ":" + std::to_string(n));
                out << line << '\n';
            }
            check(out.tellp() < 1024 * 1024, "Expanded shader exceeds 1 MiB");
        }
        stack.erase(file);
        done.insert(file);
    }
};
} // namespace
fs::path defaultScenes() { return ASCII_SCENE_ROOT; }
bool Parameter::accepts(Value v) const
{
    if (v.index() != initial.index())
        return false;
    double x = std::visit([](auto n) { return double(n); }, v);
    return x >= low && x <= high;
}
Value Parameter::adjust(Value value, int direction) const
{
    return std::visit(
        [&](auto v) -> Value {
            using T = decltype(v);
            if constexpr (std::is_same_v<T, bool>)
                return !v;
            return T(std::clamp(double(v) + direction * step, low, high));
        },
        value);
}
Package readPackage(const fs::path& directory)
{
    Package p{};
    p.directory = fs::absolute(directory).lexically_normal();
    auto path = resolve(p.directory, "scene.toml");
    auto t = toml::parse(contents(path), path.string());
    check(t["schema"].value_exact<int64_t>() == 1, "Unsupported schema");
    p.id = field(t, "id");
    auto sceneId = p.id;
    std::ranges::replace(sceneId, '-', '_');
    check(identifier(sceneId), "Invalid scene ID");
    p.name = field(t, "name");
    p.description = field(t, "description");
    p.entry = field(t, "shader");
    resolve(p.directory, p.entry);
    if (auto scale = t.get("scale")) {
        const auto v = numeric(*scale, false);
        check(v >= 0.125 && v <= 8, "Invalid scene scale");
        p.defaultScale = float(v);
    }
    if (t.contains("preview"))
        p.preview = resolve(p.directory, field(t, "preview"));
    if (t.contains("assets")) {
        auto assets = t["assets"].as_array();
        check(assets && assets->size() <= 64, "Expected at most 64 assets");
        for (const auto& asset : *assets) {
            auto file = asset.value_exact<std::string>();
            check(file.has_value(), "Expected asset path");
            p.assets.push_back(resolve(p.directory, *file));
        }
    }
    const auto profile = field(t, "interaction");
    if (profile == "water")
        p.interaction = Preset::Water;
    else if (profile == "flow")
        p.interaction = Preset::Flow;
    else {
        check(profile == "none", "Unknown interaction profile");
        p.interaction = Preset::None;
    }
    auto params = t["parameters"].as_array();
    check(params && params->size() <= 32, "Expected parameters array (max 32)");
    std::set<std::string> ids;
    for (const auto& node : *params) {
        check(node.is_table(), "Expected parameter table");
        auto def = parameter(*node.as_table());
        check(ids.insert(def.id).second, "Duplicate parameter " + def.id);
        p.parameters.push_back(std::move(def));
    }
    if (const auto* node = t.get("simulation")) {
        const auto* sim = node->as_table();
        check(sim && field(*sim, "kind") == "swarm-v1", "Unknown simulation capability");
        const auto seed = (*sim)["seed"].value_exact<int64_t>();
        check(seed && *seed >= 0 && *seed <= UINT32_MAX, "Expected a 32-bit unsigned simulation seed");
        AgentDeclaration declaration{static_cast<uint32_t>(*seed), {}};
        declaration.parameters.fill(-1);
        if (const auto* bindings = sim->get("parameters")) {
            check(bindings->is_table(), "Expected simulation parameter bindings");
            for (const auto& [key, value] : *bindings->as_table()) {
                const auto input = std::ranges::find(agentInputs, key.str(), &AgentInputDefinition::id);
                check(input != agentInputs.end(), "Unknown simulation input: " + std::string(key.str()));
                const auto id = value.value_exact<std::string>();
                check(id.has_value(), "Expected a parameter ID for simulation binding");
                const auto param = std::ranges::find(p.parameters, *id, &Parameter::id);
                check(param != p.parameters.end(), "Missing bound parameter: " + *id);
                std::visit(
                    [&](auto member) {
                        using T = std::remove_reference_t<decltype(std::declval<AgentSettings>().*member)>;
                        check(std::holds_alternative<T>(param->initial), "Type mismatch for " + *id);
                        if constexpr (!std::is_same_v<T, bool>)
                            check(param->low >= static_cast<T>(input->min) &&
                                      param->high <= static_cast<T>(input->max),
                                  "Simulation parameter range exceeds capability limits: " + *id);
                    },
                    input->member);
                declaration.parameters[input - agentInputs.begin()] =
                    static_cast<int>(param - p.parameters.begin());
            }
        }
        p.agents = declaration;
    }
    return p;
}
Catalog discover(const fs::path& root)
{
    Catalog result;
    std::vector<fs::path> entries;
    for (auto& e : fs::directory_iterator(root))
        if (!e.is_symlink() && e.is_directory())
            entries.push_back(e.path());
    std::ranges::sort(entries);
    for (auto& dir : entries)
        try {
            auto p = readPackage(dir);
            if (!result.emplace(p.id, p).second)
                std::cerr << dir << ": duplicate ID " << p.id << " skipped\n";
        } catch (const std::exception& e) {
            std::cerr << dir << ": " << e.what() << '\n';
        }
    return result;
}
std::string shaderSource(const Package& p, std::vector<fs::path>* sourceFiles)
{
    Expansion e;
    e.out << "#version 300 es\nprecision highp float;\nprecision highp int;\n"
             "uniform vec2 cellPixels,gridSize; uniform float scale,t,activeTime;\n"
             "uniform vec4 cursor,impulses[16]; uniform vec3 waveParams; uniform int count;\n"
             "uniform vec4 lowDensityRamp;\n"
             "uniform uint lookup[64]; layout(location=0) out highp uint glyph;\n";
    for (const auto& def : p.parameters) {
        constexpr const char* types[] = {"bool", "int", "float"};
        e.out << "uniform " << types[def.initial.index()] << " param_" << def.id << ";\n";
    }
    if (p.agents)
        e.out << "uniform int agentCount; uniform vec3 agentView; uniform vec4 agentPose[" << maxAgents
              << "], agentStyle[" << maxAgents << "];\n";
    e.append(p.directory, p.entry);
    e.out << "\nvoid main(){float v=clamp(scene(gl_FragCoord.xy*cellPixels),0.0,1.0);"
             "glyph=lookup[int(floor(63.0*v+0.5))];}\n";
    if (sourceFiles)
        *sourceFiles = std::move(e.files);
    return e.out.str();
}
} // namespace ascii_engine
