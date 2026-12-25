#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "ai/computer_player.hpp"
#include "app/game_data.hpp"
#include "app/game_setup.hpp"
#include "app/random_map.hpp"
#include "formats/scenario.hpp"
#include "formats/second_map.hpp"
#include "script/campaign_mission.hpp"
#include "sim/world.hpp"

namespace app
{
// what the names of matches on random maps start with
inline constexpr std::string_view skirmish_prefix = "skirmish:";
// Those in Empire Earth II, followed by the name of the map, another colon and the numbers of a skirmish.
inline constexpr std::string_view second_skirmish_prefix = "second:";
// the same for Empire Earth III
inline constexpr std::string_view third_skirmish_prefix = "third:";
// and those of missions, followed by the version of the game (2 for Empire Earth II), the name of the campaign's file and that of the scenario
inline constexpr std::string_view mission_prefix = "mission:";

constexpr uint32_t max_player_count = 8;
// what players can choose from, the first ones of GameData::colors
constexpr uint32_t player_color_count = 16;

// PlayerSettings::civilization; higher values are those of the game
constexpr uint32_t random_civilization = 1;
constexpr uint32_t first_civilization = 2;

struct PlayerSettings
{
	enum class Kind : uint32_t
	{
		Computer,
		Person,
		// a person can still join
		Open
	};
	// that of the first one doesn't matter in a game with one person
	Kind kind = Kind::Computer;
	// of the computer, if it plays
	ai::Difficulty difficulty = ai::Difficulty::Normal;
	uint32_t color = 0;
	// from 1; those with the same one are allies
	uint32_t team = 1;
	uint32_t civilization = random_civilization;

	bool operator==(const PlayerSettings&) const = default;
};
using AllPlayerSettings = std::array<PlayerSettings, max_player_count>;

// usual ways to make teams
enum class Teams : uint32_t
{
	None,
	Two,
	// against the first player
	AllAgainstOne
};

constexpr std::array<const char*, 3> teams_names{"Everyone for themselves", "Two teams", "All against you"};

void set_teams(AllPlayerSettings& players, Teams teams);
// each with a color of its own, and without allies
AllPlayerSettings make_usual_players(ai::Difficulty difficulty = ai::Difficulty::Normal);

// only in the expansion
constexpr uint32_t space_epoch = 14;
// that one can play in
constexpr uint32_t get_last_epoch(formats::GameVersion version)
{
	constexpr uint32_t last_of_third_game = 4;
	return version == formats::GameVersion::Original ? space_epoch - 1 : version == formats::GameVersion::Third ? last_of_third_game : space_epoch;
}

struct SkirmishSettings
{
	formats::GameVersion version = formats::GameVersion::Original;
	RandomMapSettings map;
	// instead of a random one, only for Empire Earth II and III
	std::string second_map;
	// on those maps: players only build in the territories that they claim with a city center
	bool has_territories = true;
	// those of a team start close to each other; some random maps always do that
	bool keeps_teams_together = true;
	// in starting_resources
	uint32_t resources = 0;
	uint32_t epoch = 0;
	// nobody gets further
	uint32_t last_epoch = space_epoch;
	// only as many as play; the first one is the human
	AllPlayerSettings players = make_usual_players();
	// no human player, to watch
	bool is_demo = false;
	bool has_fog = true;
	// otherwise nobody has any
	bool has_civilizations = true;

	// otherwise nobody would have to be beaten
	bool has_opponents() const;
	std::span<PlayerSettings> get_active() { return std::span(players).first(map.player_count); }
	std::span<const PlayerSettings> get_active() const { return std::span(players).first(map.player_count); }

	bool operator==(const SkirmishSettings&) const = default;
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
	// by player, of the computer that plays or would replace the person
	std::vector<ai::Difficulty> difficulties;
	bool has_fog = true;
	uint32_t last_epoch = UINT32_MAX;
	// by player, in GameRules::civilizations
	std::vector<std::optional<uint32_t>> civilizations;
	// by player, in GameData::colors; that of nature doesn't matter
	std::vector<uint32_t> colors;
	// only for missions
	std::optional<sim::Script> script;
	// what the scenario is made from in Empire Earth II, for the look of its ground
	std::shared_ptr<const formats::SecondMap> second_map{};
	// for its missions; the script is empty then
	std::shared_ptr<const script::MissionData> mission{};
	// by player, only for them
	std::vector<std::string> player_names{};
};

// what the name of a skirmish stands for; none if it is another name, a std::runtime_error if it is invalid
std::optional<SkirmishSettings> parse_skirmish(std::string_view name);
// the opposite; while people still choose, it doesn't have to be a possible game
std::string write_skirmish(const SkirmishSettings& settings);
// throws a std::runtime_error if the numbers are invalid
SkirmishSettings read_unfinished_skirmish(std::string_view name);
// whose data a match with this name needs; throws like parse_skirmish()
formats::GameVersion get_version(std::string_view name);
// in Empire Earth II
// whether it isn't a mission, in any of the games
bool is_skirmish(std::string_view name);
// The human is the one at this machine. Throws a std::runtime_error if the map isn't there or doesn't have enough places.
Match make_skirmish(const SkirmishSettings& settings, const GameData& data, const GameRules& rules, sim::PlayerId human = 1);
// one that plays, or that replaces a person who has left
ai::ComputerPlayer make_computer(uint32_t seed, sim::PlayerId player, ai::Difficulty difficulty);
// a computer goes on for a person
void replace_person(Match& match, sim::PlayerId player, uint32_t seed);
// a person who is back plays instead of the computer again
void return_person(Match& match, sim::PlayerId player);
// Which mission a name stands for; those that are too short to tell mean the first one that has them in its name, in the original's campaigns.
struct MissionName
{
	formats::GameVersion version = formats::GameVersion::Original;
	std::string campaign;
	std::string scenario;
};
MissionName parse_mission(std::string_view name);
// whether the rules have to be those for missions
bool is_mission(std::string_view name);
// A mission or a skirmish. Throws a std::runtime_error if there is none with that name.
Match make_match(const GameData& data, const GameRules& rules, std::string_view name);
sim::Setup make_setup(const Match& match, const GameRules& rules);
} // namespace app
