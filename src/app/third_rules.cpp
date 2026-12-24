#include "app/third_rules.hpp"

#include <algorithm>
#include <array>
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

#include <spdlog/spdlog.h>

#include "app/table_rules.hpp"
#include "formats/archive_helpers.hpp"

namespace app
{
namespace
{
using Row = std::vector<std::string>;

struct RegionInfo
{
	// what the names of its units start with
	std::string_view prefix;
	std::string_view name;
	std::string_view tech_table;
	std::string_view description;
	// of its soldiers, in percent of those in the tables, so that all of them win about as often
	uint32_t hit_points;
};
// their numbers are those of the groups of techs, and of the regions that the interface looks different in
constexpr std::array<RegionInfo, 3> regions{{
	{"WST_", "Western", "db/techtree/western_techs.csv", "Few, but strong and expensive soldiers", 130},
	{"MID_", "Middle Eastern", "db/techtree/mideastern_techs.csv", "Fast attacks, spies and cheap machines", 110},
	{"EST_", "Far Eastern", "db/techtree/fareastern_techs.csv", "Many cheap soldiers, and priests who convert enemies", 90}
}};

constexpr uint32_t epoch_count = 5;
constexpr uint32_t last_epoch = epoch_count - 1;

// Our own choices, where the game has something else. It pays epochs with tech points.
constexpr uint32_t wood_per_tech_point = 6;
constexpr uint32_t gold_per_tech_point = 6;
constexpr double seconds_to_advance = 60.0;
constexpr double seconds_to_research = 30.0;
constexpr double seconds_to_upgrade = 30.0;
// in units
constexpr uint32_t upgrade_price = 3;
constexpr uint32_t worker_price = 50;
constexpr uint32_t worker_hit_points = 200;
constexpr uint32_t worker_damage = 10;
constexpr double seconds_per_worker = 12.0;
constexpr uint32_t warehouse_price = 150;
// it has to be there for those who are out of gold
constexpr uint32_t market_price = 400;
// they give more room in the game, but only raise the morale here, and only one civilization has them
constexpr uint32_t house_price = 80;
constexpr uint32_t gate_price = 100;
constexpr uint32_t trader_price = 100;
constexpr uint32_t gold_per_trip = 60;
constexpr uint32_t transport_price = 200;
constexpr uint32_t transport_capacity = 15;
// burning ships that others keep away from, instead of ones that explode
constexpr uint32_t fire_ship_damage = 120;
constexpr double seconds_between_fires = 2.0;
// planes have no price, as they only come for single flights
constexpr uint32_t fighter_price = 250;
constexpr uint32_t bomber_price = 400;
constexpr double seconds_per_plane = 20.0;
constexpr uint32_t planes_per_airbase = 6;
constexpr double seconds_in_the_air = 90.0;
// their damage in the tables is that of a whole flight
constexpr uint32_t bombs_per_flight = 10;
constexpr uint32_t shots_per_flight = 40;
constexpr uint32_t deposit_amount = 12000;
constexpr uint32_t workers_per_deposit = 10;
constexpr uint32_t tree_amount = 200;
constexpr uint32_t workers_per_tree = 3;
// how fast arrows and the like are, in cells per second
constexpr double shot_speed = 10.0;
// everybody in it takes all of the damage here, so field guns would be better than anything else
constexpr float splash_scale = 0.5f;
// whoever attacks from farther away shoots
constexpr float min_shooting_range = 1.5f;

// the columns of the tech trees
enum class Column : std::size_t
{
	Name,
	DisplayName,
	Icon = 4,
	Host = 6,
	HostGroup,
	Produced,
	Upgrades,
	Time,
	Costs,
	Replaced = 17,
	Epoch,
	// the first one that doesn't have it anymore, or 0
	ObsoleteEpoch,
	Flags,
	Count
};

const std::string& get(const Row& row, Column column)
{
	return row[std::size_t(column)];
}

// raw material, wealth and tech points; the last ones aren't used
sim::Resources make_costs(uint32_t raw_material, uint32_t wealth)
{
	sim::Resources costs{};
	costs[std::size_t(sim::Resource::Wood)] = raw_material;
	costs[std::size_t(sim::Resource::Gold)] = wealth;
	return costs;
}

// whom an attack is better or worse against than usual, in percent
struct Versus
{
	std::map<std::string, uint32_t> labels;
	// only counts for those whose label has nothing
	std::map<std::string, uint32_t> modifiers;
	bool hits_ground = true;
	bool hits_helicopters = false;
	bool hits_planes = false;
	bool hits_submarines = false;

	bool operator==(const Versus&) const = default;
};

// one of the forms that a unit has in the course of the epochs
struct Unit
{
	// of the tables; none for workers, which aren't in the tech tree
	const Row* row;
	std::string name;
	uint32_t region;
	uint32_t first_epoch;
	uint32_t last_epoch;
	std::optional<std::size_t> previous{};
	std::optional<std::size_t> next{};
	uint32_t type = 0;
};

class Builder : private TableRules
{
public:
	explicit Builder(std::shared_ptr<const SecondGameModels> game) : TableRules(std::move(game)) {}

	std::unique_ptr<const SecondGame> build()
	{
		read_colors();
		read_sounds();
		for (auto& row : rules.weapon_percentages) row.fill(100);
		data.epochs.resize(epoch_count);
		for (uint32_t epoch = 0; epoch < epoch_count; epoch++) set_epoch_name(epoch, get_text(std::format("tx_name_epoch{}", epoch + 1)) + " Age");
		add_powers();
		for (uint32_t region = 0; region < regions.size(); region++) read_tree(region);
		add_types();
		add_scenery();
		add_percentages();
		for (std::size_t i = 0; i < units.size(); i++) add_production(i);
		for (uint32_t region = 0; region < regions.size(); region++) add_research(region);
		add_advances();
		add_civilizations();
		add_rest();
		return finish();
	}

private:
	std::array<std::vector<Row>, regions.size()> trees;
	std::vector<Unit> units;
	// by the lower case names of the tables
	std::map<std::string, uint32_t> types;
	// both are what the types of the rules refer to
	std::vector<std::pair<std::string, std::string>> families;
	std::vector<Versus> attack_classes;
	std::map<uint32_t, std::string> missiles;

	bool is_a(std::string_view name, std::string_view ancestor) const { return tables.is_a(name, ancestor); }

	float get_property(std::string_view name, std::string_view property) const { return get_number(tables.find_property(name, property)); }

	// of a type itself or what it is based on, such as "label"
	std::string find_word(std::string_view name, std::string_view value) const
	{
		constexpr int max_ancestor_count = 16;
		auto type = tables.get_types().find(formats::normalize_entry_name(name));
		for (int i = 0; i < max_ancestor_count && type != tables.get_types().end(); i++)
		{
			if (const formats::DdfValue* const found = type->second.value.find(value)) return found->text;
			const formats::DdfValue* const parent = type->second.value.find("Parent");
			if (!parent) break;
			type = tables.get_types().find(formats::normalize_entry_name(parent->text));
		}
		return {};
	}

	void add_powers()
	{
		using Kind = sim::Power::Kind;
		constexpr sim::Fixed spy_range = sim::Fixed::from_int(2);
		const auto add = [&](std::string_view name, const std::string& icon, const sim::Power& power)
		{
			rules.powers.push_back(power);
			data.unit_powers.push_back({.name = std::string(name), .button_id = add_button(icon)});
		};
		add("Rally", "icon_unitact_rallyPoint", {.kind = Kind::Rally, .radius = sim::Fixed::from_int(7), .damage = 20});
		add("Sabotage", "icon_upg_sabotage", {.kind = Kind::Sabotage, .range = spy_range, .radius = spy_range, .ticks = to_ticks(30.0), .damage = 15});
		add("Theft", "icon_upg_infiltrate", {.kind = Kind::Theft, .range = spy_range, .radius = spy_range, .damage = 10});
	}

	// what a row of the tree makes; none if our game has no use for it
	std::optional<std::string> find_product(const Row& row, uint32_t region) const
	{
		std::string name = get(row, Column::Produced);
		// planes and traders only have it as the name of the row
		if (name.empty()) name = get(row, Column::Name);
		if (!formats::normalize_entry_name(name).starts_with(formats::normalize_entry_name(regions[region].prefix))) return std::nullopt;
		// buildings of the Middle East drive to their place, but they are built like all others here
		if (name.ends_with("_p"))
		{
			name.back() = 'u';
			if (!tables.get_types().contains(formats::normalize_entry_name(name))) return std::nullopt;
		}
		const std::string simple = formats::normalize_entry_name(name);
		if (!tables.get_types().contains(simple) ) return std::nullopt;
		// towers with stairs are left out, as nobody walks on walls here
		if (is_a(name, "ROOT_WallBase")) return simple.ends_with("_access") ? std::nullopt : std::optional(name);
		// what only builds has been replaced by workers, and monuments are for tribes that aren't there
		constexpr std::array<std::string_view, 2> unwanted{"builder", "monument"};
		if (std::ranges::any_of(unwanted, [&](std::string_view word) { return simple.contains(word); })) return std::nullopt;
		if (get(row, Column::Flags).contains("Hidden") && !simple.contains("warehouse")) return std::nullopt;
		if (get(row, Column::Host).empty() && get(row, Column::HostGroup).empty()) return std::nullopt;
		return name;
	}

	void read_tree(uint32_t region)
	{
		std::vector<Row>& rows = trees[region];
		rows = tables.read_rows(regions[region].tech_table);
		std::erase_if(rows, [](const Row& row) { return row.size() < std::size_t(Column::Count); });
		std::map<std::string, const Row*> rows_by_name;
		for (const Row& row : rows) rows_by_name.emplace(formats::normalize_entry_name(get(row, Column::Name)), &row);
		const std::size_t first = units.size();
		for (uint32_t epoch = 0; epoch < epoch_count; epoch++)
		{
			std::string name = std::format("{}worker_forest{}", regions[region].prefix, epoch + 1);
			if (tables.get_types().contains(formats::normalize_entry_name(name))) units.push_back({.row = nullptr, .name = std::move(name), .region = region, .first_epoch = epoch, .last_epoch = last_epoch});
			if (epoch > 0 && units.size() > first + 1) link(units.size() - 2, units.size() - 1);
		}
		std::map<const Row*, std::size_t> indices;
		for (const Row& row : rows)
		{
			std::optional<std::string> name = find_product(row, region);
			if (!name || std::ranges::contains(units, *name, &Unit::name)) continue;
			const uint32_t obsolete_epoch = parse_count(get(row, Column::ObsoleteEpoch));
			uint32_t epoch = std::clamp(parse_count(get(row, Column::Epoch)), 1u, epoch_count) - 1;
			// a medieval gun that this civilization has from the start in the game, when others have nothing like it
			if (formats::is_same_name(*name, "EST_field_gun2")) epoch = std::max(epoch, 1u);
			indices.emplace(&row, units.size());
			units.push_back({.row = &row, .name = std::move(*name), .region = region, .first_epoch = epoch, .last_epoch = obsolete_epoch > epoch + 1 ? std::min(obsolete_epoch - 2, last_epoch) : last_epoch});
		}
		for (const auto& [row, index] : indices)
		{
			// what isn't there itself could have replaced something
			const Row* replaced = row;
			for (std::size_t i = 0; i < rows.size(); i++)
			{
				const auto found = rows_by_name.find(formats::normalize_entry_name(get(*replaced, Column::Replaced)));
				if (found == rows_by_name.end()) break;
				replaced = found->second;
				const auto previous = indices.find(replaced);
				if (previous == indices.end()) continue;
				// the same one can be replaced by several, of which the first one counts
				if (previous->second != index && !units[previous->second].next && units[previous->second].first_epoch <= units[index].first_epoch) link(previous->second, index);
				break;
			}
		}
	}

	void link(std::size_t previous, std::size_t next)
	{
		// nothing comes after itself
		for (std::optional<std::size_t> i = previous; i; i = units[*i].previous)
		{
			if (*i == next) return;
		}
		units[previous].next = next;
		units[next].previous = previous;
	}

	// all forms of something after each other, as the last one that a player can have is the newest
	void add_types()
	{
		for (std::size_t first = 0; first < units.size(); first++)
		{
			if (units[first].previous) continue;
			for (std::optional<std::size_t> i = first; i; i = units[*i].next)
			{
				units[*i].type = uint32_t(rules.types.size());
				types.emplace(formats::normalize_entry_name(units[*i].name), units[*i].type);
				if (*i != first) predecessors.emplace(units[*i].type, units[*i].type - 1);
				add_type(units[*i], units[first].name);
			}
		}
		for (const ThirdTown& town : third_towns)
		{
			if (!types.contains(formats::normalize_entry_name(town.center)) || !types.contains(formats::normalize_entry_name(town.worker))) throw std::runtime_error("The game's tables have no workers or city centers");
		}
	}

	std::string find_name(std::string_view name) const
	{
		const formats::DdfValue* const property = tables.find_property(name, "displayname");
		const std::string text = property ? get_text(property->text) : std::string();
		return text.empty() ? std::string(name) : text;
	}

	// what players read about it, without the keys of the original
	std::string find_description(std::string_view name) const
	{
		const formats::DdfValue* const property = tables.find_property(name, "VerboseTooltip");
		std::string text;
		for (const auto line_range : (property ? get_text(property->text) : std::string()) | std::views::split('\n'))
		{
			const std::string_view line(line_range.begin(), line_range.end());
			if (line.empty() || line.contains("Hotkey")) continue;
			if (!text.empty()) text += '\n';
			text += line;
		}
		return text;
	}

	void add_type(const Unit& unit, const std::string& first_name)
	{
		constexpr sim::Fixed tick_length = sim::Fixed::from_ratio(1, sim::ticks_per_second);
		const std::string& name = unit.name;
		const std::string simple = formats::normalize_entry_name(name);
		sim::EntityType type;
		formats::ObjectEntry object{};
		object.name = first_name;
		object.id = uint32_t(rules.types.size());
		object.scale = 1.0f;
		type.is_worker = !unit.row || is_a(name, "ROOT_naval_fishing");
		type.is_building = is_a(name, "ROOT_bare_bone_building");
		const bool is_dock = is_a(name, "ROOT_dock");
		type.is_plane = is_a(name, "ROOT_airplane_ranged");
		const std::string movement = simplify(find_property_text(name, "moveType"));
		type.medium = is_dock || movement.contains("naval") ? sim::Medium::Water : movement.ends_with("air") ? sim::Medium::Air : sim::Medium::Land;

		for (const std::string_view ability_name : {"AirplaneMove", "HelicopterMove", "NavalMove", "VehicleMove"})
		{
			const formats::DdfValue* const ability = tables.find_ability(name, ability_name);
			if (!ability || type.is_building) continue;
			type.speed = to_fixed(get_number(ability->find("speed"))) * tick_length;
			type.turn_rate = to_fixed(get_number(ability->find("angSpeed"), 360.0f) * std::numbers::pi_v<float> / 180.0f) * tick_length;
			object.elevation = std::abs(get_number(ability->find("CruisingHeight")));
			break;
		}
		const float size = std::max(get_property(name, "SizeX"), get_property(name, "SizeY"));
		constexpr float min_radius = 0.15f;
		type.radius = to_fixed(std::max(size * 0.55f, min_radius));
		object.collision_radius = std::max(size * 0.55f, min_radius);
		if (type.is_building)
		{
			const float footprint = std::max(get_property(name, "FootprintSizeX"), get_property(name, "FootprintSizeY"));
			// some have a lot of room in front of them
			type.size = std::max(uint32_t(std::lround(std::min(footprint, size + 2.0f))), 1u);
			type.is_obstacle = true;
			object.tile_count = type.size;
		}

		type.hit_points = unit.row ? uint32_t(get_property(name, "hitpoints")) : worker_hit_points + worker_hit_points / 4 * unit.first_epoch;
		const std::pair<std::string, std::string> family(formats::normalize_entry_name(find_word(name, "label")), formats::normalize_entry_name(find_word(name, "modifierLabel")));
		const auto known_family = std::ranges::find(families, family);
		type.family = uint32_t(known_family - families.begin());
		if (known_family == families.end()) families.push_back(family);
		object.family_index = type.family;
		add_attack(unit, type, object.id);
		const formats::DdfValue* const sight = tables.find_ability(name, "LOS");
		type.sight_range = to_fixed(sight ? get_number(sight->find("range"), 8.0f) : 8.0f);
		const bool is_mobile = !type.is_building;
		type.fires_on_the_move = type.damage > 0 && is_mobile && !type.is_plane && (movement == "wheeled" || type.medium != sim::Medium::Land);
		if (is_mobile) type.population = std::max(uint32_t(get_property(name, "popCount")), 1u);
		if (type.is_plane) type.population = 1;
		if (is_mobile && type.damage > 0 && !type.is_worker) type.hit_points = type.hit_points * regions[unit.region].hit_points / 100;
		type.improvement = (type.damage > 0 && is_mobile) || type.is_worker ? std::optional(0u) : std::nullopt;
		add_roles(simple, name, type);
		if (type.is_building) object.tile_count = type.size;
		add_look(name, type, object);
		add_sounds(name, type, object);
		object.hit_points = type.hit_points;
		object.name_string_id = add_string(unit.row ? find_name(name) : "Worker");
		rules.types.push_back(std::move(type));
		data.objects.push_back(std::move(object));
	}

	std::string find_property_text(std::string_view name, std::string_view property) const
	{
		const formats::DdfValue* const value = tables.find_property(name, property);
		return value ? value->text : std::string();
	}

	// what it is for, besides fighting
	void add_roles(const std::string& simple, const std::string& name, sim::EntityType& type) const
	{
		using Kind = sim::Aura::Kind;
		const auto accept = [&](sim::Resource resource) { type.accepts[std::size_t(resource)] = true; };
		if (is_a(name, "ROOT_city_center"))
		{
			type.claims_territory = true;
			type.accepts.fill(true);
			type.auras.push_back({.kind = Kind::TownMorale, .range = sim::Fixed::from_int(14)});
		}
		if (simple.contains("warehouse"))
		{
			accept(sim::Resource::Wood);
			accept(sim::Resource::Gold);
		}
		if (is_a(name, "ROOT_dock"))
		{
			accept(sim::Resource::Gold);
			type.auras.push_back({.kind = Kind::Healing, .range = sim::Fixed::from_int(8), .amount = 20, .medium = sim::Medium::Water});
		}
		if (is_a(name, "ROOT_WallBase"))
		{
			type.is_gate = simple.ends_with("_gate");
			// it takes up four cells, through which friends can walk
			type.is_obstacle = !type.is_gate;
			// what connects the parts of a wall is only a part of its look
			type.is_wall = !type.is_gate && !simple.ends_with("_connector");
			type.size = 1;
		}
		type.is_market = is_a(name, "ROOT_market") || (type.is_building && simple.contains("market"));
		type.is_house = type.is_building && simple.contains("house") && !simple.contains("warehouse");
		if (type.is_building && simple.contains("hospital")) type.auras.push_back({.kind = Kind::Healing, .range = sim::Fixed::from_int(8), .amount = 20});
		if (type.is_building && simple.contains("airbase")) type.hangar_capacity = planes_per_airbase;
		if (!type.is_building && simple.contains("carrier")) type.hangar_capacity = planes_per_airbase;
		if (simple.contains("trade_cart")) type.gold_per_trip = gold_per_trip;
		// some helicopters only carry others
		if (simple.contains("trade_ship") || (simple.contains("helicopter") && type.damage == 0)) type.capacity = transport_capacity;
		const bool is_spy = simple.contains("agent");
		const bool is_hero = simple.contains("hero");
		if (is_spy || is_hero)
		{
			constexpr double seconds_to_recharge = 60.0;
			type.max_energy = 100;
			type.energy_per_tick = type.max_energy * sim::energy_unit / to_ticks(seconds_to_recharge);
		}
		if (is_spy)
		{
			type.powers = {1, 2};
			type.skills.is_cloaked = true;
		}
		if (is_hero)
		{
			type.is_unique = true;
			type.powers = {0};
			type.auras.push_back({.kind = Kind::Morale, .range = sim::Fixed::from_int(7), .amount = 2});
		}
		if (type.converts) type.detection_range = type.sight_range;
	}

	// what it does without being told; none if it has nothing like that
	const formats::DdfValue* find_attack(const std::string& name) const
	{
		const formats::DdfValue* const ability = tables.find_ability(name, "Attack");
		const formats::DdfValue* const attacks = ability ? ability->find("attacks") : nullptr;
		if (!attacks) return nullptr;
		const auto found = std::ranges::find_if(attacks->items, [](const formats::DdfValue& attack)
		{
			const formats::DdfValue* const usage = attack.find("usageType");
			return usage && formats::is_same_name(usage->text, "Primary");
		});
		return found == attacks->items.end() ? nullptr : &*found;
	}

	void add_attack(const Unit& unit, sim::EntityType& type, uint32_t index)
	{
		const formats::DdfValue* const attack = find_attack(unit.name);
		// for those who don't attack; there are never that many
		type.attack_class = UINT32_MAX;
		if (formats::normalize_entry_name(unit.name).contains("fire_ship"))
		{
			type.damage = fire_ship_damage + fire_ship_damage / 2 * unit.first_epoch;
			type.attack_range = sim::Fixed::from_int(1);
			type.ticks_between_attacks = to_ticks(seconds_between_fires);
			type.splash_radius = sim::Fixed::from_int(2);
			Versus versus{.labels = {}, .modifiers = {}};
			add_versus(unit.name, versus);
			set_attack_class(std::move(versus), type);
			return;
		}
		if (!attack) return;
		const auto get_value = [&](std::string_view value) { return get_number(attack->find(value)); };
		const auto is = [&](std::string_view value, std::string_view expected)
		{
			const formats::DdfValue* const found = attack->find(value);
			return found && formats::is_same_name(found->text, expected);
		};
		const float range = std::max(get_value("range"), 0.3f);
		type.attack_range = to_fixed(range);
		type.ticks_between_attacks = std::max(to_ticks(double(std::max(get_value("reloadTime"), 0.1f))), 1u);
		type.converts = is("attackType", "Convert");
		if (type.converts) return;
		type.damage = unit.row ? uint32_t(get_value("damage")) : worker_damage;
		if (type.damage == 0) return;
		type.splash_radius = to_fixed(get_value("areaDamageRadius") * splash_scale);
		const bool is_ranged = range >= min_shooting_range;
		if (is_ranged)
		{
			type.shot_speed = to_fixed(float(shot_speed / double(sim::ticks_per_second)));
			const formats::DdfValue* const missile = attack->find("missileName");
			if (missile) missiles[index] = missile->text;
			type.weapon = uint32_t(find_weapon(missile ? missile->text : std::string_view()));
		}
		const bool is_fighter = type.is_plane && formats::normalize_entry_name(unit.name).contains("fighter");
		const bool is_anti_air = is("validTargets", "AllAirCombat");
		if (type.is_plane)
		{
			type.flight_ticks = to_ticks(seconds_in_the_air);
			// fighters shoot as long as they are in the air
			type.damage = std::max(type.damage / (is_fighter ? shots_per_flight : bombs_per_flight), 1u);
			type.ammunition = is_fighter ? 0 : bombs_per_flight;
			type.ticks_to_rearm = is_fighter ? 0 : to_ticks(1.0);
			type.ticks_between_attacks = std::min(type.ticks_between_attacks, to_ticks(1.0));
		}
		Versus versus{.labels = {}, .modifiers = {}};
		versus.hits_ground = !is_anti_air;
		versus.hits_planes = is_anti_air || is_fighter;
		versus.hits_helicopters = versus.hits_planes || (is_ranged && !type.is_plane && !is("attackType", "AttackLocation") && !is("validTargets", "NonAirUnits"));
		versus.hits_submarines = type.medium != sim::Medium::Land;
		add_versus(unit.name, versus);
		set_attack_class(std::move(versus), type);
	}

	// many are the same
	void set_attack_class(Versus versus, sim::EntityType& type)
	{
		const auto known = std::ranges::find(attack_classes, versus);
		type.attack_class = uint32_t(known - attack_classes.begin());
		if (known == attack_classes.end()) attack_classes.push_back(std::move(versus));
	}

	void add_versus(const std::string& name, Versus& versus) const
	{
		const auto type = tables.get_types().find(formats::normalize_entry_name(name));
		const formats::DdfValue* const list = type == tables.get_types().end() ? nullptr : type->second.value.find("versus");
		if (!list) return;
		for (const formats::DdfValue& item : list->items)
		{
			const uint32_t percentage = uint32_t(std::lround(get_number(item.find("attackBonus"), 1.0f) * 100.0f));
			if (const formats::DdfValue* const label = item.find("label")) versus.labels.emplace(formats::normalize_entry_name(label->text), percentage);
			else if (const formats::DdfValue* const modifier = item.find("modifierLabel")) versus.modifiers.emplace(formats::normalize_entry_name(modifier->text), percentage);
		}
	}

	void add_percentages()
	{
		for (const auto& [label, modifier] : families)
		{
			std::vector<uint32_t>& percentages = rules.family_percentages.emplace_back();
			for (const Versus& versus : attack_classes)
			{
				const bool can_hit = label == "plane" ? versus.hits_planes : label == "helicopter" ? versus.hits_helicopters : label == "submarine" ? versus.hits_submarines : versus.hits_ground;
				const auto by_label = versus.labels.find(label);
				const auto by_modifier = versus.modifiers.find(modifier);
				percentages.push_back(!can_hit ? 0 : by_label != versus.labels.end() ? by_label->second : by_modifier != versus.modifiers.end() ? by_modifier->second : 100);
			}
			data.families.emplace_back().name = describe_family(label, modifier);
		}
	}

	// "armored ships"
	static std::string describe_family(const std::string& label, const std::string& modifier)
	{
		constexpr std::array<std::pair<std::string_view, std::string_view>, 6> modifiers{{{"metal", "armored "}, {"wood", "wooden "}, {"melee", "melee "}, {"ranged", "ranged "}, {"support", "supporting "}, {"genetic", "genetic "}}};
		if (label.empty()) return "others";
		const auto found = std::ranges::find(modifiers, modifier, &std::pair<std::string_view, std::string_view>::first);
		const bool is_plural = label == "infantry" || label == "cavalry" || label == "artillery";
		return std::string(found == modifiers.end() ? "" : found->second) + (label == "support" ? "helpers" : label) + (is_plural || label == "support" ? "" : "s");
	}

	void add_look(const std::string& name, const sim::EntityType& type, formats::ObjectEntry& object)
	{
		const std::string visual = find_word(name, "visualName");
		const std::string& look = visual.empty() || tables.find_look_scale(name) ? name : visual;
		const std::optional<float> scale = tables.find_look_scale(look);
		if (!scale) return;
		object.scale = *scale;
		object.graphics_index = uint32_t(data.graphics.size());
		formats::GraphicsEntry& graphics = data.graphics.emplace_back();
		graphics.name = look;
		graphics.id = uint32_t(data.graphics.size());
		graphics.look.model_path = look;
		graphics.is_turned = type.speed > sim::Fixed();
		const auto find_state_sound = [&](std::string_view state)
		{
			const std::optional<std::string> sound = tables.find_state_sound(look, state);
			return sound ? find_sounds(*sound) : std::vector<uint32_t>();
		};
		if (type.damage > 0)
		{
			if (const std::vector<uint32_t> found = find_state_sound("Attack1"); !found.empty()) graphics.attack_sound = found[0];
		}
		if (!type.is_worker) return;
		using Action = formats::GraphicsEntry::Action;
		for (const auto& [action, sound] : {std::pair{Action::Mine, "Resource_stone"}, std::pair{Action::Chop, "Resource_wood"}, std::pair{Action::Build, "Citizen_build"}}) graphics.animations[std::size_t(action)].sound = find_sound(sound);
	}

	// a sound or all of a group
	std::vector<uint32_t> find_sounds(const std::string& name) const
	{
		if (const std::optional<uint32_t> sound = find_sound(name)) return {*sound};
		std::vector<uint32_t> found;
		const formats::DdfObject* const group = tables.find_object("DbSoundGroup", name);
		const formats::DdfValue* const members = group ? group->value.find("sounds") : nullptr;
		if (!members) return found;
		for (const formats::DdfValue& member : members->items)
		{
			if (const std::optional<uint32_t> sound = find_sound(member.text)) found.push_back(*sound);
		}
		return found;
	}

	void add_sounds(const std::string& name, const sim::EntityType& type, formats::ObjectEntry& object) const
	{
		const auto definition = tables.get_types().find(formats::normalize_entry_name(name));
		const formats::DdfValue* const all = definition == tables.get_types().end() ? nullptr : definition->second.value.find("sounds");
		const auto find_all = [&](std::string_view kind)
		{
			std::vector<uint32_t> found;
			if (!all) return found;
			for (const formats::DdfEntry& entry : all->entries)
			{
				const formats::DdfValue* const entry_kind = entry.value.find("type");
				const formats::DdfValue* const sound = entry.value.find("name");
				if (entry_kind && sound && formats::is_same_name(entry_kind->text, kind)) found.append_range(find_sounds(sound->text));
			}
			return found;
		};
		const auto fill = [](std::array<std::optional<uint32_t>, 2>& target, const std::vector<uint32_t>& found)
		{
			for (std::size_t i = 0; i < target.size() && !found.empty(); i++) target[i] = found[i % found.size()];
		};
		fill(object.selection_sounds, find_all("Select"));
		fill(object.order_sounds, find_all("CmdMove"));
		if (const std::vector<uint32_t> death = find_all("Death"); !death.empty()) object.death_sound = death[object.id % death.size()];
		if (const std::vector<uint32_t> creation = find_all("Create"); !creation.empty() && type.is_building) object.creation_sound = creation[0];
	}

	// what lies and grows around on maps
	void add_scenery()
	{
		struct Deposit
		{
			std::string_view name;
			sim::Resource resource;
			std::string_view title;
		};
		constexpr std::array<Deposit, 4> deposits{{{"ResourceGold", sim::Resource::Gold, "Mine"}, {"ResourceStone", sim::Resource::Wood, "Quarry"}, {"ResourceForest", sim::Resource::Wood, "Lumber"}, {"ResourceFish", sim::Resource::Gold, "Fish"}}};
		for (const auto& [key, definition] : tables.get_types())
		{
			const std::string& name = definition.name;
			if (key.starts_with("root_") || std::ranges::any_of(regions, [&](const RegionInfo& region) { return key.starts_with(formats::normalize_entry_name(region.prefix)); })) continue;
			sim::EntityType type;
			formats::ObjectEntry object{};
			object.name = name;
			object.id = uint32_t(rules.types.size());
			object.scale = 1.0f;
			const float size = std::max(get_property(name, "SizeX"), get_property(name, "SizeY"));
			type.radius = to_fixed(size / 2.0f);
			object.collision_radius = size / 2.0f;
			add_look(name, type, object);
			if (!object.graphics_index) continue;
			std::string title = find_name(name);
			if (const auto deposit = std::ranges::find_if(deposits, [&](const Deposit& other) { return formats::is_same_name(other.name, name); }); deposit != deposits.end())
			{
				type.resource = deposit->resource;
				type.resource_amount = deposit_amount;
				type.max_workers = workers_per_deposit;
				type.size = 2;
				type.is_obstacle = true;
				title = deposit->title;
				if (deposit->name == "ResourceFish") type.medium = sim::Medium::Water;
			}
			else if (is_a(name, "ROOT_tree") || key.starts_with("tree_"))
			{
				type.resource = sim::Resource::Wood;
				type.resource_amount = tree_amount;
				type.max_workers = workers_per_tree;
				type.size = 1;
				type.is_obstacle = true;
				title = "Tree";
			}
			else if (is_a(name, "ROOT_bare_bone_building") || (key.contains("rock") && size >= 1.0f))
			{
				type.size = std::max(uint32_t(std::lround(size)), 1u);
				type.is_obstacle = true;
			}
			// all of them are in the family of nothing, whom nobody attacks
			object.tile_count = type.size;
			object.name_string_id = add_string(std::move(title));
			types.emplace(key, object.id);
			rules.types.push_back(std::move(type));
			data.objects.push_back(std::move(object));
		}
	}

	// the types of a civilization that offer what this row describes
	std::vector<uint32_t> find_producers(const Row& row, uint32_t region) const
	{
		std::set<uint32_t> producers;
		if (const auto host = types.find(formats::normalize_entry_name(get(row, Column::Host))); host != types.end())
		{
			if (rules.types[host->second].is_building) producers.insert(host->second);
			else
			{
				// research is done where its unit comes from
				const auto unit = std::ranges::find(units, host->second, &Unit::type);
				if (unit != units.end() && unit->row && unit->row != &row) return find_producers(*unit->row, region);
			}
		}
		const formats::DdfObject* const group = tables.find_object("UnitTypeAttribute", get(row, Column::HostGroup));
		const formats::DdfValue* const members = group ? group->value.find("UnitTypeFamilies") : nullptr;
		if (members)
		{
			for (const formats::DdfValue& member : members->items)
			{
				const auto type = types.find(formats::normalize_entry_name(member.text));
				if (type != types.end() && rules.types[type->second].is_building && member.text.starts_with(regions[region].prefix)) producers.insert(type->second);
			}
		}
		if (producers.empty()) producers = find_centers(region);
		// a building is offered in all of its forms
		std::set<uint32_t> all;
		for (const uint32_t producer : producers)
		{
			for (const Unit& unit : units)
			{
				if (unit.region == region && data.objects[unit.type].name == data.objects[producer].name) all.insert(unit.type);
			}
		}
		return {all.begin(), all.end()};
	}

	std::set<uint32_t> find_centers(uint32_t region) const { return {types.at(formats::normalize_entry_name(third_towns[region].center))}; }

	std::vector<uint32_t> find_barracks(uint32_t region) const
	{
		std::vector<uint32_t> found;
		for (const Unit& unit : units)
		{
			if (unit.region == region && rules.types[unit.type].is_building && formats::normalize_entry_name(unit.name).contains("barracks")) found.push_back(unit.type);
		}
		return found;
	}

	std::vector<uint32_t> find_all(uint32_t region, auto condition) const
	{
		std::vector<uint32_t> found;
		for (const Unit& unit : units)
		{
			if (unit.region == region && condition(rules.types[unit.type])) found.push_back(unit.type);
		}
		return found;
	}

	sim::Resources find_costs(const Unit& unit) const
	{
		const sim::EntityType& type = rules.types[unit.type];
		const std::string simple = formats::normalize_entry_name(unit.name);
		if (!unit.row) return make_costs(worker_price, 0);
		if (type.is_plane) return simple.contains("fighter") ? make_costs(fighter_price, fighter_price) : make_costs(bomber_price, bomber_price);
		if (simple.contains("warehouse")) return make_costs(warehouse_price, 0);
		if (type.is_house) return make_costs(house_price, 0);
		if (type.is_market) return make_costs(market_price, 0);
		if (type.is_gate) return make_costs(gate_price, 0);
		if (type.gold_per_trip > 0) return make_costs(trader_price, 0);
		if (type.capacity > 0) return make_costs(transport_price, 0);
		const auto definition = tables.get_types().find(formats::normalize_entry_name(unit.name));
		const formats::DdfValue* const costs = definition->second.value.find("cost");
		std::array<uint32_t, 2> amounts{};
		std::size_t count = 0;
		if (costs)
		{
			for (const formats::DdfEntry& entry : costs->entries)
			{
				if (formats::is_same_name(entry.name, "res") && count < amounts.size()) amounts[count++] = parse_count(entry.value.text);
			}
		}
		// for those without a price
		constexpr uint32_t usual_price = 200;
		return amounts[0] + amounts[1] == 0 ? make_costs(usual_price, 0) : make_costs(amounts[0], amounts[1]);
	}

	bool is_useful(const sim::EntityType& type) const
	{
		return type.is_building || type.is_worker || type.damage > 0 || type.converts || !type.powers.empty() || type.gold_per_trip > 0 || type.capacity > 0 || type.hangar_capacity > 0;
	}

	// buildings that neither fight nor offer or collect anything
	bool has_purpose(uint32_t type) const
	{
		const sim::EntityType& rule = rules.types[type];
		if (!rule.is_building) return is_useful(rule);
		const bool collects = std::ranges::any_of(rule.accepts, std::identity());
		if (collects || rule.damage > 0 || rule.is_market || rule.is_house || rule.is_wall || rule.is_gate || rule.hangar_capacity > 0 || !rule.auras.empty()) return true;
		return std::ranges::any_of(units, [&](const Unit& unit) { return unit.row && !rules.types[unit.type].is_building && is_useful(rules.types[unit.type]) && std::ranges::contains(find_producers(*unit.row, unit.region), type); });
	}

	void add_production(std::size_t index)
	{
		const Unit& unit = units[index];
		const sim::EntityType& type = rules.types[unit.type];
		if (!data.objects[unit.type].graphics_index || !has_purpose(unit.type))
		{
			spdlog::debug("{} has no use", unit.name);
			return;
		}
		std::vector<uint32_t> producers;
		if (type.is_building) producers = find_all(unit.region, [](const sim::EntityType& other) { return other.is_worker && other.medium == sim::Medium::Land; });
		else if (!unit.row)
		{
			producers = find_all(unit.region, [](const sim::EntityType& other) { return other.claims_territory; });
		}
		else producers = find_producers(*unit.row, unit.region);
		// The spearmen of the Far East are its builders in the game. Here, whoever has soldiers without a barracks would always win.
		const bool is_usual_soldier = type.damage > 0 && !type.is_building && !type.is_worker && !type.is_unique;
		if (is_usual_soldier && std::ranges::any_of(producers, [&](uint32_t producer) { return rules.types[producer].claims_territory; })) producers = find_barracks(unit.region);
		if (type.is_plane) producers = find_all(unit.region, [](const sim::EntityType& other) { return other.hangar_capacity > 0; });

		// the last form ends for all of them
		std::size_t last = index;
		while (units[last].next) last = *units[last].next;
		const uint32_t end = unit.next ? std::min(std::max(units[*unit.next].first_epoch, unit.first_epoch + 1) - 1, last_epoch) : unit.last_epoch;
		const uint32_t kept_until = units[last].last_epoch;
		sim::Tech tech{.type = unit.type, .costs = find_costs(unit), .first_epoch = unit.first_epoch, .last_epoch = end, .kept_until = kept_until, .producers = producers};
		tech.group = unit.region;
		double seconds = unit.row ? double(get_property(unit.name, "buildTime")) : seconds_per_worker;
		if (type.is_plane) seconds = seconds_per_plane;
		constexpr double usual_seconds = 10.0;
		// some of the Far East are trained so fast that others can't keep up
		constexpr double min_seconds = 7.5;
		tech.ticks = to_ticks(seconds > 0.0 ? std::max(seconds, min_seconds) : usual_seconds);
		formats::TechEntry entry{.name = data.get_text(data.objects[unit.type].name_string_id, unit.name), .object_id = unit.type};
		entry.button_id = add_button(find_word(unit.name, "icon"));
		entry.description_string_id = add_string(unit.row ? find_description(unit.name) : "Gathers resources and builds");
		const uint32_t button_id = entry.button_id;
		const std::string name = entry.name;
		const sim::Resources costs = tech.costs;
		add_tech(std::move(tech), std::move(entry), unit.first_epoch);
		if (!unit.previous) return;

		// buildings and workers are renewed by themselves, others when their player wants it
		sim::Tech upgrade{.costs = costs, .ticks = to_ticks(seconds_to_upgrade), .first_epoch = unit.first_epoch, .last_epoch = end, .kept_until = kept_until, .producers = std::move(producers)};
		upgrade.group = unit.region;
		upgrade.upgrades = {{.old_type = units[*unit.previous].type, .new_type = unit.type}};
		upgrade.is_automatic = type.is_building || type.is_worker || type.gold_per_trip > 0 || type.capacity > 0;
		for (uint32_t& cost : upgrade.costs) cost *= upgrade_price;
		add_tech(std::move(upgrade), {.name = name, .button_id = button_id}, unit.first_epoch);
	}

	// adds what one of the effects does, and describes it; empty if it makes no difference in our game
	std::string add_effect(const formats::DdfEntry& effect, sim::Research& research, uint32_t index) const
	{
		const sim::EntityType& type = rules.types[index];
		const auto get_scale = [&](std::string_view name) { return get_number(effect.value.find(name), 1.0f); };
		const auto get_gain = [](float scale) { return uint32_t(std::lround(std::max(scale - 1.0f, 0.0f) * 100.0f)); };
		sim::Research::Change change;
		if (const auto known = research.types.find(index); known != research.types.end()) change = known->second;
		std::string text;
		if (formats::is_same_name(effect.name, "UpgradeHitPointsByPercentage"))
		{
			const uint32_t gain = get_gain(get_scale("scale"));
			change.hit_points += gain;
			if (gain > 0) text = std::format("+{}% hit points", gain);
		}
		else if (formats::is_same_name(effect.name, "UpgradeResistance") && type.hit_points > 0)
		{
			// against some of the weapons, which are about half of them
			constexpr uint32_t gain = 20;
			change.hit_points += gain;
			text = std::format("+{}% hit points", gain);
		}
		else if (formats::is_same_name(effect.name, "UpgradeLOSByPercentage"))
		{
			const uint32_t gain = get_gain(get_scale("scale"));
			change.sight_range += type.sight_range * sim::Fixed::from_ratio(gain, 100);
			if (gain > 0) text = std::format("+{}% sight", gain);
		}
		else if (formats::is_same_name(effect.name, "UpgradeMoveSpeedByPercentage"))
		{
			const uint32_t gain = get_gain(get_scale("scale"));
			change.speed += type.speed * sim::Fixed::from_ratio(gain, 100);
			if (gain > 0) text = std::format("+{}% speed", gain);
		}
		else if (formats::is_same_name(effect.name, "UpgradeAttackDataByPercentage") && type.damage > 0)
		{
			const formats::DdfValue* const attack = effect.value.find("attackName");
			if (attack && !formats::is_same_name(attack->text, "PrimaryAttack")) return {};
			const uint32_t range_gain = get_gain(get_scale("rangeScale"));
			// attacking more often is as good as attacking harder
			const uint32_t damage_gain = get_gain(get_scale("damageScale") / std::max(get_scale("reloadTimeScale"), 0.1f));
			if (range_gain > 0)
			{
				change.attack_range += type.attack_range * sim::Fixed::from_ratio(range_gain, 100);
				text = std::format("+{}% range", range_gain);
			}
			if (damage_gain > 0)
			{
				change.damage += std::max((type.damage * damage_gain + 50) / 100, 1u);
				text += std::format("{}+{}% damage", text.empty() ? "" : ", ", damage_gain);
			}
		}
		else if (formats::is_same_name(effect.name, "UpgradeCost"))
		{
			const formats::DdfValue* const costs = effect.value.find("cost");
			const auto unit = std::ranges::find(units, index, &Unit::type);
			if (!costs || unit == units.end()) return {};
			uint32_t sum = 0;
			for (const formats::DdfEntry& entry : costs->entries) sum += parse_count(entry.value.text);
			const sim::Resources usual = find_costs(*unit);
			const uint32_t usual_sum = std::ranges::fold_left(usual, 0u, std::plus());
			if (sum == 0 || sum >= usual_sum) return {};
			const uint32_t reduction = 100 - sum * 100 / usual_sum;
			change.cost_reduction += reduction;
			// not the same for all forms of a unit
			constexpr uint32_t step = 5;
			text = std::format("about {}% cheaper", (reduction + step / 2) / step * step);
		}
		if (!text.empty()) research.types[index] = change;
		return text;
	}

	void add_research(uint32_t region)
	{
		for (const Row& row : trees[region])
		{
			if (get(row, Column::Upgrades).empty() || !formats::normalize_entry_name(get(row, Column::Name)).contains("upg_")) continue;
			const formats::DdfObject* const set = tables.find_object("UpgradeSet", get(row, Column::Upgrades));
			const formats::DdfValue* const effects = set ? set->value.find("upgrades") : nullptr;
			if (!effects) continue;
			sim::Research research;
			// whom each effect is for
			std::map<std::string, std::set<std::string>> descriptions;
			for (const formats::DdfEntry& effect : effects->entries)
			{
				const formats::DdfValue* const name = effect.value.find("unitType");
				const auto type = name ? types.find(formats::normalize_entry_name(name->text)) : types.end();
				if (type == types.end()) continue;
				const std::string text = add_effect(effect, research, type->second);
				if (!text.empty()) descriptions[text].insert(data.get_text(data.objects[type->second].name_string_id, ""));
			}
			if (descriptions.empty()) continue;
			const uint32_t epoch = std::clamp(parse_count(get(row, Column::Epoch)), 1u, epoch_count) - 1;
			const uint32_t obsolete_epoch = parse_count(get(row, Column::ObsoleteEpoch));
			sim::Tech tech{.costs = {}, .ticks = to_ticks(seconds_to_research), .first_epoch = epoch, .last_epoch = obsolete_epoch > epoch + 1 ? std::min(obsolete_epoch - 2, last_epoch) : last_epoch, .producers = find_producers(row, region)};
			const std::vector<std::string> costs = split_list(get(row, Column::Costs));
			constexpr uint32_t usual_price = 300;
			const uint32_t price = costs.size() > 1 ? parse_count(costs[1]) : 0;
			tech.costs = make_costs(0, price > 0 ? price : usual_price);
			tech.group = region;
			tech.research = uint32_t(rules.research.size());
			rules.research.push_back(std::move(research));
			std::string title = get_text(get(row, Column::DisplayName));
			constexpr std::string_view needless = "Research ";
			if (title.starts_with(needless)) title.erase(0, needless.size());
			std::string text = (title.empty() ? get(row, Column::Name) : title) + ":";
			for (const auto& [effect, names] : descriptions)
			{
				text += text.ends_with(':') ? " " : "\n";
				std::string list;
				for (const std::string& name : names) list += (list.empty() ? "" : ", ") + name;
				text += std::format("{}: {}", list, effect);
			}
			add_tech(std::move(tech), {.name = get(row, Column::Name), .description_string_id = add_string(std::move(text)), .button_id = add_button(get(row, Column::Icon))}, epoch);
		}
	}

	void add_advances()
	{
		constexpr std::array<uint32_t, epoch_count> usual_points{0, 100, 250, 500, 750};
		std::vector<uint32_t> centers;
		for (uint32_t region = 0; region < regions.size(); region++) centers.append_range(find_all(region, [](const sim::EntityType& type) { return type.claims_territory; }));
		std::ranges::sort(centers);
		for (uint32_t epoch = 1; epoch < epoch_count; epoch++)
		{
			sim::Tech tech{.costs = make_costs(usual_points[epoch] * wood_per_tech_point, usual_points[epoch] * gold_per_tech_point), .ticks = to_ticks(seconds_to_advance), .first_epoch = epoch - 1, .last_epoch = epoch - 1, .producers = centers};
			data.epochs[epoch].advance = {.name = data.get_epoch_name(epoch), .id = 0, .first_epoch = epoch - 1, .last_epoch = epoch - 1, .button_id = add_button(std::format("icon_unit_WST_city_center{}", epoch + 1))};
			entries.emplace_back(epoch, std::nullopt);
			rules.techs.push_back(std::move(tech));
		}
	}

	void add_civilizations()
	{
		for (uint32_t region = 0; region < regions.size(); region++)
		{
			GameCivilization& civilization = civilizations.emplace_back();
			civilization.name = regions[region].name;
			civilization.first_epoch = 0;
			civilization.last_epoch = last_epoch;
			civilization.region = region;
			civilization.bonuses.groups = {region};
			civilization.descriptions.emplace_back(regions[region].description);
			std::set<std::string> names;
			for (const Unit& unit : units)
			{
				if (unit.region == region && unit.row && !rules.types[unit.type].is_building && rules.types[unit.type].is_unique) names.insert(data.get_text(data.objects[unit.type].name_string_id, ""));
			}
			std::string heroes;
			for (const std::string& name : names) heroes += (heroes.empty() ? "Heroes: " : ", ") + name;
			if (!heroes.empty()) civilization.descriptions.push_back(std::move(heroes));
		}
	}

	void add_rest()
	{
		for (const auto& [type, missile] : missiles)
		{
			if (const auto found = types.find(formats::normalize_entry_name(missile)); found != types.end()) data.objects[type].projectile_id = found->second;
		}
		std::vector<bool> targets;
		for (const sim::EntityType& type : rules.types) targets.push_back(type.is_building && !type.is_wall && !type.is_gate && !type.resource);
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
		set(sim::Stat::Damage, 12, 150);
		set(sim::Stat::HitPoints, 12, 150);
		set(sim::Stat::Speed, 10, 100);
		set(sim::Stat::Range, 8, 150);
		rules.improvements.push_back(improvement);
		rules.is_unused.fill(true);
		for (const sim::Resource resource : {sim::Resource::Wood, sim::Resource::Gold}) rules.is_unused[std::size_t(resource)] = false;
		rules.has_research_of_first_epoch = true;
		constexpr uint32_t max_population = 250;
		rules.max_population = max_population;
		rules.population_per_territory = 25;
		rules.carried_amount = 12;
		// what things cost is about twice as much as in the other games
		rules.ticks_per_resource = 10;
	}
};
} // namespace

std::unique_ptr<const SecondGame> load_third_game(std::shared_ptr<const SecondGameModels> tables)
{
	return Builder(std::move(tables)).build();
}
} // namespace app
