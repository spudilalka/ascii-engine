#include "scene/flow_scene.hpp"
#include "render/gl_error.hpp"

#include <cmath>
#include <algorithm>
#include <iostream>

namespace ascii_engine {
struct FlowScene::GridStorage {
    explicit GridStorage(GridSize dimensions) : size(dimensions) {}
    ~GridStorage()
    {
        glDeleteFramebuffers(1, &framebuffer);
        glDeleteTextures(1, &texture);
    }
    GridSize size;
    GLuint framebuffer{}, texture{};
};

FlowScene::Target::Target() = default;
FlowScene::Target::~Target() = default;

GridTextureView FlowScene::Target::grid() const
{
    return {storage_ ? storage_->texture : 0, rendered_};
}

void FlowScene::Target::discardAgentInput()
{
    if (agents_)
        agents_->discardPending();
}

bool FlowScene::initialize(const GlyphAtlas& atlas, float scale, const Package& package)
{
    // Conservative accounting: charge a full vector for each lookup entry and scalar uniform.
    GLint vectors{};
    glGetIntegerv(GL_MAX_FRAGMENT_UNIFORM_VECTORS, &vectors);
    if (vectors < densityLevels + maxWaves + 10) {
        std::cerr << "Insufficient fragment uniform capacity: " << vectors << '\n';
        return false;
    }
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxSize_);
    lookup_ = makeDensityLookup(atlas);
    lowDensityRamp_ = makeLowDensityRamp(atlas, lookup_);
    cellWidth_ = atlas.cellWidth;
    cellHeight_ = atlas.cellHeight;
    scale_ = scale;
    return checkGlError("Initializing scene resources") && activate(package, false);
}

namespace {
void upload(GLint location, Value value)
{
    if (auto f = std::get_if<float>(&value))
        glUniform1f(location, *f);
    else
        glUniform1i(location, std::holds_alternative<bool>(value) ? int(std::get<bool>(value))
                                                                  : std::get<int>(value));
}
} // namespace
bool FlowScene::activate(const Package& requested, bool preserveValues)
{
    try {
        Package candidate = readPackage(requested.directory);
        if (candidate.id != requested.id)
            throw std::runtime_error("Scene ID changed; rescan the library");
        if (candidate.agents) {
            GLint vectors{};
            glGetIntegerv(GL_MAX_FRAGMENT_UNIFORM_VECTORS, &vectors);
            const auto required = densityLevels + maxWaves + 12 + 2 * maxAgents +
                                  static_cast<int>(candidate.parameters.size());
            if (vectors < required)
                throw std::runtime_error("Insufficient fragment uniforms for agents");
        }
        const bool keepAgents = preserveValues && candidate.id == active_.id && candidate.agents &&
                                active_.agents && candidate.agents->seed == active_.agents->seed;
        std::vector<fs::path> files;
        auto source = shaderSource(candidate, &files);
        auto next = std::make_unique<ShaderProgram>();
        if (!next->link(fullscreenTriangle, source.c_str(), candidate.directory.string())) {
            for (size_t i = 0; i < files.size(); ++i)
                std::cerr << "  source " << i + 1 << ": " << files[i] << '\n';
            return false;
        }
        next->bind();
        glUniform1uiv(next->uniform("lookup[0]"), densityLevels, lookup_.data());
        const auto lowDensityRamp = next->uniform("lowDensityRamp");
        glUniform4fv(lowDensityRamp, 1, lowDensityRamp_.data());
        glUniform2f(next->uniform("cellPixels"), cellWidth_, cellHeight_);
        glUniform1f(next->uniform("scale"), scale_ * candidate.defaultScale);
        const auto dimensions = next->uniform("gridSize");
        std::vector<Uniform> uniforms;
        for (const auto& def : candidate.parameters) {
            Value v = def.initial;
            if (preserveValues && candidate.id == active_.id) {
                for (size_t i = 0; i < values_.size(); ++i)
                    if (active_.parameters[i].id == def.id && def.accepts(values_[i].value))
                        v = values_[i].value;
            }
            const auto location = next->uniform(("param_" + def.id).c_str());
            upload(location, v);
            uniforms.push_back({location, v});
        }
        if (!checkGlError("Validating candidate uniforms") || !next->validate(candidate.id))
            return false;
        phase_ = next->uniform("t");
        lookupLocation_ = next->uniform("lookup[0]");
        lowDensityRampLocation_ = lowDensityRamp;
        cellPixels_ = next->uniform("cellPixels");
        activeTime_ = next->uniform("activeTime");
        dimensions_ = dimensions;
        cursor_ = next->uniform("cursor");
        waveParams_ = next->uniform("waveParams");
        count_ = next->uniform("count");
        impulses_ = next->uniform("impulses[0]");
        values_ = std::move(uniforms);
        active_ = std::move(candidate);
        if (!keepAgents)
            ++simulationRevision_;
        agentCount_ = next->uniform("agentCount");
        agentView_ = next->uniform("agentView");
        agentPose_ = next->uniform("agentPose[0]");
        agentStyle_ = next->uniform("agentStyle[0]");
        program_ = std::move(next);
        configureAgents();
        return true;
    } catch (const std::exception& e) {
        std::cerr << requested.directory << ": " << e.what() << '\n';
        return false;
    }
}
void FlowScene::configureAgents()
{
    if (!active_.agents) {
        defaultTarget_.agents_.reset();
        return;
    }
    AgentSettings settings;
    for (size_t i = 0; i < agentInputs.size(); ++i) {
        const int param = active_.agents->parameters[i];
        if (param >= 0)
            std::visit(
                [&](auto member) {
                    using T = std::remove_reference_t<decltype(settings.*member)>;
                    settings.*member = std::get<T>(values_[param].value);
                },
                agentInputs[i].member);
    }
    agentSettings_ = settings;
    ++agentSettingsRevision_;
    syncAgents(defaultTarget_);
}

void FlowScene::syncAgents(Target& target)
{
    if (target.simulationRevision_ != simulationRevision_) {
        target.agents_.reset();
        target.simulationRevision_ = simulationRevision_;
    }
    if (active_.agents && (!target.agents_ || target.agentSettingsRevision_ != agentSettingsRevision_)) {
        if (!target.agents_)
            target.agents_.emplace(active_.agents->seed);
        target.agents_->configure(agentSettings_);
        target.agentSettingsRevision_ = agentSettingsRevision_;
    }
}
void FlowScene::agentInput(Target& target, AgentInput kind, Point pixel, GridSize size, double seconds)
{
    syncAgents(target);
    if (!target.agents_)
        return;
    const auto view = AgentView::fit(size.columns * cellWidth_, size.rows * cellHeight_);
    if (auto position = view.map(pixel))
        target.agents_->enqueue(kind, *position, seconds);
}

bool FlowScene::setParameter(size_t i, Value v)
{
    if (i >= values_.size() || !active_.parameters[i].accepts(v))
        return false;
    program_->bind();
    upload(values_[i].location, v);
    values_[i].value = v;
    configureAgents();
    return true;
}
void FlowScene::adjustParameter(size_t i, int direction)
{
    if (i >= values_.size())
        return;
    const auto& def = active_.parameters[i];
    auto v = def.adjust(values_[i].value, direction);
    setParameter(i, v);
    std::cout << def.label << " = ";
    std::visit([](auto n) { std::cout << n << '\n'; }, v);
}
void FlowScene::resetParameters()
{
    for (size_t i = 0; i < values_.size(); ++i)
        setParameter(i, active_.parameters[i].initial);
}

bool FlowScene::validGridSize(GridSize size) const
{
    return gridByteCount(size).has_value() && size.columns <= maxSize_ && size.rows <= maxSize_;
}

std::unique_ptr<FlowScene::GridStorage> FlowScene::prepareGrid(GridSize size) const
{
    auto storage = std::make_unique<GridStorage>(size);
    glGenTextures(1, &storage->texture);
    glGenFramebuffers(1, &storage->framebuffer);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, storage->texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8UI, size.columns, size.rows, 0, GL_RED_INTEGER, GL_UNSIGNED_BYTE,
                 nullptr);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, storage->framebuffer);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, storage->texture, 0);
    const auto status = glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    if (!checkGlError("Preparing scene grid") || !storage->texture || !storage->framebuffer ||
        status != GL_FRAMEBUFFER_COMPLETE) {
        std::cerr << "Scene framebuffer allocation failed; status " << status << '\n';
        return {};
    }
    return storage;
}

bool FlowScene::replaceAtlas(const GlyphAtlas& atlas, GridSize grid)
{
    const AtlasTarget target{defaultTarget_, grid};
    return replaceAtlasForTargets(atlas, std::span{&target, 1});
}

bool FlowScene::replaceAtlasForTargets(const GlyphAtlas& atlas, std::span<const AtlasTarget> targets)
{
    std::vector<std::unique_ptr<GridStorage>> candidates(targets.size());
    for (size_t i = 0; i < targets.size(); ++i) {
        const auto& [target, grid] = targets[i];
        if (!validGridSize(grid))
            return false;
        if (grid != GridSize{} && (!target.storage_ || grid != target.storage_->size)) {
            candidates[i] = prepareGrid(grid);
            if (!candidates[i])
                return false;
        }
    }

    const auto lookup = makeDensityLookup(atlas);
    const auto ramp = makeLowDensityRamp(atlas, lookup);
    program_->bind();
    auto uploadAtlas = [&](const DensityLookup& lookup, const LowDensityRamp& ramp, int width, int height) {
        glUniform1uiv(lookupLocation_, densityLevels, lookup.data());
        glUniform4fv(lowDensityRampLocation_, 1, ramp.data());
        glUniform2f(cellPixels_, width, height);
    };
    uploadAtlas(lookup, ramp, atlas.cellWidth, atlas.cellHeight);
    if (!checkGlError("Preparing font uniforms")) {
        uploadAtlas(lookup_, lowDensityRamp_, cellWidth_, cellHeight_);
        return false;
    }
    for (size_t i = 0; i < targets.size(); ++i) {
        if (candidates[i] || targets[i].grid == GridSize{})
            targets[i].target.storage_ = std::move(candidates[i]);
        targets[i].target.rendered_ = {};
    }
    lookup_ = lookup;
    lowDensityRamp_ = ramp;
    cellWidth_ = atlas.cellWidth;
    cellHeight_ = atlas.cellHeight;
    return true;
}

bool FlowScene::generate(Target& target, GridSize size, double sceneSeconds, const InteractionFrame& input,
                         const InteractionConfig& config, double activeSeconds)
{
    if (!validGridSize(size) || input.count < 0 || input.count > maxWaves ||
        !std::isfinite(sceneSeconds) || !std::isfinite(activeSeconds)) {
        std::cerr << "Invalid procedural grid size or time.\n";
        return false;
    }
    target.rendered_ = {};
    if (size == GridSize{})
        return true;
    if (!target.storage_ || size != target.storage_->size) {
        auto storage = prepareGrid(size);
        if (!storage)
            return false;
        target.storage_ = std::move(storage);
    }
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target.storage_->framebuffer);
    program_->bind();
    glUniform2f(dimensions_, size.columns, size.rows);

    // This program has no samplers. The next pass binds a different draw framebuffer.
    glViewport(0, 0, size.columns, size.rows);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_STENCIL_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    // All three temporal frequencies repeat after 20 scene seconds.
    glUniform1f(phase_, static_cast<float>(std::fmod(sceneSeconds, 20.0)));
    glUniform1f(activeTime_, static_cast<float>(activeSeconds));
    const auto hover = input.preset == Preset::Water ? config.waterHover : config.flowHover;
    const float strength = input.influence * config.strength * (hover == Hover::Vortex ? -1.f : 1.f);
    glUniform4f(cursor_, input.cursor.x, input.cursor.y, config.radius, strength);
    glUniform1i(count_, input.count);
    if (input.count) {
        glUniform3f(waveParams_, config.speed, config.wavelength, config.width);
        auto packed = input.waves;
        // Temporal attenuation is shared by all cells. Calculate it once per impulse.
        for (int i = 0; i < input.count; ++i) {
            const float age = packed[4 * i + 2];
            const float remaining = std::clamp((waveLifetime - age) / 0.65f, 0.f, 1.f);
            packed[4 * i + 3] *= config.amplitude * std::exp(-config.damping * age) * remaining *
                                 remaining * (3 - 2 * remaining);
        }
        glUniform4fv(impulses_, input.count, packed.data());
    }
    syncAgents(target);
    if (target.agents_) {
        target.agents_->advance(activeSeconds);
        const auto sample = target.agents_->frame();
        const auto view = AgentView::fit(size.columns * cellWidth_, size.rows * cellHeight_);
        glUniform3f(agentView_, view.origin.x, view.origin.y, view.pixelsPerUnit);
        glUniform1i(agentCount_, sample.count);
        glUniform4fv(agentPose_, sample.count, sample.pose.data());
        glUniform4fv(agentStyle_, sample.count, sample.style.data());
    }
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    if (!checkGlError("Generating procedural grid")) {
        return false;
    }
    target.rendered_ = size;
    return true;
}

} // namespace ascii_engine
