#include "app/match.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <filesystem>
#include <format>
#include <span>
#include <stdexcept>
#include <utility>

#include "app/mission.hpp"
#include "app/second_match.hpp"
#include "app/second_mission.hpp"
#include "formats/ssa.hpp"

namespace app
{
namespace
{
// where the names of skirmishes on random maps have the kind of the map
constexpr uint32_t second_kind_with_territories = 1;
// what is added to the number of the teams if they start together
constexpr uint32_t together_offset = uint32_t(teams_names.size());

// that of a sequel, or else the original one, whose skirmishes tell their version themselves
formats::GameVersion find_prefix_version(std::string_view name)
{
	if (name.starts_with(second_skirmish_prefix)) return formats::GameVersion::Second;
	return name.starts_with(third_skirmish_prefix) ? formats::GameVersion::Third : formats::GameVersion::Original;
}

constexpr std::string_view scenario_extension = ".scn";

// without the directory, the language and the extension
std::string get_scenario_name(std::string_view entry_name)
{
	entry_name.remove_suffix(scenario_extension.size());
	const std::size_t start = entry_name.find_last_of("/_");
	return std::string(start == std::string_view::npos ? entry_name : entry_name.substr(start + 1));
}

struct FoundScenario
{
	std::string name;
	formats::Scenario scenario;
};

FoundScenario load_scenario(const std::filesystem::path& game_directory, const MissionName& name)
{
	std::vector<std::filesystem::path> archive_paths;
	for (const std::filesystem::directory_entry& file : std::filesystem::directory_iterator(game_directory / "Data" / "Campaigns"))
	{
		if (file.path().extension() == ".ssa" && file.path().stem().string().contains(name.campaign)) archive_paths.push_back(file.path());
	}
	std::ranges::sort(archive_paths);
	for (const std::filesystem::path& path : archive_paths)
	{
		const formats::SsaArchive archive(path);
		for (const formats::SsaArchive::Entry& entry : archive.get_entries())
		{
			if (entry.name.ends_with(scenario_extension) && entry.name.contains(name.scenario)) return {.name = std::format("{}{},{},{}", mission_prefix, uint32_t(name.version), path.stem().string(), get_scenario_name(entry.name)), .scenario = formats::read_scenario(archive.read(entry))};
		}
	}
	throw std::runtime_error(std::format("There is no scenario with \"{}\" in its name", name.scenario));
}
} // namespace

void set_teams(AllPlayerSettings& players, Teams teams)
{
	for (uint32_t i = 0; i < players.size(); i++) players[i].team = teams == Teams::Two ? 1 + i % 2 : teams == Teams::AllAgainstOne ? std::min(i, 1u) + 1 : i + 1;
}

AllPlayerSettings make_usual_players(ai::Difficulty difficulty)
{
	AllPlayerSettings players;
	for (uint32_t i = 0; i < players.size(); i++) players[i] = {.difficulty = difficulty, .color = i, .team = i + 1};
	return players;
}

bool SkirmishSettings::has_opponents() const
{
	return std::ranges::any_of(get_active(), [&](const PlayerSettings& player) { return player.team != players[0].team; });
}

SkirmishSettings read_unfinished_skirmish(std::string_view name)
{
	const auto check = [](bool is_valid)
	{
		if (!is_valid) throw std::runtime_error("The name of the skirmish is invalid");
	};
	std::string second_map;
	const formats::GameVersion prefix_version = find_prefix_version(name);
	const bool is_second = is_sequel(prefix_version);
	if (is_second)
	{
		name.remove_prefix(name.find(':') + 1);
		const std::size_t end = name.find(':');
		check(end != std::string_view::npos && end > 0);
		second_map = name.substr(0, end);
		name.remove_prefix(end + 1);
	}
	else
	{
		check(name.starts_with(skirmish_prefix));
		name.remove_prefix(skirmish_prefix.size());
	}
	// Difficulty, color and team of each player come after these, later also the kind and the civilization. Without them, everyone has the same
	// difficulty, and the teams are a usual way.
	constexpr std::size_t old_common_count = 12;
	// with the last epoch
	constexpr std::size_t common_count = 13;
	constexpr std::size_t old_values_per_player = 3;
	constexpr std::size_t values_per_player = 5;
	// the teams, the fog, the civilizations and the expansion were added later
	constexpr std::size_t min_value_count = 8;
	std::array<uint32_t, common_count + values_per_player * max_player_count> values{};
	constexpr std::size_t fog_index = 9;
	values[fog_index] = 1;
	constexpr std::size_t version_index = 11;
	if (is_second) values[version_index] = uint32_t(prefix_version);
	std::size_t count = 0;
	while (true)
	{
		check(count < values.size());
		const auto [end, error] = std::from_chars(name.data(), name.data() + name.size(), values[count]);
		check(error == std::errc());
		count++;
		name.remove_prefix(std::size_t(end - name.data()));
		if (name.empty()) break;
		check(name[0] == ',');
		name.remove_prefix(1);
	}
	const auto [seed, kind, side_length, player_count, resources, epoch, difficulty, is_demo, teams, has_fog, civilization, version] = std::to_array({values[0], values[1], values[2], values[3], values[4], values[5], values[6], values[7], values[8], values[9], values[10], values[11]});
	check(version <= uint32_t(formats::GameVersion::Third) && (is_second ? version == uint32_t(prefix_version) : !is_sequel(formats::GameVersion(version))));
	const uint32_t last_known_epoch = get_last_epoch(formats::GameVersion(version));
	check( kind < map_kind_names.size() && side_length >= 30 && side_length <= 200 && player_count >= 2 && player_count <= max_player_count && resources < starting_resources.size() && epoch <= last_known_epoch && difficulty <= 2 && teams < 2 * together_offset && (is_second ? kind <= second_kind_with_territories : MapKind(kind) != MapKind::Space || epoch == space_epoch));
	SkirmishSettings settings{
		.version = formats::GameVersion(version),
		.map = {.seed = seed, .kind = is_second ? MapKind::Continental : MapKind(kind), .side_length = side_length, .player_count = player_count},
		.second_map = std::move(second_map),
		// these maps have no kind
		.has_territories = kind == second_kind_with_territories,
		.keeps_teams_together = teams >= together_offset,
		.resources = resources,
		.epoch = epoch,
		.last_epoch = last_known_epoch,
		.players = make_usual_players(ai::Difficulty(difficulty)),
		.is_demo = is_demo != 0,
		.has_fog = has_fog != 0,
		.has_civilizations = civilization != 0
	};
	set_teams(settings.players, Teams(teams % together_offset));
	// that of the first one, once
	if (civilization > random_civilization) settings.players[0].civilization = civilization;
	const bool has_players = count > common_count;
	const std::size_t size = count == old_common_count + old_values_per_player * player_count ? old_values_per_player : values_per_player;
	const bool has_last_epoch = count == common_count || count == common_count + size * player_count;
	const std::size_t first_player = has_last_epoch ? common_count : old_common_count;
	if (has_last_epoch)
	{
		settings.last_epoch = values[common_count - 1];
		check(settings.last_epoch >= epoch && settings.last_epoch <= last_known_epoch);
	}
	if (!has_players)
	{
		check(count >= min_value_count);
		return settings;
	}
	check(count == first_player + size * player_count);
	for (uint32_t i = 0; i < player_count; i++)
	{
		const std::span<const uint32_t> player = std::span(values).subspan(first_player + size * i, size);
		check(player[0] <= 2 && player[1] < player_color_count && player[2] >= 1 && player[2] <= max_player_count);
		PlayerSettings& result = settings.players[i];
		result.difficulty = ai::Difficulty(player[0]);
		result.color = player[1];
		result.team = player[2];
		if (size == old_values_per_player) continue;
		check(player[3] <= uint32_t(PlayerSettings::Kind::Open) && player[4] >= random_civilization);
		result.kind = PlayerSettings::Kind(player[3]);
		result.civilization = player[4];
	}
	return settings;
}

std::optional<SkirmishSettings> parse_skirmish(std::string_view name)
{
	if (!is_skirmish(name)) return std::nullopt;
	SkirmishSettings settings = read_unfinished_skirmish(name);
	if (!settings.has_opponents() || std::ranges::contains(settings.get_active(), PlayerSettings::Kind::Open, &PlayerSettings::kind)) throw std::runtime_error("The name of the skirmish is invalid");
	return settings;
}

std::string write_skirmish(const SkirmishSettings& settings)
{
	// what follows the epoch and whether it is a demo was once the same for everyone
	const std::string prefix = is_sequel(settings.version) ? std::format("{}{}:", settings.version == formats::GameVersion::Third ? third_skirmish_prefix : second_skirmish_prefix, settings.second_map) : std::string(skirmish_prefix);
	const uint32_t kind = !is_sequel(settings.version) ? uint32_t(settings.map.kind) : settings.has_territories ? second_kind_with_territories : 0;
	std::string name = std::format("{}{},{},{},{},{},{},0,{},{},{},{},{},{}", prefix, settings.map.seed, kind, settings.map.side_length, settings.map.player_count, settings.resources, settings.epoch, uint32_t(settings.is_demo), settings.keeps_teams_together ? together_offset : 0, uint32_t(settings.has_fog), uint32_t(settings.has_civilizations), uint32_t(settings.version), std::clamp(settings.last_epoch, settings.epoch, std::max(get_last_epoch(settings.version), settings.epoch)));
	for (const PlayerSettings& player : settings.get_active()) name += std::format(",{},{},{},{},{}", uint32_t(player.difficulty), player.color, player.team, uint32_t(player.kind), player.civilization);
	return name;
}

formats::GameVersion get_version(std::string_view name)
{
	return is_skirmish(name) ? read_unfinished_skirmish(name).version : parse_mission(name).version;
}

MissionName parse_mission(std::string_view name)
{
	if (!name.starts_with(mission_prefix)) return {.scenario = std::string(name)};
	name.remove_prefix(mission_prefix.size());
	const std::size_t first = name.find(',');
	const std::size_t second = first == std::string_view::npos ? first : name.find(',', first + 1);
	if (second == std::string_view::npos || first != 1 || (name[0] < '0' || name[0] > '2')) throw std::runtime_error("The name of the mission is invalid");
	return {.version = formats::GameVersion(name[0] - '0'), .campaign = std::string(name.substr(first + 1, second - first - 1)), .scenario = std::string(name.substr(second + 1))};
}

bool is_mission(std::string_view name)
{
	return !is_skirmish(name);
}

bool is_skirmish(std::string_view name)
{
	return name.starts_with(skirmish_prefix) || is_sequel(find_prefix_version(name));
}

Match make_skirmish(const SkirmishSettings& settings, const GameData& data, const GameRules& rules, sim::PlayerId human)
{
	const std::span<const PlayerSettings> players = settings.get_active();
	if (settings.has_civilizations && !rules.civilizations.empty() && std::ranges::any_of(players, [&](const PlayerSettings& player) { return player.civilization >= first_civilization + rules.civilizations.size(); })) throw std::runtime_error("There is no such civilization");
	Match match;
	match.name = write_skirmish(settings);
	match.has_fog = settings.has_fog;
	match.last_epoch = settings.last_epoch;
	const bool is_second = is_sequel(settings.version);
	// by player, without nature
	std::vector<uint32_t> civilizations;
	if (settings.has_civilizations && !rules.civilizations.empty())
	{
		std::vector<std::optional<uint32_t>> wishes;
		for (const PlayerSettings& player : players) wishes.push_back(player.civilization < first_civilization ? std::nullopt : std::optional(player.civilization - first_civilization));
		civilizations = choose_civilizations(rules.civilizations, wishes, settings.epoch, settings.map.seed);
	}
	std::vector<uint32_t> teams;
	for (const PlayerSettings& player : players) teams.push_back(player.team);
	if (is_second)
	{
		std::vector<uint32_t> regions(players.size(), 0);
		std::ranges::transform(civilizations, regions.begin(), [&](uint32_t civilization) { return rules.civilizations[civilization].region; });
		match.second_map = std::make_shared<const formats::SecondMap>(load_second_map(data.game_directory, settings.second_map));
		match.scenario = make_second_scenario(data, rules, *match.second_map, regions, settings.epoch, settings.map.seed, settings.has_territories, settings.keeps_teams_together ? teams : std::vector<uint32_t>());
	}
	else
	{
		RandomMapSettings map = settings.map;
		map.teams = std::move(teams);
		map.keeps_teams_together = settings.keeps_teams_together;
		match.scenario = make_random_map(map);
	}
	// nature
	match.players.emplace_back();
	match.colors.push_back(0);
	match.difficulties.push_back(ai::Difficulty::Normal);
	if (!settings.is_demo) match.human = human;
	for (uint32_t i = 1; i <= players.size(); i++)
	{
		const PlayerSettings& player = players[i - 1];
		match.players.push_back({.team = player.team, .epoch = settings.epoch, .resources = (is_second ? second_starting_resources : starting_resources)[settings.resources].resources});
		for (std::size_t resource = 0; resource < sim::resource_count; resource++)
		{
			if (rules.rules.is_unused[resource]) match.players.back().resources[resource] = 0;
		}
		match.colors.push_back(player.color);
		match.difficulties.push_back(player.difficulty);
		const bool is_person = !settings.is_demo && (i == human || player.kind == PlayerSettings::Kind::Person);
		if (!is_person) match.computers.push_back(make_computer(settings.map.seed, sim::PlayerId(i), player.difficulty));
	}
	match.civilizations.resize(match.players.size());
	if (!settings.has_civilizations || rules.civilizations.empty())
	{
		// so that everybody has the same wonders, or everything in the third game
		for (std::size_t i = 1; is_second && i < match.players.size(); i++) match.players[i].civilization.groups = {0};
		return match;
	}
	for (std::size_t i = 0; i < civilizations.size(); i++)
	{
		match.civilizations[i + 1] = civilizations[i];
		match.players[i + 1].civilization = rules.civilizations[civilizations[i]].bonuses;
	}
	return match;
}

ai::ComputerPlayer make_computer(uint32_t seed, sim::PlayerId player, ai::Difficulty difficulty)
{
	return ai::ComputerPlayer(player, difficulty, seed + player);
}

void replace_person(Match& match, sim::PlayerId player, uint32_t seed)
{
	// somebody who wanted to come back has left again
	if (std::ranges::contains(match.computers, player, &ai::ComputerPlayer::get_player)) return;
	match.computers.push_back(make_computer(seed, player, match.difficulties.at(player)));
}

void return_person(Match& match, sim::PlayerId player)
{
	std::erase_if(match.computers, [&](const ai::ComputerPlayer& computer) { return computer.get_player() == player; });
}

Match make_match(const GameData& data, const GameRules& rules, std::string_view name)
{
	if (const std::optional<SkirmishSettings> skirmish = parse_skirmish(name)) return make_skirmish(*skirmish, data, rules);
	const MissionName mission = parse_mission(name);
	if (mission.version == formats::GameVersion::Second) return make_second_mission(data, rules, mission);
	FoundScenario found = load_scenario(mission.version == formats::GameVersion::Expansion ? data.expansion_directory.value_or(data.game_directory) : data.game_directory, mission);
	Match match{.name = std::move(found.name), .scenario = std::move(found.scenario), .players = {}, .human = std::nullopt, .computers = {}, .difficulties = {}, .civilizations = {}, .colors = {}, .script = std::nullopt};
	match.colors.push_back(0);
	for (uint32_t i = 0; i < player_color_count; i++) match.colors.push_back(i);
	if (!match.scenario.script || match.scenario.players.empty()) return match;
	match.players = make_mission_players(match.scenario, rules);
	match.script = make_script(match.scenario, data, rules, match.players.size());
	match.human = mission_human;
	match.civilizations.resize(match.players.size());
	for (std::size_t i = mission_human + 1; i < match.players.size(); i++) match.computers.emplace_back(sim::PlayerId(i), ai::Difficulty::Normal, uint32_t(i));
	return match;
}

sim::Setup make_setup(const Match& match, const GameRules& rules)
{
	sim::Setup setup = make_setup(match.scenario, rules, match.players);
	setup.script = match.script;
	if (match.mission) setup.make_mission = [data = match.mission] { return std::make_unique<script::CampaignMission>(data); };
	setup.rules.last_epoch = match.last_epoch;
	return setup;
}
} // namespace app
