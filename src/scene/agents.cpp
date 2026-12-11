#include "scene/agents.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace ascii_engine {
namespace {
constexpr float tau = 2 * std::numbers::pi_v<float>;
constexpr double tickSeconds = 1.0 / 60;
constexpr float dt = static_cast<float>(tickSeconds);
constexpr int catchUp = 8;
constexpr float margin = .145f;
constexpr std::array spawnOrder{0, 5,  19, 22, 8, 15, 10, 12, 2,  4,  20, 23,
                                6, 11, 17, 18, 1, 3,  7,  9,  13, 14, 16, 21};
static_assert(spawnOrder.size() == maxAgents);

Point operator+(Point a, Point b) { return {a.x + b.x, a.y + b.y}; }
Point operator-(Point a, Point b) { return {a.x - b.x, a.y - b.y}; }
Point operator*(Point a, float s) { return {a.x * s, a.y * s}; }
float lengthSquared(Point a) { return a.x * a.x + a.y * a.y; }
Point direction(float heading) { return {std::cos(heading), std::sin(heading)}; }
Point unit(Point a) { return a * (1.f / std::sqrt(std::max(1e-10f, lengthSquared(a)))); }
Point interior(Point p)
{
    return {std::clamp(p.x, margin, pondWidth - margin), std::clamp(p.y, margin, pondHeight - margin)};
}
float fraction(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return static_cast<float>(x >> 8) / 16777216.f;
}
} // namespace

AgentView AgentView::fit(float width, float height)
{
    const float scale = std::min(width / pondWidth, height / pondHeight);
    return {{(width - pondWidth * scale) * .5f, (height - pondHeight * scale) * .5f}, scale};
}

std::optional<Point> AgentView::map(Point pixel) const
{
    if (pixelsPerUnit <= 0)
        return {};
    const auto point = (pixel - origin) * (1.f / pixelsPerUnit);
    if (point.x >= 0 && point.x <= pondWidth && point.y >= 0 && point.y <= pondHeight)
        return point;
    return {};
}

void Agents::configure(AgentSettings settings)
{
    settings.count = std::clamp(settings.count, 1, maxAgents);
    settings_ = settings;
    for (; initialized_ < settings.count; ++initialized_) {
        const auto i = initialized_;
        const uint32_t key = seed_ + static_cast<uint32_t>(i) * 17u;
        const int slot = spawnOrder[i];
        auto& a = agents_[i];
        a.position = interior({pondWidth * (slot % 6 + .30f + .40f * fraction(key)) / 6,
                               pondHeight * (slot / 6 + .30f + .40f * fraction(key + 1)) / 4});
        a.previous = a.position;
        a.previousHeading = a.heading = tau * fraction(key + 2);
        a.previousPhase = a.phase = tau * fraction(key + 3);
        a.variation = fraction(key + 4);
        a.speed = settings.speed * (.84f + .30f * a.variation);
    }
}

void Agents::enqueue(AgentInput kind, Point position, double time)
{
    if (pending_ == events_.size()) {
        // A motion sample can be dropped before a deliberate press.
        const auto end = events_.begin() + pending_;
        auto replace =
            std::find_if(events_.begin(), end, [](const Event& e) { return e.kind == AgentInput::Motion; });
        if (replace == end && kind == AgentInput::Motion)
            return;
        if (replace == end)
            replace = events_.begin();
        std::move(replace + 1, end, replace);
        --pending_;
    }
    events_[pending_++] = {kind, position, time};
}

void Agents::discardPending()
{
    pending_ = 0;
    lastMotion_.reset();
}

void Agents::consume(const Event& event)
{
    if (event.kind == AgentInput::Motion) {
        if (lastMotion_) {
            const float travel = std::sqrt(lengthSquared(event.position - *lastMotion_));
            const float interval = static_cast<float>(std::max(.008, event.time - lastMotionTime_));
            const float pulse = std::clamp((travel / interval - .045f) / .40f, 0.f, 1.f);
            if (pulse > .025f) {
                motionCenter_ = event.position;
                motionPower_ = std::max(motionPower_ * .7f, pulse);
            }
        }
        lastMotion_ = event.position;
        lastMotionTime_ = event.time;
        return;
    }
    if (event.kind == AgentInput::Panic) {
        const float radius = settings_.avoidRadius * 1.6f;
        for (int i = 0; i < settings_.count; ++i) {
            auto& a = agents_[i];
            if (lengthSquared(a.position - event.position) < radius * radius) {
                a.threat = event.position;
                a.panicLeft = 1.1f;
                a.feedLeft = 0;
            }
        }
        return;
    }

    // Nearest eligible agents get slightly separated targets around the same feeding point.
    std::array<std::pair<float, int>, maxAgents> near{};
    int count = 0;
    for (int i = 0; i < settings_.count; ++i) {
        const auto& a = agents_[i];
        const float distance = lengthSquared(a.position - event.position);
        if (a.panicLeft <= 0 && distance <= settings_.feedRadius * settings_.feedRadius)
            near[count++] = {distance, i};
    }
    std::sort(near.begin(), near.begin() + count);
    count = std::min(count, settings_.feedCount);
    for (int j = 0; j < count; ++j) {
        auto& a = agents_[near[j].second];
        a.target = interior(event.position + direction(tau * j / count + a.variation) * .07f);
        a.feedLeft = settings_.feedDuration;
    }
}

void Agents::step()
{
    motionPower_ *= .947f;
    std::array<Point, maxAgents> positions{}, headings{};
    for (int i = 0; i < settings_.count; ++i) {
        positions[i] = agents_[i].position;
        headings[i] = direction(agents_[i].heading);
    }
    for (int i = 0; i < settings_.count; ++i) {
        auto& a = agents_[i];
        a.previous = a.position;
        a.previousHeading = a.heading;
        a.previousPhase = a.phase;
        const auto forward = headings[i];
        const float drift = .55f * std::sin(a.phase + a.variation * tau) +
                            .28f * std::cos(a.phase * 2.f + a.variation * 11.f);
        auto desired = direction(a.heading + drift);
        float pace = 1.f;
        if (a.panicLeft > 0) {
            const float intensity = std::clamp(a.panicLeft / .85f, 0.f, 1.f);
            desired = desired + unit(a.position - a.threat) * (2.4f * intensity);
            pace += .65f * intensity;
        } else if (a.feedLeft > 0) {
            const auto delta = a.target - a.position;
            const float distance = std::sqrt(lengthSquared(delta));
            const float weight = std::clamp(a.feedLeft / .8f, 0.f, 1.f);
            desired = desired + unit(delta) * (2.7f * weight);
            pace = std::lerp(1.f, std::clamp(distance / .13f, .28f, 1.16f), weight);
        } else if (motionPower_ > .01f) {
            const auto delta = a.position - motionCenter_;
            const float away = 1.f - std::sqrt(lengthSquared(delta)) / settings_.avoidRadius;
            if (away > 0)
                desired = desired + unit(delta) * (motionPower_ * settings_.avoidStrength * away * 2.5f);
        }
        for (int j = 0; j < settings_.count; ++j) {
            if (i == j)
                continue;
            const auto delta = a.position - positions[j];
            const float distance2 = lengthSquared(delta);
            if (distance2 < .12f * .12f) {
                const float distance = std::sqrt(distance2);
                const auto separation =
                    distance > 1e-5f ? delta * (1.f / distance) : direction(i < j ? 0.f : tau * .5f);
                desired = desired + separation * ((1.f - distance / .12f) * 1.55f);
            } else if (settings_.shoal && distance2 < .25f * .25f) {
                desired = desired + headings[j] * .09f;
            }
        }
        const auto look = a.position + forward * .12f;
        const auto edge =
            Point{std::clamp(look.x, .20f, pondWidth - .20f), std::clamp(look.y, .20f, pondHeight - .20f)} -
            look;
        desired = desired + edge * 16.f;
        if (lengthSquared(desired) > 1e-8f) {
            const float turn = std::remainder(std::atan2(desired.y, desired.x) - a.heading, tau);
            const float maxTurn = settings_.turning * dt;
            a.heading = std::remainder(a.heading + std::clamp(turn, -maxTurn, maxTurn), tau);
        }
        const float targetSpeed = settings_.speed * (.82f + .35f * a.variation) * pace;
        a.speed += (targetSpeed - a.speed) * .045f;
        a.position = interior(a.position + direction(a.heading) * (a.speed * dt));
        a.phase = std::fmod(a.phase + dt * (2.2f + 24.f * a.speed), tau);
        a.feedLeft = std::max(0.f, a.feedLeft - dt);
        a.panicLeft = std::max(0.f, a.panicLeft - dt);
    }
}

void Agents::advance(double time)
{
    if (!tick_)
        tick_ = time;
    // A long swap or suspend cannot cause an unbounded simulation burst.
    if (time - *tick_ > catchUp * tickSeconds + 1e-8)
        *tick_ = time - catchUp * tickSeconds;
    size_t consumed = 0;
    for (int n = 0; n < catchUp && *tick_ + tickSeconds <= time + 1e-8; ++n) {
        *tick_ += tickSeconds;
        while (consumed < pending_ && events_[consumed].time <= *tick_)
            consume(events_[consumed++]);
        step();
    }
    std::move(events_.begin() + consumed, events_.begin() + pending_, events_.begin());
    pending_ -= consumed;
    blend_ = std::clamp(static_cast<float>((time - *tick_) / tickSeconds), 0.f, 1.f);
}

AgentFrame Agents::frame() const
{
    AgentFrame frame;
    frame.count = settings_.count;
    for (int i = 0; i < frame.count; ++i) {
        const auto& a = agents_[i];
        const auto center = a.previous + (a.position - a.previous) * blend_;
        const auto heading =
            direction(a.previousHeading + blend_ * std::remainder(a.heading - a.previousHeading, tau));
        const auto phase = a.previousPhase + blend_ * std::remainder(a.phase - a.previousPhase, tau);
        auto* pose = frame.pose.data() + 4 * i;
        pose[0] = center.x;
        pose[1] = center.y;
        pose[2] = heading.x;
        pose[3] = heading.y;
        auto* style = frame.style.data() + 4 * i;
        style[0] = phase;
        style[1] = .85f + .30f * a.variation;
        style[2] = a.variation;
        style[3] = a.speed;
    }
    return frame;
}

} // namespace ascii_engine
