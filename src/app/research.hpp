#pragma once

#include <functional>
#include <optional>
#include <vector>

#include "app/game_data.hpp"
#include "sim/rules.hpp"

namespace app
{
// by the number of an area effect and the position of the object that gets it
using AuraMaker = std::function<std::vector<sim::Aura>(uint32_t, uint32_t)>;

// What an event of the game changes for a player, by the position of the objects in their table. None if that is nothing, or only something
// that doesn't exist here, such as prophets, calamities and tributes.
std::optional<sim::Research> make_research(const GameData& data, const sim::Rules& rules, const formats::EventEntry& event, const AuraMaker& make_auras);
} // namespace app
