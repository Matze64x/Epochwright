#include "app/match.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <filesystem>
#include <format>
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

std::optional<SkirmishSettings> parse_skirmish(std::string_view name)
{
	if (!name.starts_with(skirmish_prefix)) return std::nullopt;
	name.remove_prefix(skirmish_prefix.size());
	// the teams, the fog, the civilizations and the expansion were added later
	constexpr std::size_t min_value_count = 8;
	std::array<uint32_t, 12> values{};
	constexpr std::size_t fog_index = 9;
	values[fog_index] = 1;
	for (std::size_t i = 0; i < values.size(); i++)
	{
		const auto [end, error] = std::from_chars(name.data(), name.data() + name.size(), values[i]);
		if (error != std::errc()) throw std::runtime_error("The name of the skirmish is invalid");
		name.remove_prefix(std::size_t(end - name.data()));
		if (name.empty() && i + 1 >= min_value_count) break;
		const bool is_last = i + 1 == values.size();
		if (is_last != name.empty() || (!is_last && name[0] != ',')) throw std::runtime_error("The name of the skirmish is invalid");
		if (!is_last) name.remove_prefix(1);
	}
	const auto [seed, kind, side_length, player_count, resources, epoch, difficulty, is_demo, teams, has_fog, civilization, version] = values;
	const uint32_t last_epoch = version == uint32_t(formats::GameVersion::Expansion) ? space_epoch : space_epoch - 1;
	if (kind >= map_kind_names.size() || side_length < 30 || side_length > 200 || player_count < 2 || player_count > 8 || resources >= starting_resources.size() || epoch > last_epoch || version > uint32_t(formats::GameVersion::Expansion) || difficulty > 2 || teams >= teams_names.size() || (MapKind(kind) == MapKind::Space && epoch != space_epoch)) throw std::runtime_error("The name of the skirmish is invalid");
	return SkirmishSettings{
		.version = formats::GameVersion(version),
		.map = {.seed = seed, .kind = MapKind(kind), .side_length = side_length, .player_count = player_count},
		.resources = resources,
		.epoch = epoch,
		.difficulty = ai::Difficulty(difficulty),
		.teams = Teams(teams),
		.is_demo = is_demo != 0,
		.has_fog = has_fog != 0,
		.civilization = civilization
	};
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
	match.name = std::format("{}{},{},{},{},{},{},{},{},{},{},{},{}", skirmish_prefix, settings.map.seed, uint32_t(settings.map.kind), settings.map.side_length, settings.map.player_count, settings.resources, settings.epoch, uint32_t(settings.difficulty), uint32_t(settings.is_demo), uint32_t(settings.teams), uint32_t(settings.has_fog), settings.civilization, uint32_t(settings.version));
	match.has_fog = settings.has_fog;
	match.scenario = make_random_map(settings.map);
	// nature
	match.players.emplace_back();
	for (uint32_t i = 1; i <= settings.map.player_count; i++)
	{
		uint32_t team = i;
		if (settings.teams == Teams::Two) team = 1 + (i - 1) % 2;
		else if (settings.teams == Teams::AllAgainstOne) team = i == 1 ? 1 : 2;
		match.players.push_back({.team = team, .epoch = settings.epoch, .resources = starting_resources[settings.resources].resources});
		if (i > 1 || settings.is_demo) match.computers.emplace_back(sim::PlayerId(i), settings.difficulty, settings.map.seed + i);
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
	Match match{.name = std::move(found.name), .scenario = std::move(found.scenario), .players = {}, .human = std::nullopt, .computers = {}, .civilizations = {}, .script = std::nullopt};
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
