#pragma once

#include "control/runtime.hpp"
#include "control/socket.hpp"
#include "preview.hpp"

namespace ascii_engine {

// Per-drawable frame state. The runtime and renderer can serve several players.
class ScenePlayer {
public:
    using Clock = FrameSchedule::Clock;
    ScenePlayer(RuntimeControl& runtime, FlowScene::Target& target);
    void resize(int width, int height, bool drawable);
    void sync();
    bool acceptsPointer() const;
    void pointer(std::optional<Point> point, bool motion, bool keepButtons = false);
    void button(std::optional<Point> point, Button button, bool down, bool keepButtons = false);
    void leavePointer(bool discardPending = false);
    bool wantsFrame() const { return drawable_ && (schedule_.running() || redraw_); }
    Clock::time_point deadline() const { return schedule_.deadline(); }
    double secondsAt(Clock::time_point now) const { return schedule_.seconds(now); }
    double seconds() const { return secondsAt(Clock::now()); }
    bool running() const { return schedule_.running(); }
    GridSize grid() const { return grid_; }
    void draw(Clock::time_point now);
    void presented();
    void dispatch(ipc::Server& server);

private:
    void cancelInput();
    Interaction& interaction();
    RuntimeControl& runtime_;
    FlowScene::Target& target_;
    FrameSchedule schedule_;
    int scheduledFps_;
    uint64_t inputRevision_{}, fontRevision_{}, redrawRevision_{};
    double lastSeconds_{}, phaseOffset_{}, speed_;
    Clock::time_point lastSample_, frameTime_;
    Interaction localInteraction_, lastPresented_;
    InteractionFrame visible_;
    GridSize grid_{};
    int width_{}, height_{};
    bool drawable_{}, redraw_{true}, gridDirty_{true}, reported_{}, wasPaused_{};
};

void initializeScene(RuntimeControl& runtime, GlyphAtlas& atlas, const PreviewOptions& options);
std::unique_ptr<ipc::Server> openSceneServer(const PreviewOptions& options, std::function<bool()> wake);

} // namespace ascii_engine
