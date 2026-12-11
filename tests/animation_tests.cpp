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
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
