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
#include "formats/ssa.hpp"

namespace app
{
namespace
{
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
	return std::ranges::any_of(std::span(players).first(map.player_count), [&](const PlayerSettings& player) { return player.team != players[0].team; });
}

std::optional<SkirmishSettings> parse_skirmish(std::string_view name)
{
	if (!name.starts_with(skirmish_prefix)) return std::nullopt;
	name.remove_prefix(skirmish_prefix.size());
	const auto check = [](bool is_valid)
	{
		if (!is_valid) throw std::runtime_error("The name of the skirmish is invalid");
	};
	// Difficulty, color and team of each player come after these. Without them, everyone has the same difficulty, and the teams are a usual way.
	constexpr std::size_t common_count = 12;
	constexpr std::size_t values_per_player = 3;
	// the teams, the fog, the civilizations and the expansion were added later
	constexpr std::size_t min_value_count = 8;
	std::array<uint32_t, common_count + values_per_player * max_player_count> values{};
	constexpr std::size_t fog_index = 9;
	values[fog_index] = 1;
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
	const uint32_t last_epoch = version == uint32_t(formats::GameVersion::Expansion) ? space_epoch : space_epoch - 1;
	check(kind < map_kind_names.size() && side_length >= 30 && side_length <= 200 && player_count >= 2 && player_count <= max_player_count && resources < starting_resources.size() && epoch <= last_epoch && version <= uint32_t(formats::GameVersion::Expansion) && difficulty <= 2 && teams < teams_names.size() && (MapKind(kind) != MapKind::Space || epoch == space_epoch));
	SkirmishSettings settings{
		.version = formats::GameVersion(version),
		.map = {.seed = seed, .kind = MapKind(kind), .side_length = side_length, .player_count = player_count},
		.resources = resources,
		.epoch = epoch,
		.players = make_usual_players(ai::Difficulty(difficulty)),
		.is_demo = is_demo != 0,
		.has_fog = has_fog != 0,
		.civilization = civilization
	};
	set_teams(settings.players, Teams(teams));
	if (count <= common_count)
	{
		check(count >= min_value_count);
		return settings;
	}
	check(count == common_count + values_per_player * player_count);
	for (uint32_t i = 0; i < player_count; i++)
	{
		const std::span<const uint32_t> player = std::span(values).subspan(common_count + values_per_player * i, values_per_player);
		check(player[0] <= 2 && player[1] < player_color_count && player[2] >= 1 && player[2] <= max_player_count);
		settings.players[i] = {.difficulty = ai::Difficulty(player[0]), .color = player[1], .team = player[2]};
	}
	check(settings.has_opponents());
	return settings;
}

formats::GameVersion get_version(std::string_view name)
{
	const std::optional<SkirmishSettings> skirmish = parse_skirmish(name);
	return skirmish ? skirmish->version : parse_mission(name).version;
}

MissionName parse_mission(std::string_view name)
{
	if (!name.starts_with(mission_prefix)) return {.scenario = std::string(name)};
	name.remove_prefix(mission_prefix.size());
	const std::size_t first = name.find(',');
	const std::size_t second = first == std::string_view::npos ? first : name.find(',', first + 1);
	if (second == std::string_view::npos || first != 1 || (name[0] != '0' && name[0] != '1')) throw std::runtime_error("The name of the mission is invalid");
	return {.version = formats::GameVersion(name[0] - '0'), .campaign = std::string(name.substr(first + 1, second - first - 1)), .scenario = std::string(name.substr(second + 1))};
}

bool is_mission(std::string_view name)
{
	return !name.starts_with(skirmish_prefix);
}

Match make_skirmish(const SkirmishSettings& settings, const GameRules& rules)
{
	if (settings.civilization >= first_civilization + rules.civilizations.size()) throw std::runtime_error("There is no such civilization");
	Match match;
	// what follows the epoch and whether it is a demo was once the same for everyone
	match.name = std::format("{}{},{},{},{},{},{},0,{},0,{},{},{}", skirmish_prefix, settings.map.seed, uint32_t(settings.map.kind), settings.map.side_length, settings.map.player_count, settings.resources, settings.epoch, uint32_t(settings.is_demo), uint32_t(settings.has_fog), settings.civilization, uint32_t(settings.version));
	const std::span<const PlayerSettings> players = std::span(settings.players).first(settings.map.player_count);
	for (const PlayerSettings& player : players) match.name += std::format(",{},{},{}", uint32_t(player.difficulty), player.color, player.team);
	match.has_fog = settings.has_fog;
	match.scenario = make_random_map(settings.map);
	// nature
	match.players.emplace_back();
	match.colors.push_back(0);
	for (uint32_t i = 1; i <= players.size(); i++)
	{
		const PlayerSettings& player = players[i - 1];
		match.players.push_back({.team = player.team, .epoch = settings.epoch, .resources = starting_resources[settings.resources].resources});
		match.colors.push_back(player.color);
		if (i > 1 || settings.is_demo) match.computers.emplace_back(sim::PlayerId(i), player.difficulty, settings.map.seed + i);
	}
	if (!settings.is_demo) match.human = sim::PlayerId(1);
	match.civilizations.resize(match.players.size());
	if (settings.civilization == no_civilizations) return match;
	const std::optional<uint32_t> first = settings.civilization == random_civilization ? std::nullopt : std::optional(settings.civilization - first_civilization);
	const std::vector<uint32_t> civilizations = choose_civilizations(rules.civilizations, first, settings.map.player_count, settings.epoch, settings.map.seed);
	for (std::size_t i = 0; i < civilizations.size(); i++)
	{
		match.civilizations[i + 1] = civilizations[i];
		match.players[i + 1].civilization = rules.civilizations[civilizations[i]].bonuses;
	}
	return match;
}

Match make_match(const GameData& data, const GameRules& rules, std::string_view name)
{
	if (const std::optional<SkirmishSettings> skirmish = parse_skirmish(name)) return make_skirmish(*skirmish, rules);
	const MissionName mission = parse_mission(name);
	FoundScenario found = load_scenario(mission.version == formats::GameVersion::Expansion ? data.expansion_directory.value_or(data.game_directory) : data.game_directory, mission);
	Match match{.name = std::move(found.name), .scenario = std::move(found.scenario), .players = {}, .human = std::nullopt, .computers = {}, .civilizations = {}, .colors = {}, .script = std::nullopt};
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
	return setup;
}
} // namespace app
