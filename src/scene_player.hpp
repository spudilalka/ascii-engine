#pragma once

#include "control/runtime.hpp"
#include "control/socket.hpp"
#include "preview.hpp"

namespace ascii_engine {

// Shared frame state. Backends own their event loops, input and presentation.
class ScenePlayer {
public:
    using Clock = FrameSchedule::Clock;
    ScenePlayer(GlyphAtlas& atlas, const PreviewOptions& options);
    void resize(int width, int height, bool drawable);
    void sync();
    bool wantsFrame() const { return drawable_ && (schedule_.running() || redraw_); }
    Clock::time_point deadline() const { return schedule_.deadline(); }
    double secondsAt(Clock::time_point now) const { return schedule_.seconds(now); }
    double seconds() const { return secondsAt(Clock::now()); }
    bool running() const { return schedule_.running(); }
    void draw(Clock::time_point now);
    void presented();
    void dispatch(ipc::Server& server);

    FlowScene scene;
    RuntimeControl runtime;

private:
    void cancelInput();
    FrameSchedule schedule_;
    int scheduledFps_;
    Clock::time_point lastSample_, frameTime_;
    Interaction lastPresented_;
    InteractionFrame visible_;
    bool drawable_{}, redraw_{true}, gridDirty_{true}, reported_{}, wasPaused_{};
};

std::unique_ptr<ipc::Server> openSceneServer(const PreviewOptions& options, std::function<bool()> wake);

} // namespace ascii_engine
