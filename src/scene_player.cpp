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
      lastPresented_(runtime.interaction)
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

void ScenePlayer::cancelInput()
{
    if (runtime_.pointerAvailable) {
        const auto config = runtime_.interaction.config;
        runtime_.interaction = lastPresented_;
        runtime_.interaction.config = config;
        runtime_.interaction.cancelInput();
    }
    target_.discardAgentInput();
}

void ScenePlayer::sync()
{
    if (inputRevision_ != runtime_.inputRevision) {
        inputRevision_ = runtime_.inputRevision;
        visible_.preset = runtime_.interaction.config.preset;
        if (runtime_.pointerAvailable) {
            visible_ = runtime_.interaction.frame(lastSeconds_);
            lastPresented_ = runtime_.interaction;
        }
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
    if (running() && runtime_.pointerAvailable)
        visible_ = runtime_.interaction.frame(seconds);
    if ((running() || gridDirty_ || target_.grid().size != grid_) &&
        !runtime_.scene.generate(target_, grid_, phaseOffset_ + seconds * speed_, visible_,
                                 runtime_.interaction.config, seconds))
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
    if (running() && runtime_.pointerAvailable)
        lastPresented_ = runtime_.interaction;
    lastSeconds_ = schedule_.seconds(frameTime_);
    if (runtime_.pointerAvailable)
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
