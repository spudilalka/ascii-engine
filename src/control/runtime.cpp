#include "control/runtime.hpp"
#include "project_info.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace ascii_engine {
namespace {
using ipc::object;
constexpr std::array triggers{"hover", "move", "click", "hold", "release"};
struct ControlError : std::runtime_error {
    const char* code;
    ControlError(const char* kind, const char* message) : std::runtime_error(message), code(kind) {}
};
void require(bool valid, const char* message)
{
    if (!valid)
        throw ControlError("invalid_args", message);
}
std::string string(const Json::Value& value)
{
    require(value.isString(), "Expected a string argument");
    return value.asString();
}
double number(const Json::Value& value)
{
    require(value.isNumeric() && std::isfinite(value.asDouble()), "Expected a finite number");
    return value.asDouble();
}
std::string profileName(Preset preset)
{
    switch (preset) {
    case Preset::Flow:
        return "flow";
    case Preset::Water:
        return "water";
    default:
        return "none";
    }
}
Json::Value metadata(const Package& scene)
{
    return object({{"id", scene.id},
                   {"name", scene.name},
                   {"description", scene.description},
                   {"interaction", profileName(scene.interaction)},
                   {"simulation", scene.agents ? Json::Value("swarm-v1") : Json::Value{}},
                   {"preview", scene.preview ? Json::Value(scene.preview->string()) : Json::Value{}}});
}
Json::Value jsonValue(Value value)
{
    return std::visit([](auto v) { return Json::Value(v); }, value);
}
std::string hex(RgbColor color)
{
    return std::format("{:02X}{:02X}{:02X}", color.red, color.green, color.blue);
}
Json::Value surface(const RuntimeOutput& output)
{
    return object({{"width", output.logicalWidth}, {"height", output.logicalHeight},
                   {"bufferScale", output.scale > 0 ? Json::Value(output.scale) : Json::Value{}}});
}
Json::Value framebuffer(int width, int height)
{
    return object({{"width", width}, {"height", height}});
}
Json::Value gridSize(GridSize grid)
{
    return object({{"columns", grid.columns}, {"rows", grid.rows}});
}
} // namespace

RuntimeControl::RuntimeControl(FlowScene& render, const AnimationSettings& settings, GridColors palette)
    : scene(render),
      root(settings.sceneDirectory.empty() ? defaultScenes() : fs::path(settings.sceneDirectory)),
      catalog(discover(root)), interaction(settings.interaction), colors(palette), fps(settings.fps),
      speed(settings.speed), settings_(settings)
{
}
void RuntimeControl::initialize(const GlyphAtlas& atlas)
{
    auto id = settings_.sceneId;
    if (id.empty())
        id = interaction.config.preset == Preset::Water ? "water" : "flow";
    if (settings_.explicitInteraction || settings_.sceneId.empty())
        override_ = interaction.config.preset;
    const auto found = catalog.find(id);
    if (found == catalog.end())
        throw ControlError("not_found", "Initial scene unavailable");
    renderer_ = std::make_unique<AsciiGridRenderer>();
    if (!renderer_->initialize(atlas) || !scene.initialize(atlas, settings_.scale, found->second))
        throw ControlError("scene_failed", "Could not initialize scene");
    interaction.switchPreset(override_.value_or(scene.active().interaction));
    cellWidth = atlas.cellWidth;
    cellHeight = atlas.cellHeight;
}

void RuntimeControl::replaceFont(std::string path, int pixels, std::span<const RuntimeOutput> outputs)
{
    require(pixels >= minFontPixels && pixels <= maxFontPixels, "Font size must be in [1, 256]");
    require(!path.empty() && path.find('\0') == std::string::npos && fs::path(path).is_absolute(),
            "Font path must be absolute");
    if (path == font && pixels == fontSize)
        return;

    std::unique_ptr<AsciiGridRenderer> candidate;
    GlyphAtlas atlas;
    try {
        if (!fs::is_regular_file(path))
            throw ControlError("font_failed", "Font path does not name a regular file");
        atlas = generateGlyphAtlas(path, pixels);
        candidate = std::make_unique<AsciiGridRenderer>();
        if (!candidate->initialize(atlas))
            throw ControlError("font_failed", "Could not prepare the glyph renderer");
    } catch (const ControlError&) {
        throw;
    } catch (const std::exception& error) {
        throw ControlError("font_failed", error.what());
    }
    const auto nextGrid = completeCells(width, height, atlas.cellWidth, atlas.cellHeight);
    bool prepared;
    if (backend == "sdl-preview") {
        prepared = scene.replaceAtlas(atlas, nextGrid);
    } else {
        std::vector<FlowScene::AtlasTarget> targets;
        targets.reserve(outputs.size());
        for (const auto& output : outputs) {
            if (output.target)
                targets.push_back({*output.target, completeCells(output.width, output.height,
                                                                atlas.cellWidth, atlas.cellHeight)});
        }
        prepared = scene.replaceAtlasForTargets(atlas, targets);
    }
    if (!prepared)
        throw ControlError("font_failed", "Could not prepare the dependent scene grids");

    renderer_ = std::move(candidate);
    font = std::move(path);
    fontSize = pixels;
    cellWidth = atlas.cellWidth;
    cellHeight = atlas.cellHeight;
    grid = nextGrid;
    ++fontRevision;
    ++redrawRevision;
}

void RuntimeControl::activate(const Package& target, bool reload, std::optional<Preset> profile)
{
    const auto start = FrameSchedule::Clock::now();
    if (!scene.activate(target, reload))
        throw ControlError("scene_failed",
                           "Scene preparation failed. Previous scene retained; see engine diagnostics");
    ++sceneRevision_;
    selected_ = 0;
    override_ = profile;
    const auto desired = profile.value_or(scene.active().interaction);
    if (!reload || desired != interaction.config.preset) {
        interaction.switchPreset(desired);
        ++inputRevision;
    }
    ++redrawRevision;
    if (reload)
        std::cout << "Reloaded " << scene.active().id << " in ";
    else
        std::cout << "Switched to " << scene.active().id << " in ";
    std::cout << std::chrono::duration<double, std::milli>(FrameSchedule::Clock::now() - start).count()
              << " ms" << std::endl;
}
void RuntimeControl::select(std::string_view id, std::optional<Preset> profile)
{
    auto it = catalog.find(std::string(id));
    if (it == catalog.end())
        throw ControlError("not_found", "Requested scene unavailable");
    activate(it->second, false, profile);
}
void RuntimeControl::cycle(bool next)
{
    if (catalog.empty())
        return;
    const auto& id = scene.active().id;
    auto it = next ? catalog.upper_bound(id) : catalog.lower_bound(id);
    if (next) {
        if (it == catalog.end())
            it = catalog.begin();
    } else {
        if (it == catalog.begin())
            it = catalog.end();
        --it;
    }
    activate(it->second, false, {});
}
void RuntimeControl::reload() { activate(scene.active(), true, override_); }
void RuntimeControl::rescan()
{
    try {
        catalog = discover(root);
        std::cout << "Discovered " << catalog.size() << " scenes\n";
    } catch (const fs::filesystem_error&) {
        throw ControlError("scan_failed", "Cannot scan scene directory");
    }
}
void RuntimeControl::chooseParameter()
{
    const auto& params = scene.active().parameters;
    if (params.empty())
        return;
    selected_ = (selected_ + 1) % params.size();
    std::cout << "Parameter: " << params[selected_].label << '\n';
}
void RuntimeControl::adjustParameter(int direction)
{
    scene.adjustParameter(selected_, direction);
    ++redrawRevision;
}
void RuntimeControl::resetParameters()
{
    scene.resetParameters();
    ++redrawRevision;
}
void RuntimeControl::toggleTrigger(size_t index)
{
    setInteraction(triggers[index], !interaction.config.enabled[index]);
}
void RuntimeControl::setPaused(bool pause) { paused = pause; }
double RuntimeControl::sceneTime(double activeSeconds) const
{
    return phaseOffset_ + activeSeconds * speed;
}

void RuntimeControl::setInteraction(std::string_view name, const Json::Value& value)
{
    if (name == "preset") {
        auto next = interaction.config;
        require(setInteractionOption(next, "--interaction", string(value)), "Expected none, flow or water");
        override_ = next.preset;
        if (next.preset != interaction.config.preset) {
            interaction.switchPreset(next.preset);
            ++inputRevision;
        }
    } else if (const auto it = std::ranges::find(triggers, name); it != triggers.end()) {
        require(value.isBool(), "Expected a boolean trigger argument");
        interaction.config.enabled[it - triggers.begin()] = value.asBool();
    } else {
        const std::string key = "--" + std::string(name);
        const auto options = interactionOptions();
        require(std::ranges::find(options, key, &InteractionOption::key) != options.end(),
                "Unknown interaction setting");
        require(setInteractionOption(interaction.config, key, std::format("{}", number(value))),
                "Interaction setting outside supported range");
    }
    ++redrawRevision;
}
Json::Value RuntimeControl::parameters() const
{
    Json::Value result(Json::arrayValue);
    size_t bytes{};
    for (const auto& param : scene.active().parameters) {
        constexpr const char* types[]{"bool", "int", "float"};
        auto item = object({{"id", param.id},
                            {"label", param.label},
                            {"description", param.description},
                            {"type", types[param.initial.index()]},
                            {"default", jsonValue(param.initial)},
                            {"value", jsonValue(scene.parameter(result.size()))}});
        if (!std::holds_alternative<bool>(param.initial)) {
            item["min"] = param.low;
            item["max"] = param.high;
            item["step"] = param.step;
        }
        bytes += ipc::encode(item).size();
        if (bytes > ipc::maxResponse)
            throw ControlError("too_large", "Parameter metadata exceeds reply limit");
        result.append(std::move(item));
    }
    return result;
}
Json::Value RuntimeControl::interactionState() const
{
    Json::Value enabled(Json::objectValue), settings(Json::objectValue);
    for (size_t i = 0; i < triggers.size(); ++i)
        enabled[triggers[i]] = interaction.config.enabled[i];
    Json::Value definitions(Json::arrayValue);
    for (const auto& field : interactionOptions()) {
        const std::string id(field.key.substr(2));
        settings[id] = interaction.config.*field.field;
        definitions.append(object({{"id", id},
                                   {"label", std::string(field.label)},
                                   {"type", "float"},
                                   {"default", InteractionConfig{}.*field.field},
                                   {"min", field.low},
                                   {"max", field.high},
                                   {"step", field.step}}));
    }
    return object({{"preset", profileName(interaction.config.preset)},
                   {"triggers", enabled},
                   {"settings", settings},
                   {"definitions", definitions}});
}
Json::Value RuntimeControl::sceneList() const
{
    Json::Value items(Json::arrayValue);
    size_t bytes{};
    for (const auto& [id, pkg] : catalog) {
        auto item = metadata(pkg);
        bytes += ipc::encode(item).size();
        if (bytes > ipc::maxResponse)
            throw ControlError("too_large", "Scene catalog exceeds reply limit");
        items.append(std::move(item));
    }
    return items;
}

Json::Value RuntimeControl::request(const Json::Value& request, std::span<const RuntimeOutput> outputs)
{
    const auto& id = request["id"];
    const auto command = request["command"].asString();
    const auto& args = request["args"];
    auto result = [&](Json::Value value) { return ipc::success(id, std::move(value)); };
    auto expect = [&](std::initializer_list<const char*> fields) {
        require(args.size() == fields.size(), "Unexpected or missing arguments");
        for (const char* key : fields)
            require(args.isMember(key), "Missing argument");
    };
    auto expectSceneEdit = [&](std::initializer_list<const char*> fields) {
        require(args.size() == fields.size() + args.isMember("scene") + args.isMember("revision"),
                "Unexpected or missing arguments");
        for (const char* key : fields)
            require(args.isMember(key), "Missing argument");
        if ((args.isMember("scene") && string(args["scene"]) != scene.active().id) ||
            (args.isMember("revision") && string(args["revision"]) != std::to_string(sceneRevision_)))
            throw ControlError("stale_scene", "The scene changed before the edit. Refresh and try again");
    };
    try {
        if (command == "ping") {
            expect({});
            return result("pong");
        }
        if (command == "get-version") {
            expect({});
            return result(object({{"engine", project_version}, {"protocol", ipc::version}}));
        }
        if (command == "list-scenes") {
            expect({});
            return result(sceneList());
        }
        if (command == "get-scene") {
            expect({});
            return result(metadata(scene.active()));
        }
        if (command == "get-parameters") {
            expect({});
            return result(parameters());
        }
        if (command == "get-interaction") {
            expect({});
            return result(interactionState());
        }
        if (command == "get-state") {
            expect({});
            Json::Value outputList(Json::arrayValue);
            const RuntimeOutput* primary{};
            for (const auto& output : outputs) {
                if (!primary && output.connected)
                    primary = &output;
                outputList.append(object({{"name", std::string(output.name)}, {"connected", output.connected},
                                          {"rendering", output.rendering}, {"surface", surface(output)},
                                          {"framebuffer", framebuffer(output.width, output.height)},
                                          {"grid", gridSize(output.grid)}}));
            }
            return result(object({{"scene", metadata(scene.active())},
                                  {"scenes", sceneList()},
                                  {"sceneRevision", std::to_string(sceneRevision_)},
                                  {"parameters", parameters()},
                                  {"interaction", interactionState()},
                                  {"fps", fps},
                                  {"speed", speed},
                                  {"paused", paused},
                                  {"foreground", hex(colors.foreground)},
                                  {"background", hex(colors.background)},
                                  {"font", object({{"path", font},
                                                   {"size", fontSize},
                                                   {"cellWidth", cellWidth},
                                                   {"cellHeight", cellHeight}})},
                                  {"backend", backend},
                                  {"output", primary ? Json::Value(std::string(primary->name)) : Json::Value{}},
                                  {"outputs", std::move(outputList)},
                                  {"surface", surface(primary ? *primary : RuntimeOutput{})},
                                  {"framebuffer", primary ? framebuffer(primary->width, primary->height)
                                                          : framebuffer(width, height)},
                                  {"grid", gridSize(primary ? primary->grid : grid)},
                                  {"capabilities", object({{"sceneSwitch", true},
                                                           {"shaderReload", true},
                                                           {"liveParameters", true},
                                                           {"runtimeFontSize", true},
                                                           {"runtimeFontFile", true},
                                                           {"interactionSettings", true}, {"pointerAvailable", pointerAvailable}})}}));
        }
        if (command == "set-scene") {
            expect({"id"});
            select(string(args["id"]));
        } else if (command == "rescan-scenes") {
            expect({});
            rescan();
            return result(sceneList());
        } else if (command == "reload") {
            expect({});
            reload();
        } else if (command == "reset-parameters") {
            expectSceneEdit({});
            resetParameters();
        } else if (command == "set-parameter") {
            expectSceneEdit({"id", "value"});
            const auto key = string(args["id"]);
            const auto& params = scene.active().parameters;
            const auto it = std::ranges::find(params, key, &Parameter::id);
            if (it == params.end())
                throw ControlError("not_found", "Unknown scene parameter");
            const auto& value = args["value"];
            Value typed;
            if (std::holds_alternative<bool>(it->initial)) {
                require(value.isBool(), "Expected a boolean parameter");
                typed = value.asBool();
            } else if (std::holds_alternative<int>(it->initial)) {
                require(value.type() == Json::intValue && value.isInt(), "Expected a 32-bit integer");
                typed = value.asInt();
            } else {
                const auto v = number(value);
                require(std::abs(v) <= std::numeric_limits<float>::max(), "Parameter outside float range");
                typed = static_cast<float>(v);
            }
            require(scene.setParameter(it - params.begin(), typed), "Parameter outside supported range");
            ++redrawRevision;
        } else if (command == "set-fps") {
            expect({"value"});
            const auto& value = args["value"];
            require(value.type() == Json::intValue && value.isInt() &&
                        parseFps(value.asString()).has_value(),
                    "Expected integer FPS in [1, 120]");
            fps = value.asInt();
        } else if (command == "set-speed") {
            expect({"value"});
            const auto v = number(args["value"]);
            require(v >= 0.01 && v <= 8, "Expected speed in [0.01, 8]");
            phaseOffset_ += sampleSeconds * (speed - v);
            speed = v;
        } else if (command == "set-font-size") {
            expect({"value"});
            const auto& value = args["value"];
            require(value.type() == Json::intValue && value.isInt(), "Expected an integer font size");
            replaceFont(fs::absolute(font).string(), value.asInt(), outputs);
        } else if (command == "set-font") {
            expect({"value"});
            replaceFont(string(args["value"]), fontSize, outputs);
        } else if (command == "set-foreground" || command == "set-background") {
            expect({"value"});
            const auto color = parseRgbColor(string(args["value"]));
            require(color.has_value(), "Expected six hexadecimal RGB digits");
            (command == "set-foreground" ? colors.foreground : colors.background) = *color;
            ++redrawRevision;
        } else if (command == "set-interaction") {
            expect({"name", "value"});
            setInteraction(string(args["name"]), args["value"]);
        } else if (command == "pause" || command == "resume") {
            expect({});
            setPaused(command == "pause");
        } else
            return ipc::failure(id, "unknown_command", "Unknown runtime command");
        return result(object({}));
    } catch (const ControlError& error) {
        return ipc::failure(id, error.code, error.what());
    }
}
} // namespace ascii_engine
