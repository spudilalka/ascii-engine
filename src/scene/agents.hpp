#pragma once

#include "scene/interaction.hpp"

#include <array>
#include <cstdint>
#include <span>

namespace ascii_engine {

constexpr int maxAgents = 24;
constexpr float pondWidth = 1.6f, pondHeight = 1.f;

struct AgentView {
    Point origin{};
    float pixelsPerUnit{};
    static AgentView fit(float width, float height);
    std::optional<Point> map(Point pixel) const;
};

struct AgentSettings {
    int count = 8;
    float speed = .105f;
    float turning = 2.3f;
    float avoidRadius = .24f;
    float avoidStrength = 1.2f;
    float feedRadius = .55f;
    float feedDuration = 5.f;
    int feedCount = 3;
    bool shoal = false;
};

enum class AgentInput { Motion, Feed, Panic };

struct Agent {
    Point position, previous;
    Point target{}, threat{};
    float heading{}, previousHeading{}, speed{}, phase{}, previousPhase{}, variation{};
    float feedLeft{}, panicLeft{};
};

struct AgentFrame {
    int count{};
    // Pose: world x/y and forward unit vector. Style: phase, size, variation, speed.
    std::array<float, 4 * maxAgents> pose{}, style{};
};

class Agents {
public:
    explicit Agents(uint32_t seed) : seed_(seed) {}
    void configure(AgentSettings settings);
    void enqueue(AgentInput kind, Point position, double time);
    void discardPending();
    void advance(double time);
    AgentFrame frame() const;
    std::span<const Agent> state() const { return {agents_.data(), static_cast<size_t>(settings_.count)}; }

private:
    struct Event {
        AgentInput kind;
        Point position;
        double time;
    };
    void consume(const Event& event);
    void step();

    uint32_t seed_;
    AgentSettings settings_;
    std::array<Agent, maxAgents> agents_{};
    int initialized_{};
    std::array<Event, 64> events_{};
    size_t pending_{};
    std::optional<Point> lastMotion_;
    double lastMotionTime_{};
    Point motionCenter_{};
    float motionPower_{};
    std::optional<double> tick_;
    float blend_{};
};

} // namespace ascii_engine
