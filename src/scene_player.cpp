#include "scene_player.hpp"
#include "render/gl_error.hpp"

#include <iostream>
#include <stdexcept>

namespace ascii_engine {

ScenePlayer::ScenePlayer(GlyphAtlas& atlas, const PreviewOptions& options)
    : runtime(scene, *options.scene, options.sceneColors), schedule_(runtime.fps, Clock::now()),
      scheduledFps_(runtime.fps), lastSample_(schedule_.deadline())
{
    runtime.initialize(atlas);
    atlas = {};
    runtime.font = fs::absolute(options.fontPath).string();
    runtime.fontSize = options.fontPixels;
    lastPresented_ = runtime.interaction;
    visible_.preset = runtime.interaction.config.preset;
    std::cout << "Scene: " << scene.active().id << ", target " << runtime.fps << " FPS, speed "
              << runtime.speed << ", scale " << options.scene->scale << '\n';
}

void ScenePlayer::resize(int width, int height, bool drawable)
{
    const auto grid = completeCells(width, height, runtime.cellWidth, runtime.cellHeight);
    if (grid != runtime.grid)
        scene.discardAgentInput();
    runtime.width = width;
    runtime.height = height;
    runtime.grid = grid;
    drawable_ = drawable && width > 0 && height > 0;
    redraw_ = true;
    if (!drawable_ || grid == GridSize{})
        cancelInput();
}

void ScenePlayer::cancelInput()
{
    const auto config = runtime.interaction.config;
    runtime.interaction = lastPresented_;
    runtime.interaction.config = config;
    runtime.interaction.cancelInput();
    scene.discardAgentInput();
}

void ScenePlayer::sync()
{
    if (runtime.resetInput) {
        visible_ = runtime.interaction.frame(runtime.sampleSeconds);
        lastPresented_ = runtime.interaction;
        runtime.resetInput = false;
    }
    if (runtime.fontChanged) {
        resize(runtime.width, runtime.height, drawable_);
        runtime.fontChanged = false;
    }
    if (runtime.dirty) {
        redraw_ = gridDirty_ = true;
        runtime.dirty = false;
    }
    if (runtime.paused && !wasPaused_)
        cancelInput();
    wasPaused_ = runtime.paused;
    const auto now = Clock::now();
    if (runtime.fps != scheduledFps_) {
        scheduledFps_ = runtime.fps;
        schedule_.setFps(scheduledFps_, now);
    }
    const bool animate = drawable_ && runtime.grid != GridSize{} && !runtime.paused;
    schedule_.setRunning(animate, animate ? now : lastSample_);
}

void ScenePlayer::draw(Clock::time_point now)
{
    frameTime_ = now;
    const auto seconds = schedule_.seconds(now);
    if (running())
        visible_ = runtime.interaction.frame(seconds);
    if ((running() || gridDirty_ || scene.grid().size != runtime.grid) &&
        !scene.generate(runtime.grid, runtime.sceneTime(seconds), visible_, runtime.interaction.config, seconds))
        throw std::runtime_error("Scene generation failed");
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    runtime.glyphRenderer().draw(runtime.width, runtime.height, runtime.colors, scene.grid());
    if (!checkGlError("Drawing animated glyphs"))
        throw std::runtime_error("Scene rendering failed");
}

void ScenePlayer::presented()
{
    if (!reported_ && runtime.grid != GridSize{}) {
        std::cout << "Scene framebuffer complete: GL_R8UI " << runtime.grid.columns << 'x'
                  << runtime.grid.rows << ", " << *gridByteCount(runtime.grid) << " bytes, output "
                  << runtime.width << 'x' << runtime.height << " pixels" << std::endl;
        reported_ = true;
    }
    if (running())
        lastPresented_ = runtime.interaction;
    runtime.sampleSeconds = schedule_.seconds(frameTime_);
    lastSample_ = frameTime_;
    schedule_.submitted(frameTime_);
    redraw_ = gridDirty_ = false;
}

void ScenePlayer::dispatch(ipc::Server& server)
{
    server.dispatchOne([this](const Json::Value& request) { return runtime.request(request); });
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
