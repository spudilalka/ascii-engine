#include "scene/agents.hpp"

#include <cmath>
#include <iostream>
#include <numbers>
#include <stdexcept>

using namespace ascii_engine;
namespace {
void expect(bool ok, const char* why)
{
    if (!ok)
        throw std::runtime_error(why);
}
float distance(Point a, Point b) { return std::hypot(a.x - b.x, a.y - b.y); }
float turn(float a, float b) { return std::abs(std::remainder(a - b, 2 * std::numbers::pi_v<float>)); }

void timing()
{
    auto run = [](int fps, uint32_t seed) {
        Agents sim(seed);
        sim.configure({});
        sim.advance(0);
        sim.enqueue(AgentInput::Feed, {.55f, .48f}, .65);
        for (int i = 1; i <= fps * 4; ++i)
            sim.advance(double(i) / fps);
        return sim.frame();
    };
    const auto at15 = run(15, 42), at30 = run(30, 42), at60 = run(60, 42);
    expect(at15.pose == at30.pose && at30.pose == at60.pose && at15.style == at60.style,
           "Fixed-step path depends on render frequency");
    expect(run(60, 43).pose != at60.pose, "Seed had no effect");
    Agents sim(42);
    sim.configure({});
    sim.advance(0);
    const auto initial = sim.frame();
    for (int i = 0; i < 12; ++i)
        sim.advance(0);
    expect(sim.frame().pose == initial.pose && sim.frame().style == initial.style,
           "Frozen clock moved agents");
    sim.advance(20);
    expect(distance(sim.state()[0].position, {initial.pose[0], initial.pose[1]}) < .04f,
           "Catch-up not bounded");
    auto settings = AgentSettings{};
    settings.count = maxAgents;
    const auto saved = sim.state()[0].position;
    sim.configure(settings);
    expect(sim.state().size() == maxAgents && distance(saved, sim.state()[0].position) == 0,
           "Count changed survivors");
    settings.count = 1;
    sim.configure(settings);
    expect(sim.frame().count == 1 && distance(saved, sim.state()[0].position) == 0, "Count reduction");
}

void steering()
{
    Agents flock(930), solo(930);
    AgentSettings settings;
    settings.count = maxAgents;
    flock.configure(settings);
    settings.count = 1;
    solo.configure(settings);
    flock.advance(0);
    solo.advance(0);
    bool separated = false;
    for (int i = 1; i <= 3600; ++i) {
        const auto prior = flock.state()[0].heading;
        const auto t = i / 60.;
        flock.advance(t);
        solo.advance(t);
        expect(turn(prior, flock.state()[0].heading) < settings.turning / 60.f + 1e-4f, "Instant rotation");
        const auto a = flock.state()[0];
        for (const auto& agent : flock.state())
            expect(std::isfinite(agent.speed) && agent.speed > 0 && agent.speed < .20f &&
                       agent.position.x >= .10f && agent.position.x <= pondWidth - .10f &&
                       agent.position.y >= .10f && agent.position.y <= pondHeight - .10f,
                   "Escaped bounds");
        for (int j = 1; j < maxAgents; ++j)
            if (distance(a.position, flock.state()[j].position) < .12f &&
                turn(a.heading, solo.state()[0].heading) > .035f)
                separated = true;
    }
    expect(separated, "Separation never changed heading");
    const auto view = AgentView::fit(1920, 1080);
    const auto center = view.map({960, 540});
    expect(center && distance(*center, {.8f, .5f}) < 1e-5f && !view.map({0, 0}), "Viewport mapping");
}

void interactions()
{
    AgentSettings settings;
    settings.count = 1;
    settings.feedDuration = .7f;
    settings.avoidRadius = .40f;
    settings.avoidStrength = 3;
    Agents still(812), moving(812);
    still.configure(settings);
    moving.configure(settings);
    still.advance(0);
    moving.advance(0);
    const auto a = still.state()[0];
    const Point across{-std::sin(a.heading), std::cos(a.heading)};
    auto pointer = [&](float lateral) {
        return Point{a.position.x + across.x * lateral, a.position.y + across.y * lateral};
    };
    still.enqueue(AgentInput::Motion, pointer(.20f), .01);
    still.enqueue(AgentInput::Motion, pointer(.20f), .05);
    moving.enqueue(AgentInput::Motion, pointer(.34f), .01);
    moving.enqueue(AgentInput::Motion, pointer(.20f), .05);
    for (int i = 1; i <= 16; ++i) {
        still.advance(i / 60.);
        moving.advance(i / 60.);
    }
    expect(turn(still.state()[0].heading, moving.state()[0].heading) > .08f,
           "Moving pointer did not affect heading");
    still.enqueue(AgentInput::Feed, pointer(.2f), .28);
    still.advance(.30);
    expect(still.state()[0].feedLeft > 0, "Feeding not triggered");
    const auto target = still.state()[0].target;
    const auto start = distance(still.state()[0].position, target);
    for (int i = 19; i <= 54; ++i)
        still.advance(i / 60.);
    expect(distance(still.state()[0].position, target) < start || still.state()[0].heading != a.heading,
           "Feeding never steered agent");
    still.enqueue(AgentInput::Panic, still.state()[0].position, .91);
    still.advance(.94);
    expect(still.state()[0].feedLeft == 0 && still.state()[0].panicLeft > 0,
           "Panic did not preempt feeding");
    const auto panic = still.state()[0].panicLeft;
    still.advance(.94);
    expect(still.state()[0].panicLeft == panic, "Panic expired while frozen");
    for (int i = 57; i <= 160; ++i)
        still.advance(i / 60.);
    expect(still.state()[0].panicLeft == 0, "Panic did not expire");

    Agents group(922);
    settings.count = 8;
    settings.feedCount = 2;
    settings.feedRadius = 1.5f;
    group.configure(settings);
    group.advance(0);
    group.enqueue(AgentInput::Feed, {.8f, .5f}, .02);
    group.advance(.04);
    auto feeding = [&] {
        int count = 0;
        for (const auto& a : group.state())
            count += a.feedLeft > 0;
        return count;
    };
    expect(feeding() == 2, "Feeding count is not bounded per target");
    group.enqueue(AgentInput::Panic, {.8f, .5f}, .08);
    group.discardPending();
    for (int i = 3; i <= 60; ++i)
        group.advance(i / 60.);
    expect(feeding() == 0, "Feeding did not expire");
    for (const auto& a : group.state())
        expect(a.panicLeft == 0, "Discarded pointer input survived");
}
} // namespace

int main()
{
    try {
        timing();
        steering();
        interactions();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
