#include "app/second_rules.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <format>
#include <map>
#include <numbers>
#include <optional>
#include <ranges>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "formats/archive_helpers.hpp"

namespace app
{
namespace
{
using Row = std::vector<std::string>;

constexpr std::string_view version_table = "db/TechTree/upgrade_unittypes.csv";
constexpr std::string_view tech_table = "db/TechTree/dbtechtreenode.csv";
constexpr std::string_view effect_table = "db/TechTree/upgrade_factorset.csv";
constexpr std::string_view combat_table = "db/Simulation/dbcombat.csv";
constexpr std::string_view color_table = "db/UI/dbcolor.csv";
constexpr std::string_view player_color_prefix = "playerColor_";
constexpr std::string_view city_center = "CityCenter";
constexpr std::string_view citizen = "Citizen";
constexpr std::string_view wall_tower = "Wall_Tower";
constexpr uint32_t epoch_count = 15;
constexpr uint32_t last_epoch = epoch_count - 1;
// far from those that the program knows from the first game
constexpr uint32_t first_sound = 10000;
// far from those that our menus ask the first game for
constexpr uint32_t first_string_id = 1000000;
// see GameData::get_epoch_name()
constexpr uint32_t first_epoch_string_id = 30145;

// Our own choices, where the game has something else or nothing. It pays epochs and research with tech points.
constexpr uint32_t food_per_tech_point = 20;
// of the veterans among the own units of civilizations, and again of the elite; twice as much as in the game
constexpr uint32_t level_gain = 10;
constexpr uint32_t gold_per_tech_point = 12;
constexpr double seconds_to_advance = 45.0;
constexpr double seconds_to_research = 30.0;
constexpr uint32_t base_research_cost = 100;
constexpr uint32_t research_cost_per_epoch = 25;
// in units
constexpr uint32_t upgrade_price = 3;
// how much larger deposits are, as the game wants its players to take more territories
constexpr uint32_t deposit_factor = 8;
constexpr double seconds_to_upgrade = 30.0;
constexpr double wonder_victory_seconds = 900.0;
constexpr double seconds_in_the_air = 90.0;
constexpr uint32_t bombs_per_flight = 10;
constexpr double seconds_per_bomb = 1.0;
constexpr double seconds_per_nuclear_bomb = 30.0;
// how fast arrows and the like are, in cells per second
constexpr double shot_speed = 10.0;
// whoever attacks from farther away shoots
constexpr float min_shooting_range = 1.5f;
constexpr uint32_t ship_capacity = 15;

// in the order of sim::Resource, as the tables call them after "kResourceType_"
constexpr std::array<std::string_view, sim::resource_count> resource_names{"Food", "Wood", "Stone", "Gold", "Iron", "Tin", "Saltpeter", "Oil", "Uranium"};

sim::Fixed to_fixed(float value)
{
	return sim::Fixed::from_raw(std::llround(double(value) * double(int64_t(1) << sim::Fixed::fraction_bits)));
}

uint32_t to_ticks(double seconds)
{
	return uint32_t(std::lround(seconds * double(sim::ticks_per_second)));
}

float parse_number(std::string_view text)
{
	float value = 0.0f;
	std::from_chars(text.data(), text.data() + text.size(), value);
	return value;
}

uint32_t parse_count(std::string_view text)
{
	return uint32_t(std::max(std::lround(parse_number(text)), 0l));
}

float get_number(const formats::DdfValue* value, float fallback = 0.0f)
{
	return value && value->kind == formats::DdfValue::Kind::Text ? parse_number(value->text) : fallback;
}

// names without underscores, as the tables aren't sure about them
std::string simplify(std::string_view name)
{
	std::string simple = formats::normalize_entry_name(name);
	std::erase(simple, '_');
	return simple;
}

// "[a b]"
std::vector<std::string> split_list(std::string_view text)
{
	std::vector<std::string> words;
	for (const auto range : text | std::views::split(' '))
	{
		std::string word(range.begin(), range.end());
		std::erase_if(word, [](char c) { return c == '[' || c == ']' || c == '"'; });
		if (!word.empty()) words.push_back(std::move(word));
	}
	return words;
}

// the columns of the table of versions
enum class VersionColumn : std::size_t
{
	Name,
	Type,
	Kind,
	Epoch,
	HitPoints,
	Sight,
	Damage,
	Range,
	Reload,
	BuildTime,
	// nine of them, see get_costs()
	Costs,
	DisplayName = 19,
	Look = 21,
	Icon = 23,
	Tooltip = 27,
	SelectionSounds,
	OrderSounds,
	DeathSounds = 31,
	Count
};

// and of the tech tree
enum class TechColumn : std::size_t
{
	Name,
	DisplayName,
	Epoch,
	Branch = 4,
	Icon,
	Host = 9,
	Produced,
	Upgrade,
	Time,
	Costs,
	Points = 22,
	Civilization,
	Count
};

// Both have them in this order.
sim::Resources get_costs(const Row& row, std::size_t first)
{
	using sim::Resource;
	constexpr std::array order{Resource::Food, Resource::Wood, Resource::Stone, Resource::Gold, Resource::Tin, Resource::Iron, Resource::Saltpeter, Resource::Oil, Resource::Uranium};
	sim::Resources costs{};
	for (std::size_t i = 0; i < order.size(); i++) costs[std::size_t(order[i])] = parse_count(row[first + i]);
	return costs;
}

bool is_free(const sim::Resources& costs)
{
	return std::ranges::all_of(costs, [](uint32_t cost) { return cost == 0; });
}

// One of the forms that a unit or building has in the course of the epochs. Each is a type of its own for the simulation.
struct Version
{
	// a UnitType
	std::string type;
	uint32_t epoch = 0;
	// none for what always stays the same
	const Row* row = nullptr;
	// where they differ from the type
	std::optional<uint32_t> hit_points;
	std::optional<uint32_t> damage;
	std::string look;
	std::string icon;

	const std::string& get(VersionColumn column) const { return (*row)[std::size_t(column)]; }
};

class Builder
{
public:
	explicit Builder(std::shared_ptr<const SecondGameModels> game) : tables(*game), data(std::move(game)) { data.game_directory = tables.get_directory(); }

	std::unique_ptr<const SecondGame> build()
	{
		texts = tables.read_texts();
		version_rows = tables.read_rows(version_table);
		std::erase_if(version_rows, [](const Row& row) { return row.size() < std::size_t(VersionColumn::Count); });
		tech_rows = tables.read_rows(tech_table);
		std::erase_if(tech_rows, [](const Row& row) { return row.size() < std::size_t(TechColumn::Count); });
		effect_rows = tables.read_rows(effect_table);
		read_combat();
		read_colors();
		read_sounds();
		add_epochs();
		add_powers();
		add_types();
		add_production();
		end_own_units();
		add_leaders();
		add_missiles();
		add_civilizations();
		add_research();
		add_levels();
		add_rest();
		return finish();
	}

private:
	const SecondGameModels& tables;
	GameData data;
	sim::Rules rules;
	std::map<std::string, std::string> texts;
	struct Leader
	{
		std::string_view type;
		std::string_view branch;
		sim::Aura::Kind aura;
		uint32_t aura_amount;
	};
	// their powers have the same order
	static constexpr std::array leaders{Leader{"LeaderMilitary", "Military", sim::Aura::Kind::Morale, 2}, Leader{"LeaderEconomic", "Economic", sim::Aura::Kind::Gathering, 20}, Leader{"LeaderImperial", "Imperial", sim::Aura::Kind::Protection, 0}};
	// by branch
	std::map<std::string_view, std::vector<uint32_t>> leader_techs;

	std::vector<Row> version_rows;
	std::vector<Row> tech_rows;
	std::vector<Row> effect_rows;
	// in dbcombat, simplified
	std::vector<std::string> combat_classes;
	// by the lower case name of the UnitType, in the order of their epochs; the first one has the name of the type
	std::map<std::string, std::vector<uint32_t>> versions;
	std::vector<Version> objects;
	uint32_t next_string_id = first_string_id;
	// what the techs of the rules refer to, as the epoch and the position in it; the epoch itself without a position
	std::vector<std::pair<uint32_t, std::optional<std::size_t>>> entries;
	std::map<uint32_t, uint32_t> predecessors;
	std::vector<GameRules::Crown> crowns;
	std::vector<GameCivilization> civilizations;
	// by their lower case names
	std::map<std::string, uint32_t> sound_numbers;

	// none if the tables don't know it
	std::string get_text(std::string_view name) const
	{
		const auto text = texts.find(formats::normalize_entry_name(name));
		if (text == texts.end()) return {};
		// some have colors in them
		std::string plain;
		bool is_tag = false;
		for (const char c : text->second)
		{
			if (c == '<') is_tag = true;
			if (!is_tag) plain += c;
			if (c == '>') is_tag = false;
		}
		return plain;
	}

	uint32_t add_string(std::string text)
	{
		data.strings.emplace(next_string_id, std::move(text));
		return next_string_id++;
	}

	uint32_t add_button(const std::string& icon)
	{
		const uint32_t id = uint32_t(data.buttons.size()) + 1;
		data.buttons.push_back({.name = icon, .texture_path = icon, .id = id, .position = std::nullopt});
		return id;
	}

	void read_combat()
	{
		// every row starts with the name of the one who is attacked, the columns are the attackers in the same order
		for (const Row& row : tables.read_rows(combat_table))
		{
			combat_classes.push_back(simplify(row[0]));
			std::vector<uint32_t>& percentages = rules.family_percentages.emplace_back();
			for (const std::string& value : row | std::views::drop(1)) percentages.push_back(parse_count(value));
			formats::FamilyEntry& family = data.families.emplace_back();
			family.name = row[0];
			std::ranges::replace(family.name, '_', ' ');
			for (std::size_t i = 0; i < std::min(percentages.size(), family.damage_percentages.size()); i++) family.damage_percentages[i] = percentages[i];
		}
		if (combat_classes.empty()) throw std::runtime_error("The game has no table for combat");
		for (auto& row : rules.weapon_percentages) row.fill(100);
	}

	std::size_t find_combat_class(std::string_view name) const
	{
		std::string simple = simplify(name);
		// some have the name of the value in the program
		constexpr std::string_view prefix = "kunitrps";
		if (simple.starts_with(prefix)) simple.erase(0, prefix.size());
		const auto it = std::ranges::find(combat_classes, simple);
		return it == combat_classes.end() ? 0 : std::size_t(it - combat_classes.begin());
	}

	void read_colors()
	{
		for (const Row& row : tables.read_rows(color_table))
		{
			if (!row[0].starts_with(player_color_prefix) || row.size() < 2) continue;
			formats::ColorEntry color{.name = row[0].substr(player_color_prefix.size()), .id = uint32_t(data.colors.size()), .color = {}};
			const std::vector<std::string> values = split_list(row[1]);
			for (std::size_t i = 0; i < std::min(values.size(), color.color.size()); i++) color.color[i] = parse_number(values[i]) / 255.0f;
			data.colors.push_back(std::move(color));
		}
		if (data.colors.empty()) throw std::runtime_error("The game has no colors for players");
		// as many as the first game has; the menu offers them
		constexpr std::size_t color_count = 16;
		for (std::size_t i = 0; data.colors.size() < color_count; i++) data.colors.push_back(data.colors[i]);
	}

	void read_sounds()
	{
		for (const SecondGameModels::Sound& sound : tables.read_sounds())
		{
			// the first game has them from 0 to 100, of which the loudest ones use half
			constexpr float full_volume = 50.0f;
			const uint32_t number = first_sound + uint32_t(data.sounds.size());
			sound_numbers.emplace(formats::normalize_entry_name(sound.name), number);
			data.sounds.push_back({.name = sound.name, .path = sound.file_name, .number = number, .is_repeated = false, .volume = uint32_t(std::lround(std::clamp(sound.volume, 0.0f, 2.0f) * full_volume))});
		}
	}

	std::optional<uint32_t> find_sound(std::string_view name) const
	{
		const std::string key = formats::normalize_entry_name(name);
		for (const std::string& variant : {key, key + "_01", key + "1", key + "_we"})
		{
			if (const auto sound = sound_numbers.find(variant); sound != sound_numbers.end()) return sound->second;
		}
		return std::nullopt;
	}

	// what a version says and what its type does otherwise
	void add_sounds(const Version& version, const sim::EntityType& type, formats::ObjectEntry& object) const
	{
		const auto find_all = [&](std::optional<VersionColumn> column, std::string_view property)
		{
			std::vector<uint32_t> found;
			const auto add = [&](const std::string& name)
			{
				if (const std::optional<uint32_t> sound = find_sound(name)) found.push_back(*sound);
			};
			if (version.row && column) std::ranges::for_each(split_list(version.get(*column)), add);
			const formats::DdfValue* const names = found.empty() ? tables.find_sound_list(formats::is_same_name(version.type, citizen) ? "CitizenM" : version.type, property) : nullptr;
			if (names)
			{
				for (const formats::DdfValue& name : names->items) add(name.text);
			}
			return found;
		};
		const auto fill = [](std::array<std::optional<uint32_t>, 2>& target, const std::vector<uint32_t>& found)
		{
			for (std::size_t i = 0; i < target.size() && !found.empty(); i++) target[i] = found[i % found.size()];
		};
		fill(object.selection_sounds, find_all(VersionColumn::SelectionSounds, "sndSelection"));
		fill(object.order_sounds, find_all(VersionColumn::OrderSounds, "sndCmdMove"));
		if (const std::vector<uint32_t> death = find_all(VersionColumn::DeathSounds, "sndDeath"); !death.empty()) object.death_sound = death[object.id % death.size()];
		else if (type.is_building) object.death_sound = find_sound("Bld_Collapse");
		if (type.is_building) object.creation_sound = find_sound("ui_foundation_placed");
	}

	// What leaders and spies can do. The numbers are ours, and each of them has less to choose from than in the game.
	void add_powers()
	{
		using Kind = sim::Power::Kind;
		constexpr sim::Fixed leader_range = sim::Fixed::from_int(7);
		constexpr sim::Fixed spy_range = sim::Fixed::from_int(2);
		const auto add = [&](std::string_view name, const std::string& icon, const sim::Power& power)
		{
			rules.powers.push_back(power);
			data.unit_powers.push_back({.name = std::string(name), .button_id = add_button(icon)});
		};
		add("Rally", "icon_unitpwr_rally", {.kind = Kind::Rally, .radius = leader_range, .damage = 20});
		add("Mobilization", "icon_unitpwr_mobilize", {.kind = Kind::Mobilization, .radius = leader_range});
		add("Endeavor", "icon_unitpwr_endeavor", {.kind = Kind::Construction, .radius = leader_range});
		add("Sabotage", "icon_unitpwr_sabotage", {.kind = Kind::Sabotage, .range = spy_range, .radius = spy_range, .ticks = to_ticks(30.0), .damage = 15});
		add("Theft", "icon_unitpwr_gatherIntel", {.kind = Kind::Theft, .range = spy_range, .radius = spy_range, .damage = 10});
	}

	void add_unit_powers(std::string_view name, sim::EntityType& type) const
	{
		constexpr sim::Fixed leader_range = sim::Fixed::from_int(7);
		const bool is_spy = tables.is_a(std::string(name), "Spy");
		const auto leader = std::ranges::find(leaders, name, &Leader::type);
		if (!is_spy && leader == leaders.end()) return;
		constexpr double seconds_to_recharge = 60.0;
		type.max_energy = 100;
		type.energy_per_tick = type.max_energy * sim::energy_unit / to_ticks(seconds_to_recharge);
		if (is_spy)
		{
			type.powers = {3, 4};
			type.skills.is_cloaked = true;
			return;
		}
		type.is_unique = true;
		type.powers = {uint32_t(leader - leaders.begin())};
		type.auras.push_back({.kind = leader->aura, .range = leader_range, .amount = leader->aura_amount});
	}

	void add_missiles()
	{
		const auto silos = versions.find("missile_silo");
		const auto missile = versions.find("icbm");
		const auto row = std::ranges::find_if(tech_rows, [](const Row& other) { return formats::is_same_name(other[std::size_t(TechColumn::Produced)], "ICBM"); });
		if (silos == versions.end() || missile == versions.end() || row == tech_rows.end()) return;
		for (const uint32_t silo : silos->second)
		{
			// The table has the missile's damage at the silo, which would shoot like a tower. It is made when it is launched.
			sim::EntityType& type = rules.types[silo];
			sim::EntityType& load = rules.types[missile->second[0]];
			load.damage = std::exchange(type.damage, 0);
			load.splash_radius = std::exchange(type.splash_radius, sim::Fixed());
			load.weapon = type.weapon;
			load.attack_class = type.attack_class;
			type.skills = {.ability = sim::Ability::LaunchMissile, .ability_type = missile->second[0], .ability_costs = get_costs(*row, std::size_t(TechColumn::Costs))};
			data.objects[missile->second[0]].projectile_id = data.objects[silo].projectile_id;
		}
	}

	// The game gives them to whoever holds a crown. Here, they are for whoever has researched all of their branch in an epoch.
	void add_leaders()
	{
		constexpr uint32_t food = 200;
		constexpr uint32_t gold = 200;
		constexpr double seconds_to_train = 40.0;
		for (const Leader& leader : leaders)
		{
			const auto found = versions.find(formats::normalize_entry_name(leader.type));
			const auto pattern = std::ranges::find_if(tech_rows, [](const Row& row) { return formats::is_same_name(row[std::size_t(TechColumn::Produced)], "Spy"); });
			if (found == versions.end() || pattern == tech_rows.end()) continue;
			const std::size_t first = rules.techs.size();
			for (std::size_t i = 0; i < found->second.size(); i++) add_version(*pattern, found->second, i, 0, find_producers(std::string(city_center)));
			for (std::size_t i = first; i < rules.techs.size(); i++)
			{
				sim::Tech& tech = rules.techs[i];
				tech.costs = {};
				leader_techs[leader.branch].push_back(uint32_t(i));
				// nobody has to care about their equipment
				tech.is_automatic = !tech.upgrades.empty();
				if (tech.is_automatic) continue;
				tech.costs[std::size_t(sim::Resource::Food)] = food;
				tech.costs[std::size_t(sim::Resource::Gold)] = gold;
				tech.ticks = to_ticks(seconds_to_train);
			}
		}
	}

	void add_epochs()
	{
		data.epochs.resize(epoch_count);
		for (uint32_t epoch = 0; epoch < epoch_count; epoch++) data.strings.emplace(first_epoch_string_id + epoch, get_text(std::format("tx_enum_eTechTreeEpoch_{}", epoch + 1)));
	}

	void add_types()
	{
		for (const auto& [key, type] : tables.get_types())
		{
			std::vector<Version> found = find_versions(type.name);
			// the first one can come later than the type
			if (found.empty()) found.push_back({.type = type.name, .hit_points = std::nullopt, .damage = std::nullopt, .look = {}, .icon = {}});
			for (Version& version : found)
			{
				versions[key].push_back(uint32_t(objects.size()));
				objects.push_back(std::move(version));
			}
		}
		for (std::size_t i = 0; i < objects.size(); i++) add_type(uint32_t(i));
		if (!versions.contains(formats::normalize_entry_name(city_center)) || !versions.contains(formats::normalize_entry_name(citizen))) throw std::runtime_error("The game's tables have no citizens or city centers");
		for (const auto& [key, all] : versions)
		{
			for (std::size_t i = 1; i < all.size(); i++) predecessors.emplace(all[i], all[i - 1]);
		}
	}

	// from the first epoch to the last one
	std::vector<Version> find_versions(const std::string& type) const
	{
		if (formats::is_same_name(type, citizen)) return find_citizen_versions(type);
		std::map<uint32_t, Version> found;
		for (const Row& row : version_rows)
		{
			if (!formats::is_same_name(row[std::size_t(VersionColumn::Type)], type)) continue;
			const uint32_t epoch = std::clamp(parse_count(row[std::size_t(VersionColumn::Epoch)]), 1u, epoch_count) - 1;
			Version version{.type = type, .epoch = epoch, .row = &row, .hit_points = std::nullopt, .damage = std::nullopt, .look = {}, .icon = {}};
			version.hit_points = parse_count(version.get(VersionColumn::HitPoints));
			version.damage = parse_count(version.get(VersionColumn::Damage));
			version.look = version.get(VersionColumn::Look);
			version.icon = version.get(VersionColumn::Icon);
			// the last one counts, as some have an unfinished one before it
			// those of leaders only get a bit stronger in the epochs between
			if (version.look.empty() && std::ranges::contains(leaders, type, &Leader::type)) continue;
			found.insert_or_assign(epoch, std::move(version));
		}
		return found | std::views::values | std::ranges::to<std::vector>();
	}

	// Theirs are in another table, and tell men from women. They all look like men here, as both do the same.
	std::vector<Version> find_citizen_versions(const std::string& type) const
	{
		std::vector<Version> found;
		for (uint32_t epoch = 0; epoch < epoch_count; epoch++)
		{
			const formats::DdfObject* const set = tables.find_object("UpgradeSet", std::format("IntCitizenUpgradeEpoch{}", epoch + 1));
			const formats::DdfValue* const upgrades = set ? set->value.find("upgrades") : nullptr;
			if (!upgrades) continue;
			Version version{.type = type, .epoch = epoch, .hit_points = std::nullopt, .damage = std::nullopt, .look = {}, .icon = {}};
			for (const formats::DdfValue& upgrade : upgrades->items)
			{
				const auto is = [&](std::string_view name, std::string_view value)
				{
					const formats::DdfValue* const entry = upgrade.find(name);
					return entry && formats::is_same_name(entry->text, value);
				};
				const formats::DdfValue* const look = upgrade.find("newVisual");
				const formats::DdfValue* const icon = upgrade.find("icon");
				if (look && is("UnitType", "CitizenM")) version.look = look->text;
				if (icon && is("UnitType", "CitizenM")) version.icon = icon->text;
				if (is("factor", "HitPoints")) version.hit_points = uint32_t(get_number(upgrade.find("value")));
				if (is("factor", "Damage")) version.damage = uint32_t(get_number(upgrade.find("value")));
			}
			found.push_back(std::move(version));
		}
		return found;
	}

	// the first one that isn't empty
	std::string find_name(const Version& version) const
	{
		if (version.row)
		{
			const std::string name = get_text(version.get(VersionColumn::DisplayName));
			if (!name.empty()) return name;
		}
		const formats::DdfValue* const property = tables.find_property(version.type, "displayName");
		const std::string name = property ? get_text(property->text) : std::string();
		return name.empty() ? version.type : name;
	}

	void add_type(uint32_t index)
	{
		const Version& version = objects[index];
		const std::string& name = version.type;
		const auto get_property = [&](std::string_view property) { return get_number(tables.find_property(name, property)); };
		const auto get_word = [&](std::string_view property)
		{
			const formats::DdfValue* const value = tables.find_property(name, property);
			return value ? simplify(value->text) : std::string();
		};
		const auto is_a = [&](std::string_view ancestor) { return tables.is_a(name, ancestor); };
		constexpr sim::Fixed tick_length = sim::Fixed::from_ratio(1, sim::ticks_per_second);

		sim::EntityType type;
		formats::ObjectEntry object{};
		object.name = name;
		object.id = index;
		object.scale = 1.0f;
		const std::string movement = get_word("moveType");
		const std::string combat_class = get_word("rps");
		type.is_road = formats::is_same_name(name, "Road");
		type.is_building = is_a("BareBoneBuilding") || is_a("Farm") || type.is_road;
		type.is_bridge = formats::is_same_name(name, "Bridge");
		const bool is_on_water = is_a("Dock") || is_a("ResourceFish") || movement.contains("naval");
		type.medium = is_on_water ? sim::Medium::Water : movement.ends_with("air") ? sim::Medium::Air : sim::Medium::Land;

		// every kind of movement is an ability of its own
		for (const std::string_view ability_name : {"AircraftMove", "NavalMove", "VehicleMove", "Move"})
		{
			const formats::DdfValue* const ability = tables.find_ability(name, ability_name);
			if (!ability || type.is_building) continue;
			type.speed = to_fixed(get_number(ability->find("speed"))) * tick_length;
			type.turn_rate = to_fixed(get_number(ability->find("angSpeed"), 360.0f) * std::numbers::pi_v<float> / 180.0f) * tick_length;
			object.elevation = std::abs(get_number(ability->find("CruisingHeight")) + get_number(ability->find("cruisingDepth")));
			break;
		}
		const bool is_mobile = type.speed > sim::Fixed();
		const float size = std::max(get_property("SizeX"), get_property("SizeY"));
		// a little more than what their models take up, so that they don't walk through each other
		constexpr float min_radius = 0.15f;
		type.radius = to_fixed(std::max(size * 0.55f, min_radius));
		object.collision_radius = std::max(size * 0.55f, min_radius);
		if (!is_mobile)
		{
			// with some room between buildings, as the game wants it
			const float footprint = std::max(get_property("FootprintSizeX"), get_property("FootprintSizeY"));
			type.size = type.is_building ? std::max(uint32_t(std::lround(footprint > 0.0f ? footprint : size)), 1u) : std::max(uint32_t(std::lround(size)), 1u);
			type.is_obstacle = !is_a("Farm") && !type.is_road && !type.is_bridge && (type.is_building || is_a("Resource"));
			object.tile_count = type.size;
		}

		type.hit_points = version.hit_points.value_or(uint32_t(get_property("hitpoints")));
		type.family = uint32_t(find_combat_class(combat_class));
		type.attack_class = type.family;
		object.family_index = type.family;
		// what grows or lies around can't be attacked
		if (!type.is_building && !is_mobile) type.hit_points = 0;
		add_attack(version, type, object);
		const formats::DdfValue* const sight = tables.find_ability(name, "LOS");
		type.sight_range = to_fixed(version.row ? parse_number(version.get(VersionColumn::Sight)) : sight ? get_number(sight->find("range")) : 5.0f);
		type.fires_on_the_move = type.damage > 0 && is_mobile && (movement == "mechanized" || is_on_water || (type.medium == sim::Medium::Air && !type.is_plane));

		if (is_mobile && !is_a("LandAnimal")) type.population = get_property("popCount") < 0.0f ? 0 : std::max(uint32_t(get_property("popCount")), 1u);
		type.is_worker = formats::is_same_name(name, citizen) || is_a("FullCitizen") || is_a("FishingShip");
		type.converts = is_a("Priest");
		type.is_house = is_a("House");
		type.claims_territory = is_a(city_center);
		type.is_wall = formats::is_same_name(name, "Wall") || formats::is_same_name(name, "Palisade");
		type.is_gate = formats::is_same_name(name, "Wall_Gate") || formats::is_same_name(name, "Palisade_Gate");
		type.replaces_walls = formats::is_same_name(name, wall_tower);
		// it takes up four of its cells, through which friends can walk
		if (type.is_gate) type.is_obstacle = false;
		if (type.is_wall || type.is_gate || type.replaces_walls || type.is_road || type.is_bridge) type.size = object.tile_count = 1;
		type.is_market = is_a("Market");
		type.is_wonder = is_a("Wonder");
		// more than in the game, where it is hardly worth it
		if (is_a("TradeCart")) type.gold_per_trip = 60;
		if (formats::is_same_name(name, "Outpost"))
		{
			type.detection_range = sim::Fixed::from_int(12);
			type.holds_territory = true;
		}
		type.improvement = (type.damage > 0 && is_mobile) || type.is_worker ? std::optional(0u) : std::nullopt;
		add_resources(name, type);
		add_garrison(name, type);
		add_unit_powers(name, type);
		if (formats::is_same_name(name, "HercRepair")) type.auras.push_back({.kind = sim::Aura::Kind::Healing, .range = sim::Fixed::from_int(5), .amount = 10});
		if (is_a("Medic")) type.auras.push_back({.kind = sim::Aura::Kind::Healing, .range = sim::Fixed::from_int(4), .amount = 4});
		if (is_a("Dock")) type.auras.push_back({.kind = sim::Aura::Kind::Healing, .range = sim::Fixed::from_int(6), .amount = 5, .medium = sim::Medium::Water});
		if (is_a(city_center)) type.auras.push_back({.kind = sim::Aura::Kind::TownMorale, .range = sim::Fixed::from_int(14)});

		// the look; the usual one has the name of the type
		const formats::DdfValue* const visual = tables.get_types().at(formats::normalize_entry_name(name)).value.find("visualName");
		const std::string look = !version.look.empty() ? version.look : visual ? visual->text : name;
		if (const std::optional<float> scale = tables.find_look_scale(look))
		{
			object.scale = *scale;
			object.graphics_index = uint32_t(data.graphics.size());
			formats::GraphicsEntry& graphics = data.graphics.emplace_back();
			graphics.name = look;
			graphics.id = uint32_t(data.graphics.size());
			graphics.look.model_path = look;
			// theirs look against the second axis; buildings turn their front to the player like that
			graphics.is_turned = is_mobile;
			const auto find_state_sound = [&](std::string_view state)
			{
				const std::optional<std::string> sound = tables.find_state_sound(look, state);
				return sound ? find_sound(*sound) : std::nullopt;
			};
			if (type.damage > 0) graphics.attack_sound = find_state_sound("Attack1");
			if (is_mobile) graphics.walking_sound = find_state_sound("Walk");
			if (type.is_worker)
			{
				using Action = formats::GraphicsEntry::Action;
				const auto set = [&](Action action, std::string_view state, std::string_view usual)
				{
					std::optional<uint32_t> sound = find_state_sound(state);
					graphics.animations[std::size_t(action)].sound = sound ? sound : find_sound(usual);
				};
				set(Action::Mine, "Mine", "Resource_stone");
				set(Action::Chop, "ChopWood", "Resource_wood");
				set(Action::Build, "Build", "Citizen_build");
			}
		}
		add_sounds(version, type, object);
		object.hit_points = type.hit_points;
		object.name_string_id = add_string(find_name(version));
		rules.types.push_back(std::move(type));
		data.objects.push_back(std::move(object));
	}

	const formats::DdfValue* find_tower_attack(uint32_t epoch) const
	{
		const formats::DdfObject* const upgrade = tables.find_object("UpgradeAbilities", std::format("WallTowerAbilitiesEpoch{}", epoch + 1));
		const formats::DdfValue* const abilities = upgrade ? upgrade->value.find("UpgradedAbilities") : nullptr;
		if (!abilities) return nullptr;
		const auto attack = std::ranges::find_if(abilities->items, [](const formats::DdfValue& ability) { return formats::is_same_name(ability.text, "Attack"); });
		return attack == abilities->items.end() ? nullptr : &*attack;
	}

	void add_attack(const Version& version, sim::EntityType& type, formats::ObjectEntry& object)
	{
		const formats::DdfValue* attack = tables.find_ability(version.type, "Attack");
		// only these don't have it in the table of versions
		const formats::DdfValue* const tower_attack = formats::is_same_name(version.type, wall_tower) ? find_tower_attack(version.epoch) : nullptr;
		if (tower_attack) attack = tower_attack;
		const bool has_row = version.row && !tower_attack;
		const auto get = [&](std::string_view value) { return attack ? get_number(attack->find(value)) : 0.0f; };
		type.damage = tower_attack ? uint32_t(get("damage")) : version.damage.value_or(uint32_t(get("damage")));
		// buildings that only defend themselves after some research would shoot from the start
		const formats::DdfValue* const latent = attack ? attack->find("latent") : nullptr;
		if (latent || tables.is_a(version.type, "LandAnimal")) type.damage = 0;
		if (type.damage == 0) return;
		const float range = std::max(has_row ? parse_number(version.get(VersionColumn::Range)) : get("range"), 0.3f);
		const float reload = std::max(has_row ? parse_number(version.get(VersionColumn::Reload)) : get("reloadTime"), 0.1f);
		type.attack_range = to_fixed(range);
		type.ticks_between_attacks = std::max(to_ticks(reload), 1u);
		type.splash_radius = to_fixed(get("areaDamageRadius"));
		if (range >= min_shooting_range)
		{
			type.shot_speed = to_fixed(float(shot_speed / double(sim::ticks_per_second)));
			const formats::DdfValue* const missile = attack ? attack->find("missileName") : nullptr;
			if (missile) missiles[object.id] = missile->text;
			type.weapon = uint32_t(find_weapon(missile ? missile->text : std::string_view()));
		}
		const std::string& combat_class = combat_classes[type.family];
		type.is_plane = combat_class == "airsuperiority" || combat_class == "closeairsupport" || combat_class.ends_with("bomber");
		if (!type.is_plane) return;
		type.flight_ticks = to_ticks(seconds_in_the_air);
		if (!combat_class.ends_with("bomber")) return;
		const bool is_nuclear = combat_class.starts_with("atomic");
		type.ammunition = is_nuclear ? 1 : bombs_per_flight;
		type.ticks_to_rearm = to_ticks(is_nuclear ? seconds_per_nuclear_bomb : seconds_per_bomb);
		type.splash_radius = std::max(type.splash_radius, sim::Fixed::from_ratio(is_nuclear ? 5 : 1, 1));
	}

	// it only makes a difference for how a shot looks
	static formats::WeaponType find_weapon(std::string_view missile)
	{
		using enum formats::WeaponType;
		// parts of the names of what isn't shot with a gun
		constexpr std::array<std::pair<std::string_view, formats::WeaponType>, 11> kinds{{
			{"arrow", Arrow}, {"spear", Arrow}, {"ballista", Arrow}, {"stone", Pierce}, {"rockammo", Pierce}, {"boulder", Pierce},
			// before other rocks
			{"rocket", Missile}, {"projectilerock", Pierce}, {"missile", Missile}, {"icbm", Missile}, {"torpedo", Missile}
		}};
		const std::string name = simplify(missile);
		const auto kind = std::ranges::find_if(kinds, [&](const auto& other) { return name.contains(other.first); });
		return kind == kinds.end() ? Gun : kind->second;
	}

	// by the type, the names of what they shoot
	std::map<uint32_t, std::string> missiles;

	static std::optional<sim::Resource> find_resource(std::string_view name)
	{
		constexpr std::string_view prefix = "kresourcetype";
		std::string simple = simplify(name);
		if (simple.starts_with(prefix)) simple.erase(0, prefix.size());
		const auto it = std::ranges::find_if(resource_names, [&](std::string_view other) { return formats::is_same_name(other, simple); });
		return it == resource_names.end() ? std::nullopt : std::optional(sim::Resource(it - resource_names.begin()));
	}

	void add_resources(const std::string& name, sim::EntityType& type)
	{
		const bool is_farm = tables.is_a(name, "Farm");
		if (const formats::DdfValue* const ability = tables.find_ability(name, is_farm ? "resourceFarm" : "Resource"))
		{
			if (const formats::DdfValue* const kind = ability->find("type")) type.resource = find_resource(kind->text);
			// farms never run out
			type.resource_amount = is_farm ? 0 : uint32_t(get_number(ability->find("amount")));
			// forests are large, but there are only a few of the others
			if (!is_farm && !tables.is_a(name, "ResourceTree")) type.resource_amount *= deposit_factor;
			type.max_workers = uint32_t(get_number(ability->find("maxNumOfWorkers")));
		}
		if (tables.is_a(name, "LandAnimal"))
		{
			// not in the game, but hunting is fun
			constexpr uint32_t food_per_animal = 150;
			type.resource = sim::Resource::Food;
			type.resource_amount = food_per_animal;
			type.is_animal = true;
			type.max_workers = 4;
		}
		if (const formats::DdfValue* const ability = tables.find_ability(name, "ResourceDropoff"))
		{
			const formats::DdfValue* const kind = ability->find("type");
			if (const std::optional<sim::Resource> resource = kind ? find_resource(kind->text) : std::nullopt) type.accepts[std::size_t(*resource)] = true;
			else type.accepts.fill(true);
		}
	}

	void add_garrison(const std::string& name, sim::EntityType& type)
	{
		if (const formats::DdfValue* const hangar = tables.find_ability(name, "GarrisonAircraft")) type.hangar_capacity = uint32_t(get_number(hangar->find("numOfSlots")));
		const formats::DdfValue* const garrison = tables.find_ability(name, "Garrison");
		const formats::DdfValue* const kind = garrison ? garrison->find("garrisonType") : nullptr;
		if (kind && formats::is_same_name(kind->text, "AirTransport") && !type.is_plane) type.capacity = uint32_t(get_number(garrison->find("numOfSlots")));
		// In the game, warships carry soldiers. Here, the ships of merchants do it.
		if (tables.is_a(name, "MerchantShip")) type.capacity = ship_capacity;
	}

	// what stands on its own two feet in our game, and what still has no use there
	bool is_wanted(uint32_t type) const
	{
		const std::string& name = objects[type].type;
		constexpr std::array<std::string_view, 5> unwanted{"Road_Elbow", "Outpost2", "UraniumMine", "OilRig", "ObservationBalloon"};
		if (std::ranges::any_of(unwanted, [&](std::string_view other) { return formats::is_same_name(name, other); })) return false;
		// parts of walls that aren't built on their own
		if (name.ends_with("_Connector") || name.ends_with("_Fragment")) return false;
		const sim::EntityType& rule = rules.types[type];
		if (!data.objects[type].graphics_index && !name.starts_with("Farm") && !rule.is_road && !rule.is_bridge) return false;
		return rule.is_building || rule.is_worker || rule.damage > 0 || rule.converts || !rule.powers.empty() || rule.gold_per_trip > 0 || rule.capacity > 0 || rule.hangar_capacity > 0 || !rule.auras.empty();
	}

	void add_tech(sim::Tech tech, formats::TechEntry entry, uint32_t epoch)
	{
		std::vector<formats::TechEntry>& others = data.epochs[epoch].techs;
		entry.id = uint32_t(rules.techs.size()) + 1;
		entry.first_epoch = tech.first_epoch;
		entry.last_epoch = tech.last_epoch;
		entries.emplace_back(epoch, others.size());
		others.push_back(std::move(entry));
		rules.techs.push_back(std::move(tech));
	}

	// all versions of what a tech is offered by
	std::vector<uint32_t> find_producers(const std::string& host) const
	{
		const auto found = versions.find(formats::normalize_entry_name(host));
		return found == versions.end() ? std::vector<uint32_t>() : found->second;
	}

	struct CivilizationInfo
	{
		std::string_view name;
		// in SecondGameModels::region_names
		uint32_t region;
	};
	static constexpr std::array<CivilizationInfo, 14> civilization_infos{{
		{"American", 0}, {"English", 0}, {"German", 0}, {"Greek", 0}, {"Roman", 0}, {"Babylonian", 1}, {"Egyptian", 1},
		{"Turkish", 1}, {"Chinese", 2}, {"Japanese", 2}, {"Korean", 2}, {"Aztec", 3}, {"Inca", 3}, {"Mayan", 3}
	}};

	// The groups of the simulation: regions first, then the civilizations. None if it is neither.
	static std::optional<uint32_t> find_group(std::string_view name)
	{
		constexpr auto& regions = SecondGameModels::region_names;
		if (const auto region = std::ranges::find(regions, name); region != regions.end()) return uint32_t(region - regions.begin());
		const auto info = std::ranges::find(civilization_infos, name, &CivilizationInfo::name);
		return info == civilization_infos.end() ? std::nullopt : std::optional(uint32_t(regions.size() + std::size_t(info - civilization_infos.begin())));
	}

	void add_civilizations()
	{
		constexpr std::array<std::string_view, 4> region_traits{"Traits_Regional_WE", "Traits_Regional_ME", "Traits_Regional_FE", "Traits_Regional_AM"};
		constexpr std::array<std::string_view, 4> region_titles{"Western", "Middle Eastern", "Far Eastern", "Mesoamerican"};
		for (const CivilizationInfo& info : civilization_infos)
		{
			GameCivilization& civilization = civilizations.emplace_back();
			civilization.name = info.name;
			civilization.period = region_titles[info.region];
			civilization.first_epoch = 0;
			civilization.last_epoch = last_epoch;
			civilization.region = info.region;
			const uint32_t group = *find_group(info.name);
			civilization.bonuses.groups = {info.region, group};
			for (const std::string& traits : {std::format("Traits_Civ_{}", info.name), std::string(region_traits[info.region])})
			{
				const formats::DdfObject* const set = tables.find_object("UpgradeRefSet", traits);
				const formats::DdfValue* const effects = set ? set->value.find("upgrades") : nullptr;
				for (std::size_t i = 0; effects && i < effects->items.size(); i++)
				{
					const auto row = std::ranges::find_if(effect_rows, [&](const Row& other) { return other.size() >= 8 && formats::is_same_name(other[0], effects->items[i].text); });
					if (row != effect_rows.end()) add_bonus(*row, civilization);
					else if (const formats::DdfObject* const special = tables.find_object("UpgradeCivRegBonus", effects->items[i].text)) add_special_bonus(special->value, civilization);
				}
			}
			std::string units;
			for (std::size_t i = 0; i < rules.techs.size(); i++)
			{
				const sim::Tech& tech = rules.techs[i];
				if (tech.group == group && tech.type) units += (units.empty() ? "Own units: " : ", ") + data.get_text(data.objects[*tech.type].name_string_id, "");
			}
			if (!units.empty()) civilization.descriptions.push_back(std::move(units));
		}
	}

	// What isn't about a number of a unit. The game pays them with tech points.
	static void add_special_bonus(const formats::DdfValue& bonus, GameCivilization& civilization)
	{
		const formats::DdfValue* const action = bonus.find("onAction");
		if (!action) return;
		const uint32_t amount = uint32_t(std::lround(std::abs(get_number(bonus.find("amount")))));
		if (formats::is_same_name(action->text, "CostModification"))
		{
			const uint32_t reduction = uint32_t(std::lround(std::abs(get_number(bonus.find("amount2")))));
			// all but those that everybody has from the start
			for (const sim::Resource resource : {sim::Resource::Iron, sim::Resource::Tin, sim::Resource::Saltpeter, sim::Resource::Oil, sim::Resource::Uranium}) civilization.bonuses.resource_reduction[std::size_t(resource)] = reduction;
			civilization.descriptions.push_back(std::format("Everything costs {}% less tin, iron, saltpeter, oil and uranium", reduction));
		}
		else if (formats::is_same_name(action->text, "BuiltWonder"))
		{
			civilization.bonuses.wonder_reward = amount;
			civilization.descriptions.push_back("A wonder brings the resources for the next epoch");
		}
		else if (formats::is_same_name(action->text, "Convert"))
		{
			const uint32_t food = amount * food_per_tech_point;
			const uint32_t gold = amount * gold_per_tech_point;
			civilization.bonuses.conversion_reward[std::size_t(sim::Resource::Food)] = food;
			civilization.bonuses.conversion_reward[std::size_t(sim::Resource::Gold)] = gold;
			civilization.descriptions.push_back(std::format("{} food and {} gold for each converted enemy", food, gold));
		}
		else if (formats::is_same_name(action->text, "EpochAdvance"))
		{
			civilization.bonuses.has_free_research = true;
			civilization.descriptions.push_back("Each new epoch brings one of its research for free");
		}
	}

	// leaves out what makes no difference in our game
	void add_bonus(const Row& row, GameCivilization& civilization) const
	{
		const std::string& factor = row[5];
		const float value = parse_number(row[7]);
		const uint32_t amount = uint32_t(std::lround(std::abs(value)));
		if (factor == "GatherGold")
		{
			civilization.bonuses.gathering[std::size_t(sim::Work::GoldMining)] += amount;
			civilization.descriptions.push_back(std::format("Citizens mine gold {}% faster", amount));
			return;
		}
		if (factor == "TradeRouteDrop")
		{
			civilization.bonuses.trade += amount;
			civilization.descriptions.push_back(std::format("Traders earn {}% more", amount));
			return;
		}
		if (factor == "ConversionResistance")
		{
			civilization.bonuses.conversion_resistance += amount;
			civilization.descriptions.push_back(std::format("Converting its units takes {}% longer", amount));
			return;
		}
		if (factor == "PopCap")
		{
			// that of a city center, which is a fifth of the usual limit
			civilization.bonuses.population += amount / 5;
			civilization.descriptions.push_back(std::format("+{}% population", amount / 5));
			return;
		}
		const bool is_cheaper = factor == "Cost" && value < 0.0f;
		const bool is_faster = factor == "PowerRechargeTime" && value < 0.0f && amount < 100;
		if (!is_cheaper && !is_faster && factor != "HitPoints" && factor != "Damage") return;
		std::set<std::string> names;
		for (const uint32_t index : find_affected(row[2]))
		{
			const sim::EntityType& type = rules.types[index];
			// others can't have the units of a single civilization
			const auto is_available = [&](const sim::Tech& tech) { return tech.type == index && (!tech.group || std::ranges::contains(civilization.bonuses.groups, *tech.group)); };
			if (std::ranges::none_of(rules.techs, is_available) || (factor == "Damage" && type.damage == 0) || (is_faster && !type.converts && type.powers.empty())) continue;
			sim::Bonus& bonus = civilization.bonuses.types[index];
			if (is_cheaper) bonus.cost_reduction += amount;
			// so much less time is more often
			else if (is_faster) (type.converts ? bonus.attack_rate : bonus.energy_rate) += amount * 100 / (100 - amount);
			else bonus.gains[std::size_t(factor == "Damage" ? sim::Stat::Damage : sim::Stat::HitPoints)] += amount;
			// wonders all have names of their own
			names.insert(type.is_wonder ? "wonders" : describe_type(objects[index].type));
		}
		if (names.empty()) return;
		std::string list;
		for (const std::string& name : names) list += (list.empty() ? "" : ", ") + name;
		list[0] = char(std::toupper(list[0]));
		if (is_faster) civilization.descriptions.push_back(std::format("{}: recover {}% faster", list, amount));
		else civilization.descriptions.push_back(is_cheaper ? std::format("{}: {}% cheaper", list, amount) : std::format("{}: +{}% {}", list, amount, factor == "Damage" ? "damage" : "hit points"));
	}

	void add_production()
	{
		std::set<std::string> done;
		for (const Row& row : tech_rows)
		{
			const std::string produced = formats::normalize_entry_name(row[std::size_t(TechColumn::Produced)]);
			const auto found = versions.find(produced);
			const std::vector<uint32_t> producers = find_producers(row[std::size_t(TechColumn::Host)]);
			if (found == versions.end() || producers.empty() || !is_wanted(found->second[0]) || !done.insert(produced).second) continue;
			// wonders belong to a part of the world, others to a single civilization
			const std::string& civilization = row[std::size_t(TechColumn::Civilization)];
			const std::optional<uint32_t> group = civilization.empty() ? std::nullopt : find_group(civilization);
			if (!civilization.empty() && !group) continue;
			const std::size_t first_tech = rules.techs.size();
			const uint32_t first_epoch = std::clamp(parse_count(row[std::size_t(TechColumn::Epoch)]), 1u, epoch_count) - 1;
			const std::vector<uint32_t>& all = found->second;
			for (std::size_t i = 0; i < all.size(); i++) add_version(row, all, i, first_epoch, producers);
			for (std::size_t i = first_tech; i < rules.techs.size(); i++) rules.techs[i].group = group;
		}
	}

	// The own units of civilizations keep their type for five epochs, after which there is another one.
	void end_own_units()
	{
		for (sim::Tech& tech : rules.techs)
		{
			if (!tech.type || !tech.group) continue;
			std::string next = objects[*tech.type].type;
			if (!next.starts_with("UniqueUnit") || next.back() < '1' || next.back() > '2') continue;
			next.back()++;
			const auto successor = versions.find(formats::normalize_entry_name(next));
			if (successor == versions.end()) continue;
			const auto other = std::ranges::find(rules.techs, std::optional(successor->second[0]), &sim::Tech::type);
			if (other == rules.techs.end() || other->first_epoch <= tech.first_epoch) continue;
			tech.last_epoch = other->first_epoch - 1;
			entry_of(tech).last_epoch = tech.last_epoch;
		}
	}

	formats::TechEntry& entry_of(const sim::Tech& tech)
	{
		const auto& [epoch, index] = entries[std::size_t(&tech - rules.techs.data())];
		return data.epochs[epoch].techs[*index];
	}

	// Two levels for each of these units. Others get their new versions instead.
	void add_levels()
	{
		constexpr std::array<std::pair<std::string_view, std::string_view>, 2> levels{{{"_Veteran", "Veterans"}, {"_Elite", "Elite"}}};
		const std::size_t unit_count = rules.techs.size();
		for (std::size_t i = 0; i < unit_count; i++)
		{
			const sim::Tech unit = rules.techs[i];
			if (!unit.type || !unit.group || rules.types[*unit.type].is_wonder) continue;
			std::optional<uint32_t> previous;
			for (const auto& [suffix, title] : levels)
			{
				const std::string name = objects[*unit.type].type + std::string(suffix);
				const auto row = std::ranges::find_if(tech_rows, [&](const Row& other) { return formats::is_same_name(other[0], name); });
				if (row == tech_rows.end()) continue;
				const uint32_t epoch = std::clamp(parse_count((*row)[std::size_t(TechColumn::Epoch)]), 1u, epoch_count) - 1;
				sim::Tech tech{.costs = get_costs(*row, std::size_t(TechColumn::Costs)), .ticks = to_ticks(parse_number((*row)[std::size_t(TechColumn::Time)])), .first_epoch = epoch, .last_epoch = last_epoch, .producers = unit.producers};
				tech.group = unit.group;
				tech.research = uint32_t(rules.research.size());
				if (previous) tech.required_research = {{*previous}};
				previous = tech.research;
				const sim::EntityType& type = rules.types[*unit.type];
				sim::Research research;
				sim::Research::Change& change = research.types[*unit.type];
				change.hit_points = level_gain;
				if (type.damage > 0) change.damage = std::max((type.damage * level_gain + 50) / 100, 1u);
				rules.research.push_back(std::move(research));
				std::string text = std::format("{}: {}\n+{}% hit points and damage", title, data.get_text(data.objects[*unit.type].name_string_id, ""), level_gain);
				add_tech(std::move(tech), {.name = name, .description_string_id = add_string(std::move(text)), .button_id = add_button((*row)[std::size_t(TechColumn::Icon)])}, epoch);
			}
		}
	}

	void add_version(const Row& row, const std::vector<uint32_t>& all, std::size_t index, uint32_t first_epoch, const std::vector<uint32_t>& producers)
	{
		const Version& version = objects[all[index]];
		const sim::EntityType& type = rules.types[all[index]];
		// without anything else, they are there from the start
		const uint32_t epoch = index == 0 ? first_epoch : std::max(version.epoch, first_epoch);
		const uint32_t end = index + 1 < all.size() ? std::max(objects[all[index + 1]].epoch, epoch + 1) - 1 : last_epoch;
		sim::Tech tech{.type = all[index], .costs = {}, .first_epoch = epoch, .last_epoch = end, .kept_until = last_epoch, .producers = producers};
		if (version.row) tech.costs = get_costs(*version.row, std::size_t(VersionColumn::Costs));
		if (is_free(tech.costs)) tech.costs = get_costs(row, std::size_t(TechColumn::Costs));
		double seconds = version.row ? double(parse_number(version.get(VersionColumn::BuildTime))) : 0.0;
		if (seconds <= 0.0) seconds = double(parse_number(row[std::size_t(TechColumn::Time)]));
		tech.ticks = std::max(to_ticks(seconds), 1u);
		const auto icon = tables.find_property(version.type, "icon");
		const formats::DdfValue* const type_icon = tables.get_types().at(formats::normalize_entry_name(version.type)).value.find("icon");
		formats::TechEntry entry{.name = find_name(version), .object_id = all[index]};
		entry.button_id = add_button(!version.icon.empty() ? version.icon : type_icon ? type_icon->text : icon ? icon->text : std::string());
		if (version.row) entry.description_string_id = add_string(get_text(version.get(VersionColumn::Tooltip)));
		const uint32_t button_id = entry.button_id;
		const sim::Resources costs = tech.costs;
		add_tech(std::move(tech), std::move(entry), epoch);
		if (index == 0) return;

		// Buildings and citizens are renewed by themselves, as in the game. Soldiers are only when their player wants it, as in the first one.
		sim::Tech upgrade{.costs = costs, .ticks = to_ticks(seconds_to_upgrade), .first_epoch = epoch, .last_epoch = end, .kept_until = last_epoch, .producers = producers};
		upgrade.upgrades = {{.old_type = all[index - 1], .new_type = all[index]}};
		upgrade.is_automatic = type.is_building || type.is_worker;
		for (uint32_t& cost : upgrade.costs) cost *= upgrade_price;
		add_tech(std::move(upgrade), {.name = find_name(version), .button_id = button_id}, epoch);
	}

	// whom an effect is for: a type and what is based on it, or a list of them
	std::vector<uint32_t> find_affected(const std::string& name) const
	{
		std::vector<std::string> families{name};
		// some name classes of combat instead
		std::vector<std::string> classes;
		if (const formats::DdfObject* const attribute = tables.find_object("UnitTypeAttribute", name))
		{
			families.clear();
			if (const formats::DdfValue* const members = attribute->value.find("UnitTypeFamilies"))
			{
				for (const formats::DdfValue& member : members->items) families.push_back(member.text);
			}
			if (const formats::DdfValue* const mask = attribute->value.find("RPSMask"))
			{
				for (const formats::DdfValue& member : mask->items) classes.push_back(simplify(member.text));
			}
			if (const formats::DdfValue* const mask = attribute->value.find("MovementMask"); mask && families.empty())
			{
				for (const formats::DdfValue& member : mask->items) families.push_back(member.text);
			}
		}
		std::vector<uint32_t> affected;
		for (const auto& [key, all] : versions)
		{
			const bool is_affected = std::ranges::contains(classes, combat_classes[rules.types[all[0]].family]) || std::ranges::any_of(families, [&](const std::string& family) { return tables.is_a(objects[all[0]].type, family); });
			if (is_affected) affected.insert(affected.end(), all.begin(), all.end());
		}
		return affected;
	}

	// returns whether it makes a difference in our game
	bool add_effect(const Row& row, sim::Research& research, std::vector<std::string>& descriptions) const
	{
		const std::string& target = row[2];
		const std::string& factor = row[5];
		const float value = parse_number(row[7]);
		const uint32_t amount = uint32_t(std::lround(std::abs(value)));
		if (amount == 0) return false;
		constexpr std::string_view gathering = "Gather";
		if (factor.starts_with(gathering))
		{
			if (value < 0.0f) return false;
			std::string resource = factor.substr(gathering.size(), factor.find('_') - gathering.size());
			const bool is_farming = resource == "FoodFarming";
			if (is_farming) resource = "Food";
			const std::optional<sim::Resource> kind = find_resource(resource);
			if (!kind) return false;
			using sim::Work;
			constexpr std::array works{Work::Hunting, Work::Woodcutting, Work::StoneMining, Work::GoldMining, Work::IronMining, Work::TinMining, Work::SaltpeterMining, Work::OilPumping, Work::UraniumMining};
			// so much faster means so much less time
			const uint32_t reduction = amount * 100 / (100 + amount);
			const auto add = [&](Work work) { research.gathering_time_reduction[std::size_t(work)] += reduction; };
			if (*kind == sim::Resource::Food)
			{
				add(Work::Farming);
				if (!is_farming) add(Work::Fishing);
			}
			if (!is_farming) add(works[std::size_t(*kind)]);
			descriptions.push_back(std::format("Citizens get {}{} {}% faster", std::string(1, char(std::tolower(resource[0]))), resource.substr(1), amount));
			return true;
		}
		const std::vector<uint32_t> affected = find_affected(target);
		if (factor == "PopCap")
		{
			// it is for every house, and most towns have about this many
			constexpr uint32_t usual_house_count = 5;
			research.population += amount * usual_house_count;
			descriptions.push_back(std::format("+{} population", amount * usual_house_count));
			return true;
		}
		std::set<std::string> names;
		// of single civilizations, which only make the list long
		std::set<std::string> own_names;
		for (const uint32_t index : affected)
		{
			const sim::EntityType& type = rules.types[index];
			const bool is_produced = std::ranges::contains(rules.techs, std::optional(index), &sim::Tech::type);
			if (!is_produced) continue;
			sim::Research::Change change;
			if (const auto known = research.types.find(index); known != research.types.end()) change = known->second;
			if (factor == "HitPoints" && type.hit_points > 0) change.hit_points += amount;
			else if (factor == "Damage" && type.damage > 0) change.damage += std::max((type.damage * amount + 50) / 100, 1u);
			else if (factor == "Speed" && type.speed > sim::Fixed()) change.speed += type.speed * sim::Fixed::from_ratio(amount, 100);
			else if (factor == "Range" && (type.damage > 0 || type.converts)) change.attack_range += sim::Fixed::from_int(amount);
			else if (factor == "LOS") change.sight_range += sim::Fixed::from_int(amount);
			else if (factor == "Cost" && value < 0.0f) change.cost_reduction += amount;
			else if (factor == "BuildTime" && value < 0.0f) change.time_reduction += amount;
			else if (factor == "ConvertTimeModifier" && type.converts) change.recharge_rate += amount;
			else continue;
			research.types[index] = change;
			const auto producing = std::ranges::find(rules.techs, std::optional(index), &sim::Tech::type);
			(producing->group && !type.is_wonder ? own_names : names).insert(data.objects[versions.at(formats::normalize_entry_name(objects[index].type))[0]].name);
		}
		if (names.empty()) names = own_names;
		if (names.empty()) return false;
		std::string list;
		for (const std::string& name : names)
		{
			list += (list.empty() ? "" : ", ") + describe_type(name);
		}
		const std::array<std::pair<std::string_view, std::string>, 8> effects{{
			{"HitPoints", std::format("+{}% hit points", amount)}, {"Damage", std::format("+{}% damage", amount)}, {"Speed", std::format("+{}% speed", amount)}, {"Range", std::format("+{} range", amount)},
			{"LOS", std::format("+{} sight", amount)}, {"Cost", std::format("{}% cheaper", amount)}, {"BuildTime", std::format("made in {}% less time", amount)}, {"ConvertTimeModifier", std::format("convert {}% faster", amount)}
		}};
		const auto effect = std::ranges::find(effects, factor, &std::pair<std::string_view, std::string>::first);
		descriptions.push_back(std::format("{}: {}", list, effect->second));
		return true;
	}

	std::string describe_type(const std::string& name) const
	{
		const std::vector<uint32_t>& all = versions.at(formats::normalize_entry_name(name));
		// soldiers have a new name in every epoch, but their class stays
		const sim::EntityType& type = rules.types[all[0]];
		const bool is_soldier = !type.is_building && !type.is_worker && all.size() > 1;
		return is_soldier ? describe_class(name) : data.get_text(data.objects[all[0]].name_string_id, name);
	}

	// "HeavyInfantry1" is "heavy infantry"
	static std::string describe_class(const std::string& type)
	{
		std::string text;
		for (const char c : type)
		{
			if (c >= '0' && c <= '9') continue;
			if (c >= 'A' && c <= 'Z' && !text.empty()) text += ' ';
			text += char(std::tolower(c));
		}
		return text;
	}

	void add_research()
	{
		// by branch and epoch
		std::map<std::pair<std::string, uint32_t>, std::vector<uint32_t>> branch_research;
		for (const Row& row : tech_rows)
		{
			const std::string& branch = row[std::size_t(TechColumn::Branch)];
			const uint32_t epoch = std::clamp(parse_count(row[std::size_t(TechColumn::Epoch)]), 1u, epoch_count) - 1;
			if (branch == "Main")
			{
				if (epoch > 0) add_advance(epoch, parse_count(row[std::size_t(TechColumn::Points)]));
				continue;
			}
			using sim::Resource;
			constexpr std::array<std::pair<std::string_view, std::array<Resource, 2>>, 3> branches{{{"Economic", {Resource::Food, Resource::Wood}}, {"Imperial", {Resource::Stone, Resource::Gold}}, {"Military", {Resource::Food, Resource::Gold}}}};
			const auto known = std::ranges::find(branches, branch, &std::pair<std::string_view, std::array<Resource, 2>>::first);
			const std::vector<uint32_t> producers = find_producers(row[std::size_t(TechColumn::Host)]);
			if (known == branches.end() || producers.empty()) continue;
			const formats::DdfObject* const set = tables.find_object("UpgradeRefSet", row[std::size_t(TechColumn::Upgrade)]);
			const formats::DdfValue* const effects = set ? set->value.find("upgrades") : nullptr;
			if (!effects) continue;
			sim::Research research;
			std::vector<std::string> descriptions;
			for (const formats::DdfValue& effect : effects->items)
			{
				const auto effect_row = std::ranges::find_if(effect_rows, [&](const Row& other) { return other.size() >= 8 && formats::is_same_name(other[0], effect.text); });
				if (effect_row != effect_rows.end()) add_effect(*effect_row, research, descriptions);
			}
			if (descriptions.empty()) continue;
			sim::Tech tech{.ticks = to_ticks(seconds_to_research), .first_epoch = epoch, .last_epoch = last_epoch, .producers = producers};
			for (const Resource resource : known->second) tech.costs[std::size_t(resource)] = base_research_cost + research_cost_per_epoch * epoch;
			tech.research = uint32_t(rules.research.size());
			branch_research[{branch, epoch}].push_back(*tech.research);
			rules.research.push_back(std::move(research));
			// the name up to the colon, then what it does
			std::string text = get_text(row[std::size_t(TechColumn::DisplayName)]) + ":";
			for (const std::string& description : descriptions) text += (text.ends_with(':') ? " " : "\n") + description;
			text += std::format("\nAll {} research of an epoch brings a leader,\nand the crown to whoever is the first to do it", simplify(branch));
			add_tech(std::move(tech), {.name = row[0], .description_string_id = add_string(std::move(text)), .button_id = add_button(row[std::size_t(TechColumn::Icon)])}, epoch);
		}
		add_crowns(branch_research);
		for (const auto& [key, research] : branch_research)
		{
			const auto leader = leader_techs.find(key.first);
			if (leader == leader_techs.end()) continue;
			for (const uint32_t tech : leader->second)
			{
				if (rules.techs[tech].type) rules.techs[tech].required_research.push_back(research);
			}
		}
	}

	// The game gives them for points at the end of some epochs, for a while and with one of many effects.
	void add_crowns(const std::map<std::pair<std::string, uint32_t>, std::vector<uint32_t>>& branch_research)
	{
		const auto add = [&](const std::string& branch, std::string description, const std::string& icon, sim::Research research)
		{
			sim::Crown crown{.gift = uint32_t(rules.research.size())};
			for (const auto& [key, needed] : branch_research)
			{
				if (key.first == branch) crown.research_by_epoch.emplace_back(key.second, needed);
			}
			if (crown.research_by_epoch.empty()) return;
			rules.research.push_back(std::move(research));
			rules.crowns.push_back(std::move(crown));
			crowns.push_back({.name = simplify(branch) + " crown", .description = std::move(description), .icon = icon});
		};
		constexpr uint32_t gain = 10;
		constexpr uint32_t building_gain = 20;
		constexpr uint32_t population_gain = 15;
		sim::Research military;
		sim::Research imperial{.population = population_gain};
		for (uint32_t i = 0; i < rules.types.size(); i++)
		{
			const sim::EntityType& type = rules.types[i];
			if (type.is_building && type.hit_points > 0) imperial.types[i].hit_points = building_gain;
			else if (type.damage > 0 && type.speed > sim::Fixed()) military.types[i].damage = std::max((type.damage * gain + 50) / 100, 1u);
		}
		sim::Research economic;
		economic.gathering_time_reduction.fill(gain);
		add("Military", std::format("+{}% damage for all units", gain), "icon_crown_military", std::move(military));
		add("Economic", std::format("Citizens need {}% less time to get resources", gain), "icon_crown_economic", std::move(economic));
		add("Imperial", std::format("+{}% hit points for buildings, +{} population", building_gain, population_gain), "icon_crown_imperial", std::move(imperial));
	}

	void add_advance(uint32_t epoch, uint32_t points)
	{
		sim::Tech tech{.ticks = to_ticks(seconds_to_advance), .first_epoch = epoch - 1, .last_epoch = epoch - 1, .producers = find_producers(std::string(city_center))};
		tech.costs[std::size_t(sim::Resource::Food)] = points * food_per_tech_point;
		tech.costs[std::size_t(sim::Resource::Gold)] = points * gold_per_tech_point;
		data.epochs[epoch].advance = {.name = data.get_epoch_name(epoch), .id = 0, .first_epoch = epoch - 1, .last_epoch = epoch - 1, .button_id = add_button(find_center_icon(epoch))};
		entries.emplace_back(epoch, std::nullopt);
		rules.techs.push_back(std::move(tech));
	}

	// that of the city center in this epoch
	std::string find_center_icon(uint32_t epoch) const
	{
		std::string icon;
		for (const uint32_t version : find_producers(std::string(city_center)))
		{
			if (icon.empty() || objects[version].epoch <= epoch) icon = objects[version].icon;
		}
		return icon;
	}

	void add_rest()
	{
		for (const auto& [type, missile] : missiles)
		{
			if (const auto found = versions.find(formats::normalize_entry_name(missile)); found != versions.end()) data.objects[type].projectile_id = found->second[0];
		}
		// spies have no use for what is only in the way
		std::vector<bool> targets;
		for (const sim::EntityType& type : rules.types) targets.push_back(type.is_building && !type.is_wall && !type.is_gate && !type.is_road && !type.is_bridge && !type.resource);
		for (sim::Power& power : rules.powers)
		{
			if (sim::needs_building(power.kind)) power.victims = targets;
		}
		sim::Improvement improvement;
		const auto set = [&](sim::Stat stat, uint32_t gain, uint32_t cost)
		{
			improvement.gains[std::size_t(stat)] = gain;
			improvement.costs[std::size_t(stat)] = cost;
		};
		// about what the first game has for its units
		set(sim::Stat::Damage, 12, 150);
		set(sim::Stat::HitPoints, 12, 150);
		set(sim::Stat::Speed, 10, 100);
		set(sim::Stat::Range, 8, 150);
		rules.improvements.push_back(improvement);
		rules.resource_count = sim::resource_count;
		rules.has_research_of_first_epoch = true;
		rules.population_per_territory = 25;
		rules.carried_amount = 12;
		rules.ticks_per_resource = 20;
		rules.ticks_to_wonder_victory = to_ticks(wonder_victory_seconds);
	}

	std::unique_ptr<const SecondGame> finish()
	{
		std::vector<const formats::TechEntry*> techs;
		for (const auto& [epoch, index] : entries) techs.push_back(index ? &data.epochs[epoch].techs[*index] : &data.epochs[epoch].advance);
		// their addresses stay the same
		GameRules game_rules(std::move(rules), std::move(techs), std::move(predecessors), std::move(civilizations));
		for (const formats::TechEntry& power : data.unit_powers) game_rules.powers.push_back(&power);
		game_rules.crowns = std::move(crowns);
		return std::make_unique<const SecondGame>(std::move(data), std::move(game_rules));
	}
};
} // namespace

std::unique_ptr<const SecondGame> load_second_game(std::shared_ptr<const SecondGameModels> tables)
{
	return Builder(std::move(tables)).build();
}
} // namespace app
