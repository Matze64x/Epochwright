#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "app/game_data.hpp"
#include "sim/rules.hpp"

namespace app
{
// one of those that come with the game
struct GameCivilization
{
	std::string name;
	// the epochs that it is meant for
	std::string period;
	uint32_t first_epoch;
	uint32_t last_epoch;
	sim::Civilization bonuses;
	// for the player, a line for each group of units
	std::vector<std::string> descriptions;
};

// the positions of the objects in a set of units and in those that continue it
std::vector<uint32_t> find_types_in_set(const GameData& data, uint32_t set_number);

// Without the bonuses that make no difference in these rules. Their order only depends on the game's table, as skirmishes refer to it.
std::vector<GameCivilization> make_civilizations(const GameData& data, const sim::Rules& rules);
// One for each player, all different as long as there are enough, and suitable for the epoch. The first players can have a certain one.
std::vector<uint32_t> choose_civilizations(const std::vector<GameCivilization>& civilizations, std::optional<uint32_t> first, uint32_t player_count, uint32_t epoch, uint32_t seed);
} // namespace app
