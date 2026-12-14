#pragma once
#include <array>
#include <optional>
#include <span>
#include <string_view>

namespace ascii_engine
{

enum class Preset { None, Water, Flow };
enum class Hover { Repel, Vortex };
enum class Wave { Disabled, Ripple, Shock };
enum class Button { Left, Right, Middle };
enum Trigger { Hovering, Movement, Press, Hold, Release };
struct InteractionConfig {
    Preset preset = Preset::None;
    std::array<bool, 5> enabled{true, true, true, true, false};
    Hover waterHover = Hover::Repel;
    Hover flowHover = Hover::Vortex;
    Wave move = Wave::Ripple;
    std::array<Wave, 3> press{Wave::Ripple, Wave::Shock, Wave::Disabled};
    std::array<Wave, 3> hold{Wave::Ripple, Wave::Disabled, Wave::Disabled};
    std::array<Wave, 3> release{Wave::Shock, Wave::Disabled, Wave::Disabled};
    float radius = 150, strength = 0.55f, speed = 170, amplitude = 1, wavelength = 48, width = 72,
          damping = 1, distance = 18, moveInterval = 0.075f, holdInterval = 0.32f;
};
// Coordinates are physical pixels from the top-left of the complete-cell grid.
struct Point {
    float x{}, y{};
};
struct Geometry {
    int logicalW{}, logicalH{}, pixelW{}, pixelH{}, gridW{}, gridH{};
    std::optional<Point> map(Point logical) const;
};
inline constexpr int maxWaves = 16;
inline constexpr float waveLifetime = 3;
struct InteractionFrame {
    Preset preset{};
    Point cursor{};
    float influence{};
    int count{};
    // x, y, active age, signed gain (negative selects shockwave)
    std::array<float, 4 * maxWaves> waves{};
};
struct Interaction {
    InteractionConfig config;
    explicit Interaction(InteractionConfig settings = {}) : config(settings) {}
    void pointer(std::optional<Point> position, double now, bool motion, bool keepButtons = false);
    bool button(Button button, bool down, double now);
    void cancelInput();
    void switchPreset(Preset preset);
    InteractionFrame frame(double now);

  private:
    struct Impulse {
        Point center;
        double born;
        float gain;
    };
    std::array<Impulse, maxWaves> waves_{};
    int count_{};
    std::optional<Point> target_, lastMove_;
    Point cursor_{};
    float influence_{};
    bool initialized_{};
    double lastSmooth_{}, lastEmit_{};
    std::array<bool, 3> held_{};
    std::array<double, 3> nextHold_{};
    void smooth(double now);
    void expire(double now);
    void emit(Wave kind, float gain, double now);
};
struct InteractionOption {
    std::string_view key, label;
    float InteractionConfig::*field;
    float low, high, step;
};
std::span<const InteractionOption> interactionOptions();
bool setInteractionOption(InteractionConfig &, std::string_view key, std::string_view value);
bool isInteractionOption(std::string_view key);
} // namespace ascii_engine
