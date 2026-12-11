#include "scene/animation.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <stdexcept>

namespace {
using namespace ascii_engine;
using namespace std::chrono_literals;

void require(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void testParameters()
{
    require(parseFps("1") == 1 && parseFps("120") == 120 && !parseFps("121") &&
            !parseFps("0") && !parseFps("30.0"), "FPS validation");
    for (const auto invalid : {"", "nan", "inf", "-inf", "1e1000", "3x", "-1", " 2", "0"}) {
        require(!parseSpeed(invalid) && !parseScale(invalid), "Invalid scene parameter accepted");
    }
    require(parseSpeed("0.01") && parseSpeed("8") && !parseSpeed("0.001"), "Speed bounds");
    require(parseScale("0.125") && parseScale("8") && !parseScale("8.01"), "Scale bounds");
}

void testSchedule()
{
    const FrameSchedule::Instant start{};
    FrameSchedule schedule(20, start);
    schedule.submitted(start);
    require(schedule.deadline() == start + 50ms, "First deadline");
    schedule.submitted(start + 62ms);
    require(schedule.deadline() == start + 100ms, "Late frame caused drift");
    schedule.submitted(start + 635ms);
    require(schedule.deadline() == start + 650ms, "Missed deadlines were not skipped");
    schedule.setRunning(false, start + 635ms);
    require(std::abs(schedule.seconds(start + 20s) - 0.635) < 1e-10, "Paused clock advanced");
    schedule.setRunning(true, start + 20s);
    require(std::abs(schedule.seconds(start + 20100ms) - 0.735) < 1e-10, "Resume time jumped");
}

void testInteraction()
{
    Geometry geometry{100, 60, 201, 121, 196, 116};
    const auto mapped = geometry.map({50, 30});
    require(mapped && mapped->x == 98.5f && mapped->y == 58.5f && !geometry.map({0, 0}) &&
                !Geometry{}.map({1, 1}),
            "Logical scaling and margins");
    Interaction state;
    require(!setInteractionOption(state.config, "--interaction", "other") &&
                setInteractionOption(state.config, "--interaction", "water") &&
                !setInteractionOption(state.config, "--motion-interval", "nan") &&
                !setInteractionOption(state.config, "--hover", "yes"),
            "Interaction validation");
    state.config.enabled[Release] = true;
    state.config.release[2] = Wave::Ripple;
    state.pointer(Point{0, 0}, 19.9, true);
    state.pointer(Point{40, 0}, 19.92, true);
    require(state.frame(19.93).count == 0, "Motion interval");
    state.pointer(Point{4, 0}, 20.0, true);
    require(state.frame(20.0).count == 0, "Motion distance");
    state.pointer(Point{40, 0}, 20.01, true);
    state.button(Button::Left, true, 20.01);
    state.button(Button::Left, true, 20.01);
    state.button(Button::Right, true, 20.01);
    state.button(Button::Middle, true, 20.01);
    state.button(Button::Middle, false, 20.01);
    auto f = state.frame(20.02);
    require(f.count == 4 && f.waves[11] < 0 && f.waves[2] > 0, "Mixed buttons across base phase wrap");
    require(state.frame(20.34).count == 5 && state.frame(20.34).count == 5,
            "Hold interval and frozen clock");
    state.cancelInput();
    require(state.frame(21).count == 5 && state.frame(24).count == 0, "Focus loss and expiration");
    for (int i = 0; i < 20; ++i) {
        state.pointer(Point{float(i), 10}, 25, false);
        state.button(Button::Left, true, 25);
        state.button(Button::Left, false, 25);
    }
    f = state.frame(25);
    require(f.count == 16 && f.waves[0] == 12 && f.waves[60] == 19, "Oldest impulse eviction");
    auto smoothAt = [](int fps) {
        Interaction s;
        s.switchPreset(Preset::Flow);
        s.pointer(Point{0, 0}, 0, false);
        s.pointer(Point{100, 50}, 0, false);
        for (int i = 1; i <= fps; ++i)
            s.frame(double(i) / fps);
        return s.frame(1);
    };
    const auto a = smoothAt(15), b = smoothAt(60);
    require(std::abs(a.cursor.x - b.cursor.x) < .001 && std::abs(a.influence - b.influence) < .0001,
            "Frame-rate independent smoothing");
}

void testLookup()
{
    GlyphAtlas atlas;
    for (int i = 0; i < asciiGlyphCount; ++i) {
        atlas.glyphs[i] = {i + firstAscii, 0, 0, (i * 17 % 95) / 190.0};
    }
    const auto palette = makeWavePalette(atlas);
    const auto lookup = makeDensityLookup(atlas);
    require(lookup.front() == 0 && lookup == makeDensityLookup(atlas), "Invalid zero or unstable lookup");
    require(lookup.back() == waveGlyph(palette, 1.0), "Incorrect lookup endpoint");
    for (int i = 0; i < densityLevels; ++i) {
        require(lookup[i] < asciiGlyphCount && lookup[i] == waveGlyph(palette, i / 63.0), "Lookup density mapping");
    }
    require(completeCells(639, 361, 11, 19) == GridSize{58, 19} &&
            completeCells(10, 361, 11, 19) == GridSize{}, "Scene grid dimensions");
}
}

int main()
{
    try {
        testParameters();
        testSchedule();
        testLookup();
        testInteraction();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
