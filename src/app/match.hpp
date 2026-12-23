#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ai/computer_player.hpp"
#include "app/game_data.hpp"
#include "app/game_setup.hpp"
#include "app/random_map.hpp"
#include "formats/scenario.hpp"
#include "sim/world.hpp"

namespace app
{
// what the names of matches on random maps start with
inline constexpr std::string_view skirmish_prefix = "skirmish:";

enum class Teams : uint32_t
{
	None,
	Two,
	// against the human
	AllAgainstOne
};

constexpr std::array<const char*, 3> teams_names{"Everyone for themselves", "Two teams", "All against you"};

// SkirmishSettings::civilization; higher values are those of the game
constexpr uint32_t no_civilizations = 0;
constexpr uint32_t random_civilization = 1;
constexpr uint32_t first_civilization = 2;

// only in the expansion
constexpr uint32_t space_epoch = 14;

struct SkirmishSettings
{
	formats::GameVersion version = formats::GameVersion::Original;
	RandomMapSettings map;
	// in starting_resources
	uint32_t resources = 0;
	uint32_t epoch = 0;
	ai::Difficulty difficulty = ai::Difficulty::Normal;
	Teams teams = Teams::None;
	// no human player, to watch
	bool is_demo = false;
	bool has_fog = true;
	// of the human; the computer players get random ones, unless nobody has any
	uint32_t civilization = no_civilizations;
};

// everything that a game starts with
struct Match
{
	// what make_match() needs to make the same one again
	std::string name;
	formats::Scenario scenario;
	std::vector<sim::Setup::Player> players;
	// none controls all of them
	std::optional<sim::PlayerId> human;
	std::vector<ai::ComputerPlayer> computers;
	bool has_fog = true;
	// by player, in GameRules::civilizations
	std::vector<std::optional<uint32_t>> civilizations;
};

// what the name of a skirmish stands for; none if it is another name, a std::runtime_error if it is invalid
std::optional<SkirmishSettings> parse_skirmish(std::string_view name);
// whose data a match with this name needs; throws like parse_skirmish()
formats::GameVersion get_version(std::string_view name);
// against the computer on a random map; the human is player 1
Match make_skirmish(const SkirmishSettings& settings, const GameRules& rules);
// The map of the first scenario in the campaigns with this in its name, or a skirmish if it is the name of one. Throws a
// std::runtime_error if there is none.
Match make_match(const GameData& data, const GameRules& rules, std::string_view name);
sim::Setup make_setup(const Match& match, const GameRules& rules);
} // namespace app
