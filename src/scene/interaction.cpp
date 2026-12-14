#include "scene/interaction.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>

namespace ascii_engine
{
std::optional<Point> Geometry::map(Point p) const
{
    if (logicalW <= 0 || logicalH <= 0 || gridW <= 0 || gridH <= 0 || gridW > pixelW || gridH > pixelH)
        return {};
    Point q{p.x * pixelW / logicalW - (pixelW - gridW) / 2, p.y * pixelH / logicalH - (pixelH - gridH) / 2};
    if (q.x >= 0 && q.y >= 0 && q.x < gridW && q.y < gridH)
        return q;
    return {};
}
void Interaction::smooth(double now)
{
    const float weight = -std::expm1(-14.0 * std::max(0.0, now - lastSmooth_));
    lastSmooth_ = now;
    if (target_) {
        cursor_.x = std::lerp(cursor_.x, target_->x, weight);
        cursor_.y = std::lerp(cursor_.y, target_->y, weight);
    }
    const bool active = target_ && config.enabled[Hovering] && config.preset != Preset::None;
    influence_ = std::lerp(influence_, active ? 1.f : 0.f, weight);
}
void Interaction::cancelInput()
{
    target_.reset();
    lastMove_.reset();
    held_.fill(false);
}
void Interaction::switchPreset(Preset preset)
{
    cancelInput();
    count_ = 0;
    influence_ = 0;
    initialized_ = false;
    config.preset = preset;
}
void Interaction::expire(double now)
{
    auto end = std::remove_if(waves_.begin(), waves_.begin() + count_,
                              [now](const Impulse &wave) { return now - wave.born >= waveLifetime; });
    count_ = static_cast<int>(end - waves_.begin());
}
void Interaction::emit(Wave kind, float gain, double now)
{
    if (!target_ || kind == Wave::Disabled || config.preset == Preset::None)
        return;
    expire(now);
    if (count_ == maxWaves) {
        std::move(waves_.begin() + 1, waves_.end(), waves_.begin());
        --count_;
    }
    waves_[count_++] = {*target_, now, kind == Wave::Shock ? -gain : gain};
}
void Interaction::pointer(std::optional<Point> position, double now, bool motion, bool keepButtons)
{
    smooth(now);
    if (!position) {
        if (keepButtons) {
            target_.reset();
            lastMove_.reset();
        } else {
            cancelInput();
        }
        return;
    }
    target_ = position;
    if (!initialized_) {
        cursor_ = *position;
        initialized_ = true;
    }
    if (!lastMove_) {
        lastMove_ = position;
        lastEmit_ = now;
    }
    if (motion && config.enabled[Movement] && now - lastEmit_ >= config.moveInterval &&
        std::hypot(position->x - lastMove_->x, position->y - lastMove_->y) >= config.distance) {
        emit(config.move, .36f, now);
        lastMove_ = position;
        lastEmit_ = now;
    }
}
bool Interaction::button(Button button, bool down, double now)
{
    const int i = static_cast<int>(button);
    if ((down && !target_) || held_[i] == down)
        return false;
    held_[i] = down;
    if (down)
        nextHold_[i] = now + config.holdInterval;
    const auto wave = down ? config.press[i] : config.release[i];
    if (!target_ || !config.enabled[down ? Press : Release] || wave == Wave::Disabled || config.preset == Preset::None)
        return false;
    emit(wave, down ? 1.25f : .8f, now);
    return true;
}
InteractionFrame Interaction::frame(double now)
{
    smooth(now);
    expire(now);
    for (int i = 0; i < 3; ++i) {
        if (held_[i] && now >= nextHold_[i]) {
            if (config.enabled[Hold])
                emit(config.hold[i], .72f, now);
            // Keep cadence but never replay a batch after a delayed frame.
            nextHold_[i] +=
                config.holdInterval * (1 + std::floor((now - nextHold_[i]) / config.holdInterval));
        }
    }
    InteractionFrame result{config.preset, cursor_, influence_, count_};
    for (int i = 0; i < count_; ++i) {
        auto &w = waves_[i];
        auto *v = result.waves.data() + 4 * i;
        v[0] = w.center.x;
        v[1] = w.center.y;
        v[2] = static_cast<float>(now - w.born);
        v[3] = w.gain;
    }
    return result;
}
namespace
{
constexpr InteractionOption parameters[] = {
    {"--mouse-radius", "Mouse radius (px)", &InteractionConfig::radius, 1, 4000, 5},
    {"--mouse-strength", "Mouse strength", &InteractionConfig::strength, 0, 4, .05f},
    {"--ripple-speed", "Ripple speed (px/s)", &InteractionConfig::speed, 1, 2000, 5},
    {"--ripple-strength", "Ripple strength", &InteractionConfig::amplitude, 0, 4, .05f},
    {"--ripple-wavelength", "Ripple wavelength (px)", &InteractionConfig::wavelength, 4, 1000, 2},
    {"--ripple-width", "Ripple width (px)", &InteractionConfig::width, 1, 1000, 2},
    {"--ripple-damping", "Ripple damping", &InteractionConfig::damping, 0, 10, .1f},
    {"--motion-distance", "Motion distance (px)", &InteractionConfig::distance, 1, 1000, 1},
    {"--motion-interval", "Motion interval (s)", &InteractionConfig::moveInterval, .01f, 10, .005f},
    {"--hold-interval", "Hold interval (s)", &InteractionConfig::holdInterval, .01f, 10, .01f},
};
constexpr std::array<std::string_view, 5> toggles{"--hover", "--move", "--click", "--hold", "--release"};
} // namespace
std::span<const InteractionOption> interactionOptions() { return parameters; }

bool isInteractionOption(std::string_view key)
{
    return key == "--interaction" || std::ranges::find(toggles, key) != toggles.end() ||
           std::ranges::find(parameters, key, &InteractionOption::key) != std::end(parameters);
}
bool setInteractionOption(InteractionConfig &c, std::string_view key, std::string_view value)
{
    if (key == "--interaction") {
        if (value == "water")
            c.preset = Preset::Water;
        else if (value == "flow")
            c.preset = Preset::Flow;
        else if (value == "none")
            c.preset = Preset::None;
        else
            return false;
        return true;
    }
    auto toggle = std::ranges::find(toggles, key);
    if (toggle != toggles.end()) {
        if (value != "on" && value != "off")
            return false;
        c.enabled[toggle - toggles.begin()] = value == "on";
        return true;
    }
    auto p = std::ranges::find(parameters, key, &InteractionOption::key);
    if (p == std::end(parameters))
        return false;
    float x{};
    const auto end = value.data() + value.size();
    auto result = std::from_chars(value.data(), end, x);
    if (result.ec != std::errc{} || result.ptr != end || !std::isfinite(x) || x < p->low || x > p->high)
        return false;
    c.*(p->field) = x;
    return true;
}
} // namespace ascii_engine
