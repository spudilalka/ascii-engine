#pragma once

#include "scene/agents.hpp"

#include <string_view>
#include <variant>

namespace ascii_engine {

using Value = std::variant<bool, int, float>;
using AgentSetting = std::variant<int AgentSettings::*, float AgentSettings::*, bool AgentSettings::*>;
struct AgentInputDefinition {
    std::string_view id;
    AgentSetting member;
    double min, max;
};
inline constexpr std::array agentInputs{
    AgentInputDefinition{"count", &AgentSettings::count, 1, maxAgents},
    AgentInputDefinition{"speed", &AgentSettings::speed, .02, .28},
    AgentInputDefinition{"turning", &AgentSettings::turning, .30, 5},
    AgentInputDefinition{"avoid_radius", &AgentSettings::avoidRadius, .04, .6},
    AgentInputDefinition{"avoid_strength", &AgentSettings::avoidStrength, 0, 4},
    AgentInputDefinition{"feed_radius", &AgentSettings::feedRadius, .05, 1.5},
    AgentInputDefinition{"feed_duration", &AgentSettings::feedDuration, .5, 20},
    AgentInputDefinition{"feed_count", &AgentSettings::feedCount, 1, maxAgents},
    AgentInputDefinition{"shoal", &AgentSettings::shoal, 0, 1}};
struct AgentDeclaration {
    uint32_t seed{};
    std::array<int, agentInputs.size()> parameters;
};

} // namespace ascii_engine
