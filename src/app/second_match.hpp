#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "app/game_data.hpp"
#include "app/game_setup.hpp"
#include "formats/scenario.hpp"
#include "formats/second_map.hpp"

namespace app
{
// A map of Empire Earth II for a skirmish.
struct SecondMapInfo
{
	// of its file, without the extension
	std::string name;
	std::filesystem::path path;
	uint32_t max_players;
};

// those that have places to start, by name; what can't be read is left out
std::vector<SecondMapInfo> find_second_maps(const std::filesystem::path& game_directory);
// throws a std::runtime_error if there is none with this name
formats::SecondMap load_second_map(const std::filesystem::path& game_directory, std::string_view name);
// The map with a town for each player at one of the places to start, which depends on the seed. Without territories, everybody can build everywhere. Throws if there aren't enough.
formats::Scenario make_second_scenario(const GameData& data, const GameRules& rules, const formats::SecondMap& map, uint32_t player_count, uint32_t epoch, uint32_t seed, bool has_territories);

// The map of a mission with everything on it, and which entity each of its units becomes. The epochs are by player.
struct SecondMissionScenario
{
	formats::Scenario scenario;
	std::map<uint32_t, sim::EntityId> units;
};
SecondMissionScenario make_second_mission_scenario(const GameData& data, const GameRules& rules, const formats::SecondMap& map, const std::vector<uint32_t>& epochs);
} // namespace app
