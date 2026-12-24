#include "app/second_mission.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <system_error>
#include <utility>

#include <spdlog/spdlog.h>

#include "app/second_game.hpp"
#include "app/second_match.hpp"
#include "formats/archive_helpers.hpp"
#include "formats/ddf.hpp"
#include "formats/library_image.hpp"

namespace app
{
namespace
{
constexpr std::string_view campaign_set = "EE";
constexpr std::string_view campaign_type = "Campaign";
constexpr std::string_view scenario_type = "Scenario";
constexpr std::string_view map_directory = "scenario";
// The numbers of the maps for them. Those of the first game's order are in second_rules.
constexpr std::array<std::string_view, 14> civilization_names{"German", "English", "Roman", "American", "Greek", "Chinese", "Korean", "Japanese", "Egyptian", "Turkish", "Babylonian", "Inca", "Aztec", "Mayan"};

std::string read_word(const formats::DdfObject& object, std::string_view name)
{
	const formats::DdfValue* const value = object.value.find(name);
	return value ? value->text : std::string();
}

std::vector<std::string> read_words(const formats::DdfValue* value)
{
	std::vector<std::string> words;
	if (!value) return words;
	for (const formats::DdfValue& item : value->items) words.push_back(item.text);
	return words;
}

// on systems that tell upper case from lower case, too
std::filesystem::path find_file(const std::filesystem::path& directory, std::string_view name)
{
	std::error_code error;
	for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(directory, error))
	{
		if (formats::is_same_name(entry.path().filename().string(), name)) return entry.path();
	}
	return directory / name;
}

std::vector<char> read_bytes(const std::filesystem::path& path)
{
	std::ifstream file(path, std::ios::binary);
	std::vector<char> bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
	if (!file) throw std::runtime_error(std::format("Failed to read {}", path.string()));
	return bytes;
}

// What the tables say about sets of units: a list of types, those based on some, and what they can do or how they move.
class Attributes
{
public:
	Attributes(const SecondGameModels& tables, const GameData& data, const sim::Rules& rules) : tables(tables)
	{
		for (std::size_t i = 0; i < rules.types.size() && i < data.objects.size(); i++) names.push_back(data.objects[i].name);
	}

	std::vector<bool> find(const formats::DdfObject& attribute) const
	{
		const std::string mode = read_word(attribute, "MaskMode");
		const std::vector<std::string> families = read_words(attribute.value.find("UnitTypeFamilies"));
		const std::vector<std::string> instances = read_words(attribute.value.find("UnitTypeInstances"));
		const std::vector<std::string> movements = read_words(attribute.value.find("MovementMask"));
		const std::vector<std::string> abilities = read_words(attribute.value.find("AbilityMask"));
		const std::vector<std::string> classes = read_words(attribute.value.find("RPSMask"));
		std::vector<bool> result;
		for (const std::string& name : names)
		{
			const auto fits = [&](const std::vector<std::string>& mask, const auto& has)
			{
				if (mask.empty()) return true;
				if (formats::is_same_name(mode, "All")) return std::ranges::all_of(mask, has);
				return std::ranges::any_of(mask, has) != formats::is_same_name(mode, "NotAny");
			};
			bool is_member = true;
			if (!families.empty() || !instances.empty())
			{
				is_member = std::ranges::any_of(families, [&](const std::string& family) { return tables.is_a(name, family); });
				is_member |= std::ranges::any_of(instances, [&](const std::string& instance) { return formats::is_same_name(name, instance); });
			}
			is_member = is_member && fits(movements, [&](const std::string& movement) { return has_value(name, "moveType", movement); });
			is_member = is_member && fits(classes, [&](const std::string& combat_class) { return has_value(name, "rps", combat_class); });
			is_member = is_member && fits(abilities, [&](const std::string& ability) { return has_ability(name, ability); });
			result.push_back(is_member);
		}
		return result;
	}

private:
	const SecondGameModels& tables;
	std::vector<std::string> names;

	// some have the name of the value in the program, such as kUnitMoveType_Wheeled
	bool has_value(const std::string& type, std::string_view property, std::string_view wanted) const
	{
		const formats::DdfValue* const value = tables.find_property(type, property);
		if (!value) return false;
		const std::string_view text = value->text;
		const std::size_t prefix = text.starts_with("k") ? text.find('_') : std::string_view::npos;
		std::string name(prefix == std::string_view::npos ? text : text.substr(prefix + 1));
		std::erase(name, '_');
		return formats::is_same_name(name, wanted);
	}

	bool has_ability(const std::string& type, std::string_view ability) const
	{
		constexpr std::string_view movement = "Movement";
		return tables.find_ability(type, ability == movement ? std::string_view("Move") : ability) != nullptr;
	}
};

script::MissionObjective read_objective(const formats::DdfObject& object)
{
	using Objective = script::MissionObjective;
	Objective objective{.id = object.name, .name = read_word(object, "name"), .description = read_word(object, "description")};
	const std::string kind = read_word(object, "type");
	objective.kind = formats::is_same_name(kind, "Lose") ? Objective::Kind::Lose : formats::is_same_name(kind, "Secondary") ? Objective::Kind::Secondary : Objective::Kind::Primary;
	objective.state = read_word(object, "startHidden") == "1" ? Objective::State::Hidden : Objective::State::Open;
	objective.units = read_words(object.value.find("targetUnits"));
	objective.areas = read_words(object.value.find("targetAreas"));
	objective.territories = read_words(object.value.find("targetTerritories"));
	if (const formats::DdfValue* const places = object.value.find("targetLocations"))
	{
		for (const formats::DdfValue& place : places->items)
		{
			const formats::DdfValue* const x = place.find("x");
			const formats::DdfValue* const y = place.find("y");
			if (x && y) objective.places.push_back({x->get_number(), y->get_number()});
		}
	}
	return objective;
}

void add_techs(script::MissionData& mission, const GameData& data, const GameRules& rules)
{
	for (std::size_t i = 0; i < rules.rules.techs.size(); i++)
	{
		const sim::Tech& tech = rules.rules.techs[i];
		// the nodes of the tree that start an epoch are counted from 1
		if (tech.advances_epoch()) mission.techs[std::format("main{}", tech.first_epoch + 2)].push_back(uint32_t(i));
		else if (tech.type) mission.techs[script::to_lower(data.objects[*tech.type].name)].push_back(uint32_t(i));
		else if (tech.research) mission.techs[script::to_lower(rules.techs[i]->name)].push_back(uint32_t(i));
	}
}

void add_types(script::MissionData& mission, const GameData& data, const GameRules& rules)
{
	const SecondGameModels& tables = *data.second_game;
	std::vector<uint32_t> epochs(rules.rules.types.size());
	for (const sim::Tech& tech : rules.rules.techs)
	{
		if (tech.type) epochs[*tech.type] = tech.first_epoch;
	}
	for (std::size_t i = 0; i < rules.rules.types.size() && i < data.objects.size(); i++) mission.types[script::to_lower(data.objects[i].name)].push_back({.epoch = epochs[i], .type = uint32_t(i)});
	// so that the newest one is the last
	for (auto& [name, versions] : mission.types) std::ranges::stable_sort(versions, {}, &script::MissionData::Version::epoch);
	const Attributes attributes(tables, data, rules.rules);
	for (const formats::DdfObject* const attribute : tables.find_objects("UnitTypeAttribute")) mission.attributes.emplace(script::to_lower(attribute->name), attributes.find(*attribute));
}
} // namespace

std::string get_plain_text(const std::map<std::string, std::string>& texts, std::string_view key)
{
	const auto text = texts.find(formats::normalize_entry_name(key));
	if (text == texts.end()) return std::string(key);
	std::string plain;
	bool is_tag = false;
	for (std::size_t i = 0; i < text->second.size(); i++)
	{
		const char c = text->second[i];
		if (c == '<') is_tag = true;
		// lines are separated by "\n", as in a program
		else if (!is_tag && c == '\\' && i + 1 < text->second.size() && text->second[i + 1] == 'n')
		{
			plain += '\n';
			i++;
		}
		else if (!is_tag) plain += c;
		if (c == '>') is_tag = false;
	}
	return plain;
}

std::vector<Campaign> find_second_campaigns(const SecondGameModels& tables, const std::map<std::string, std::string>& texts)
{
	std::vector<Campaign> campaigns;
	const formats::DdfObject* const set = tables.find_object("CampaignSet", campaign_set);
	if (!set) return campaigns;
	for (const std::string& name : read_words(set->value.find("campaigns")))
	{
		const formats::DdfObject* const object = tables.find_object(campaign_type, name);
		// they explain an interface that we don't have
		if (!object || name == "Tutorials") continue;
		Campaign campaign{.version = formats::GameVersion::Second, .path = {}, .title = get_plain_text(texts, read_word(*object, "name")), .missions = {}};
		for (const std::string& mission : read_words(object->value.find("scenarios")))
		{
			const formats::DdfObject* const scenario = tables.find_object(scenario_type, mission);
			if (!scenario) continue;
			// what the player would need for it isn't there in the original either
			if (mission == "ThreeKingdoms_Wu") continue;
			campaign.missions.push_back({.match_name = std::format("{}2,{},{}", mission_prefix, name, mission), .title = get_plain_text(texts, read_word(*scenario, "name"))});
		}
		if (!campaign.missions.empty()) campaigns.push_back(std::move(campaign));
	}
	return campaigns;
}

SecondBriefing read_second_briefing(const SecondGameModels& tables, const std::map<std::string, std::string>& texts, std::string_view mission)
{
	const formats::DdfObject* const scenario = tables.find_object(scenario_type, mission);
	if (!scenario) return {};
	const auto read = [&](std::string_view name)
	{
		const std::string key = read_word(*scenario, name);
		return key.empty() ? std::string() : get_plain_text(texts, key);
	};
	return {.title = read("name"), .text = read("briefing"), .hints = read("hints"), .victory = read("victory"), .loss = read("loss"), .history = read("historicalInfo"), .picture = read_word(*scenario, "sprite")};
}

Match make_second_mission(const GameData& data, const GameRules& rules, const MissionName& name)
{
	if (!data.second_game) throw std::runtime_error("This mission is one of Empire Earth II");
	const SecondGameModels& tables = *data.second_game;
	const formats::DdfObject* const scenario = tables.find_object(scenario_type, name.scenario);
	if (!scenario) throw std::runtime_error(std::format("There is no mission \"{}\"", name.scenario));
	const std::vector<char> map_bytes = read_bytes(find_file(find_file(data.game_directory, map_directory), read_word(*scenario, "mapfilename")));
	auto map = std::make_shared<const formats::SecondMap>(formats::read_second_scenario(std::as_bytes(std::span(map_bytes))));

	auto mission = std::make_shared<script::MissionData>();
	mission->map = map;
	std::string library = read_word(*scenario, "overrideScriptLib");
	if (library.empty()) library = map->script;
	const std::size_t directory_end = library.find_last_of("/\\");
	const std::vector<char> library_bytes = read_bytes(find_file(find_file(data.game_directory, "ScriptLibs"), directory_end == std::string::npos ? library : library.substr(directory_end + 1)));
	mission->library = formats::read_library_image(std::as_bytes(std::span(library_bytes)));
	for (const std::string& objective : read_words(scenario->value.find("objectives")))
	{
		if (const formats::DdfObject* const object = tables.find_object("Objective", objective)) mission->objectives.push_back(read_objective(*object));
	}
	add_techs(*mission, data, rules);
	add_types(*mission, data, rules);

	Match match;
	match.name = std::format("{}2,{},{}", mission_prefix, name.campaign, name.scenario);
	match.second_map = map;
	uint32_t last_player = 0;
	std::optional<sim::PlayerId> human;
	const std::vector<std::string> humans = read_words(scenario->value.find("overrideHumanPlayers"));
	for (const formats::SecondMap::Player& player : map->players)
	{
		last_player = std::max(last_player, player.id);
		const bool is_human = humans.empty() ? !player.is_computer : std::ranges::contains(humans, std::to_string(player.id));
		if (player.id != 0 && is_human && !human) human = sim::PlayerId(player.id);
	}
	if (!human) throw std::runtime_error("The mission has nobody to play");
	mission->human = *human;
	match.human = human;

	match.players.resize(last_player + 1);
	match.player_names.resize(match.players.size());
	const std::map<std::string, std::string> texts = tables.read_texts();
	match.civilizations.resize(match.players.size());
	match.difficulties.assign(match.players.size(), ai::Difficulty::Normal);
	match.colors.assign(match.players.size(), 0);
	std::vector<uint32_t> epochs(match.players.size());
	for (const formats::SecondMap::Player& source : map->players)
	{
		if (source.id == 0) continue;
		sim::Setup::Player& player = match.players[source.id];
		player.team = source.id;
		player.epoch = std::max(source.epoch, 1u) - 1;
		epochs[source.id] = player.epoch;
		match.player_names[source.id] = get_plain_text(texts, source.name);
		match.colors[source.id] = std::min(source.color, uint32_t(data.colors.size()) - 1);
		if (source.civilization >= 0 && std::size_t(source.civilization) < civilization_names.size())
		{
			const auto civilization = std::ranges::find(rules.civilizations, civilization_names[std::size_t(source.civilization)], &GameCivilization::name);
			if (civilization != rules.civilizations.end())
			{
				match.civilizations[source.id] = uint32_t(civilization - rules.civilizations.begin());
				player.civilization = civilization->bonuses;
			}
		}
		player.enemies.assign(match.players.size(), false);
		for (std::size_t other = 1; other < match.players.size() && other < map->diplomacy.size(); other++)
		{
			using enum formats::SecondMap::Diplomacy;
			// a war has two sides
			player.enemies[other] = other != source.id && (map->diplomacy[source.id][other] == Hostile || map->diplomacy[other][source.id] == Hostile);
		}
		if (!source.is_computer || source.id == *human) continue;
		mission->computers.push_back(sim::PlayerId(source.id));
		match.computers.push_back(make_computer(source.id, sim::PlayerId(source.id), ai::Difficulty::Normal));
	}
	SecondMissionScenario made = make_second_mission_scenario(data, rules, *map, epochs);
	match.scenario = std::move(made.scenario);
	mission->units = std::move(made.units);
	// it has nothing to do, but tells that this isn't a skirmish
	match.script.emplace();
	match.mission = std::move(mission);
	return match;
}
} // namespace app
