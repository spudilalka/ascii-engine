#include "scene/animation.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <stdexcept>

namespace ascii_engine {
namespace {

template <typename T>
std::optional<T> number(std::string_view text, T low, T high)
{
    if (text.empty()) {
        return {};
    }
    T value{};
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    if (result.ec != std::errc{} || result.ptr != end || !std::isfinite(value) ||
        value < low || value > high) {
        return {};
    }
    return value;
}

} // namespace

std::optional<int> parseFps(std::string_view value) { return number(value, 1, 120); }
std::optional<float> parseSpeed(std::string_view value) { return number(value, 0.01F, 8.0F); }
std::optional<float> parseScale(std::string_view value) { return number(value, 0.125F, 8.0F); }

DensityLookup makeDensityLookup(const GlyphAtlas& atlas)
{
    const auto palette = makeWavePalette(atlas);
    DensityLookup result{};
    for (int i = 1; i < densityLevels; ++i) {
        result[i] = waveGlyph(palette, static_cast<double>(i) / (densityLevels - 1));
    }
    return result;
}

LowDensityRamp makeLowDensityRamp(const GlyphAtlas& atlas, const DensityLookup& lookup)
{
    LowDensityRamp ramp{};
    const double peak = atlas.glyphs[lookup.back()].density;
    if (peak <= 0.0)
        return ramp;
    unsigned previous = 0;
    std::size_t entry = 0;
    for (std::size_t bin = 1; bin < lookup.size() && entry < ramp.size(); ++bin) {
        const unsigned glyph = lookup[bin];
        if (glyph == previous)
            continue;
        ramp[entry++] = static_cast<float>(atlas.glyphs[glyph].density / peak);
        ramp[entry++] = static_cast<float>(bin) / (densityLevels - 1);
        previous = glyph;
    }
    return ramp;
}

FrameSchedule::FrameSchedule(int fps, Instant start) : deadline_(start), resumed_(start)
{
    setFps(fps, start);
}

void FrameSchedule::setFps(int fps, Instant now)
{
    if (fps < 1 || fps > 120) {
        throw std::invalid_argument("Frame rate must be in [1,120]");
    }
    deadline_ = now;
    period_ = std::chrono::round<Clock::duration>(std::chrono::duration<double>{1.0 / fps});
}

double FrameSchedule::seconds(Instant now) const
{
    const auto active = running_ ? now - resumed_ : Clock::duration::zero();
    return std::chrono::duration<double>(accumulated_ + active).count();
}

void FrameSchedule::setRunning(bool running, Instant now)
{
    if (running == running_) {
        return;
    }
    if (running) {
        resumed_ = now;
        deadline_ = std::max(deadline_, now);
    } else {
        accumulated_ += std::max(now, resumed_) - resumed_;
    }
    running_ = running;
}

void FrameSchedule::submitted(Instant frameStart)
{
    // Retain the original phase and skip every deadline missed before this frame.
    if (frameStart >= deadline_) {
        deadline_ += period_ * ((frameStart - deadline_) / period_ + 1);
    }
}

} // namespace ascii_engine
