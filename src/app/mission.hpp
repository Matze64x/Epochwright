#pragma once

#include <cstdint>
#include <vector>

#include "app/game_data.hpp"
#include "app/game_setup.hpp"
#include "formats/scenario.hpp"
#include "sim/script.hpp"
#include "sim/world.hpp"

namespace app
{
// the player in every mission that is a human
constexpr sim::PlayerId mission_human = 1;

// What the players of a scenario start with, those that have or get anything. Nature is the first one.
std::vector<sim::Setup::Player> make_mission_players(const formats::Scenario& scenario, const GameRules& rules);
// The triggers of a scenario for the simulation. Conditions, effects and areas have the same positions as in the scenario's script. The entities have to
// be in the order of the scenario's objects.
sim::Script make_script(const formats::Scenario& scenario, const GameData& data, const GameRules& rules, std::size_t player_count);
} // namespace app
