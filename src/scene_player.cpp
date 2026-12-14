#include "scene_player.hpp"
#include "render/gl_error.hpp"

#include <iostream>
#include <stdexcept>

namespace ascii_engine {

void initializeScene(RuntimeControl& runtime, GlyphAtlas& atlas, const PreviewOptions& options)
{
    runtime.initialize(atlas);
    atlas = {};
    runtime.font = fs::absolute(options.fontPath).string();
    runtime.fontSize = options.fontPixels;
    std::cout << "Scene: " << runtime.scene.active().id << ", target " << runtime.fps << " FPS, speed "
              << runtime.speed << ", scale " << options.scene->scale << '\n';
}

ScenePlayer::ScenePlayer(RuntimeControl& runtime, FlowScene::Target& target)
    : runtime_(runtime), target_(target), schedule_(runtime.fps, Clock::now()), scheduledFps_(runtime.fps),
      inputRevision_(runtime.inputRevision), fontRevision_(runtime.fontRevision),
      redrawRevision_(runtime.redrawRevision), speed_(runtime.speed), lastSample_(schedule_.deadline()),
      localInteraction_(runtime.interaction.config), lastPresented_(runtime.interaction)
{
    visible_.preset = runtime.interaction.config.preset;
}

void ScenePlayer::resize(int width, int height, bool drawable)
{
    const auto grid = completeCells(width, height, runtime_.cellWidth, runtime_.cellHeight);
    if (grid != grid_)
        target_.discardAgentInput();
    width_ = width;
    height_ = height;
    grid_ = grid;
    if (&target_ == &runtime_.scene.defaultTarget()) {
        runtime_.width = width;
        runtime_.height = height;
        runtime_.grid = grid;
    }
    drawable_ = drawable && width > 0 && height > 0;
    redraw_ = true;
    if (!drawable_ || grid == GridSize{})
        cancelInput();
}

Interaction& ScenePlayer::interaction()
{
    return &target_ == &runtime_.scene.defaultTarget() ? runtime_.interaction : localInteraction_;
}

bool ScenePlayer::acceptsPointer() const
{
    return drawable_ && grid_ != GridSize{} && !runtime_.paused;
}

void ScenePlayer::pointer(std::optional<Point> point, bool motion, bool keepButtons)
{
    if (!acceptsPointer())
        return;
    const auto now = seconds();
    auto& input = interaction();
    input.pointer(point, now, motion, keepButtons);
    if (motion && point && input.config.preset != Preset::None && input.config.enabled[Movement])
        runtime_.scene.agentInput(target_, AgentInput::Motion, *point, grid_, now);
}

void ScenePlayer::button(std::optional<Point> point, Button button, bool down, bool keepButtons)
{
    if (!acceptsPointer())
        return;
    pointer(point, false, keepButtons);
    const auto now = seconds();
    if (interaction().button(button, down, now) && down && point && button != Button::Middle)
        runtime_.scene.agentInput(target_, button == Button::Left ? AgentInput::Feed : AgentInput::Panic,
                                  *point, grid_, now);
}

void ScenePlayer::leavePointer(bool discardPending)
{
    interaction().cancelInput();
    if (discardPending)
        target_.discardAgentInput();
}

void ScenePlayer::cancelInput()
{
    auto& input = interaction();
    const auto config = input.config;
    input = lastPresented_;
    input.config = config;
    leavePointer(true);
}

void ScenePlayer::sync()
{
    localInteraction_.config = runtime_.interaction.config;
    if (inputRevision_ != runtime_.inputRevision) {
        inputRevision_ = runtime_.inputRevision;
        localInteraction_.switchPreset(runtime_.interaction.config.preset);
        target_.discardAgentInput();
        visible_ = interaction().frame(lastSeconds_);
        lastPresented_ = interaction();
    }
    if (fontRevision_ != runtime_.fontRevision) {
        fontRevision_ = runtime_.fontRevision;
        resize(width_, height_, drawable_);
    }
    if (redrawRevision_ != runtime_.redrawRevision) {
        redrawRevision_ = runtime_.redrawRevision;
        redraw_ = gridDirty_ = true;
    }
    if (runtime_.paused && !wasPaused_)
        cancelInput();
    wasPaused_ = runtime_.paused;
    const auto now = Clock::now();
    if (runtime_.fps != scheduledFps_) {
        scheduledFps_ = runtime_.fps;
        schedule_.setFps(scheduledFps_, now);
    }
    if (speed_ != runtime_.speed) {
        phaseOffset_ += lastSeconds_ * (speed_ - runtime_.speed);
        speed_ = runtime_.speed;
    }
    const bool animate = drawable_ && grid_ != GridSize{} && !runtime_.paused;
    schedule_.setRunning(animate, animate ? now : lastSample_);
}

void ScenePlayer::draw(Clock::time_point now)
{
    frameTime_ = now;
    const auto seconds = schedule_.seconds(now);
    if (running())
        visible_ = interaction().frame(seconds);
    if ((running() || gridDirty_ || target_.grid().size != grid_) &&
        !runtime_.scene.generate(target_, grid_, phaseOffset_ + seconds * speed_, visible_,
                                 interaction().config, seconds))
        throw std::runtime_error("Scene generation failed");
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    runtime_.glyphRenderer().draw(width_, height_, runtime_.colors, target_.grid());
    if (!checkGlError("Drawing animated glyphs"))
        throw std::runtime_error("Scene rendering failed");
}

void ScenePlayer::presented()
{
    if (!reported_ && grid_ != GridSize{}) {
        std::cout << "Scene framebuffer complete: GL_R8UI " << grid_.columns << 'x' << grid_.rows
                  << ", " << *gridByteCount(grid_) << " bytes, output " << width_ << 'x' << height_
                  << " pixels" << std::endl;
        reported_ = true;
    }
    if (running())
        lastPresented_ = interaction();
    lastSeconds_ = schedule_.seconds(frameTime_);
    if (&target_ == &runtime_.scene.defaultTarget())
        runtime_.sampleSeconds = lastSeconds_;
    lastSample_ = frameTime_;
    schedule_.submitted(frameTime_);
    redraw_ = gridDirty_ = false;
}

void ScenePlayer::dispatch(ipc::Server& server)
{
    server.dispatchOne([this](const Json::Value& request) { return runtime_.request(request); });
}

std::unique_ptr<ipc::Server> openSceneServer(const PreviewOptions& options, std::function<bool()> wake)
{
    if (options.scene->ipcInstance.empty())
        return {};
    const auto path = ipc::endpoint(options.scene->ipcInstance, true);
    auto server = std::make_unique<ipc::Server>(path, std::move(wake));
    std::cout << "IPC socket " << path << std::endl;
    return server;
}

} // namespace ascii_engine
