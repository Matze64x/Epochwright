#include "app/game_setup.hpp"

#include <algorithm>
#include <set>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>

#include "app/research.hpp"

namespace app
{
namespace
{
constexpr uint32_t hero_morale = 2;
constexpr double wonder_victory_seconds = 900.0;

// A float times a power of two is exact, so this is the same on every machine.
sim::Fixed to_fixed(float value)
{
	return sim::Fixed::from_raw(std::llround(double(value) * double(int64_t(1) << sim::Fixed::fraction_bits)));
}

// our own choice
constexpr uint32_t bombs_per_flight = 10;
constexpr double seconds_per_bomb = 1.0;
constexpr double cells_between_bombs = 0.6;
constexpr double seconds_per_nuclear_bomb = 30.0;
// that of the model, beyond the cells in the table
constexpr uint32_t airport_runway_length = 6;
// about as much as from two citizens, our own choice
constexpr double seconds_per_robotic_food = 0.5;
constexpr std::string_view town_center = "b  Town Center";
constexpr std::string_view settlement_name = "b  Settlement";
constexpr uint32_t town_food = 250;
constexpr std::string_view robotic_farm = "b  Robotic Farm";
constexpr std::string_view space_dock = "b  Space Dock";

// The table doesn't seem to tell, but every kind of unit has its own AI scripts.
sim::Medium get_medium(const formats::ObjectEntry& object)
{
	const std::string_view script_name = object.ai_script_name;
	// Spaceships have some of the scripts of ships, but fly unless the map is in space, see make_setup.
	if (object.name.starts_with("Sp15 - ") || script_name == "Space Fighter") return sim::Medium::Air;
	constexpr std::array<std::string_view, 7> water{"Sea", "Sea Patrolling", "Sea Transport", "Fishing boat", "Aircraft Carrier", "Nuclear Submarine", "Torpedo"};
	constexpr std::array<std::string_view, 8> air{"Air", "Bomber", "Eagle", "helicopter", "helicopter transport", "Nuke Missile", "Projectile", "Anti Matter Storm"};
	if (std::ranges::contains(water, script_name)) return sim::Medium::Water;
	if (std::ranges::contains(air, script_name)) return sim::Medium::Air;
	return sim::Medium::Land;
}

bool is_walkable(const formats::ObjectEntry& object)
{
	return object.name.starts_with("Amb ") || object.name.starts_with("x Flag") || object.name.starts_with("x Flare") || object.name == "x Camera Object" || object.ai_script_name == "farm" || object.name == robotic_farm || object.ai_script_name == "Gate";
}

// Some are only markers, and some are the parts of something that doesn't exist in the game yet.
bool is_usable(const formats::TechEntry& tech, bool is_for_missions)
{
	constexpr std::array<std::string_view, 6> unused_prefixes{"z", "x", "(", "b Foundation", "Scaffolding", "cp ICBM"};
	// even the odd ones may be used there
	if (is_for_missions) return !tech.name.empty() && !tech.name.starts_with("b Foundation") && !tech.name.starts_with("Scaffolding");
	if (tech.is_for_scenarios || tech.name.empty() || std::ranges::any_of(unused_prefixes, [&](std::string_view prefix) { return tech.name.starts_with(prefix); })) return false;
	// The capitol is only there at the start. Women do the same as men.
	return !tech.name.contains("xSP") && !tech.name.contains("Capitol") && tech.name != "Improved Granary" && tech.name != "Naval Mine" && tech.name != "Female Citizen";
}

uint32_t to_ticks(double seconds)
{
	return uint32_t(std::lround(seconds * double(sim::ticks_per_second)));
}

std::vector<sim::Aura> make_auras(const formats::ObjectEntry& object, std::optional<uint32_t> area_effect, sim::Medium medium, const GameData& data)
{
	// where the table leaves it to the game
	constexpr uint32_t medic_healing = 4;
	const sim::Fixed medic_range = sim::Fixed::from_int(4);
	std::vector<sim::Aura> auras;
	if (object.ai_script_name == "Land Healer Patrolling" || object.ai_script_name == "Military Healer Prophet") auras.push_back({.kind = sim::Aura::Kind::Healing, .range = medic_range, .amount = medic_healing});
	if (!area_effect) return auras;
	const auto effect = std::ranges::find_if(data.area_effects, [&](const formats::AreaEffectEntry& entry) { return !entry.name.empty() && entry.number == *area_effect; });
	if (effect == data.area_effects.end() || !effect->kind) return auras;
	sim::Aura aura{.range = to_fixed(effect->range)};
	switch (*effect->kind)
	{
	case formats::AreaEffectKind::Healing:
		aura.kind = sim::Aura::Kind::Healing;
		aura.amount = effect->healing;
		// docks heal ships and airports aircraft
		aura.medium = object.name.contains("Airport") || object.name == space_dock ? sim::Medium::Air : medium;
		break;
	case formats::AreaEffectKind::Morale:
		aura.kind = sim::Aura::Kind::Morale;
		aura.amount = hero_morale;
		break;
	case formats::AreaEffectKind::TownMorale: aura.kind = sim::Aura::Kind::TownMorale; break;
	case formats::AreaEffectKind::UniversityProtection: aura.kind = sim::Aura::Kind::Protection; break;
	case formats::AreaEffectKind::TempleProtection: aura.kind = sim::Aura::Kind::Sanctuary; break;
	}
	auras.push_back(aura);
	return auras;
}

sim::Improvement make_improvement(const formats::UpgradeEntry& upgrade)
{
	sim::Improvement improvement;
	const auto set = [&](std::size_t stat, const formats::UpgradeEntry::Stat& values)
	{
		improvement.gains[stat] = uint32_t(std::lround(values.gain * 100.0f));
		improvement.costs[stat] = uint32_t(std::lround(values.cost * 100.0f));
	};
	set(std::size_t(sim::Stat::Damage), upgrade.attack);
	set(std::size_t(sim::Stat::HitPoints), upgrade.hit_points);
	set(std::size_t(sim::Stat::Speed), upgrade.speed);
	set(std::size_t(sim::Stat::Range), upgrade.range);
	for (std::size_t i = 0; i < upgrade.armor.size(); i++) set(std::size_t(sim::Stat::Armor) + i, upgrade.armor[i]);
	return improvement;
}

sim::EntityType make_type(const formats::ObjectEntry& object)
{
	constexpr sim::Fixed tick_length = sim::Fixed::from_ratio(1, sim::ticks_per_second);
	// the class of an object in dbfamily tells buildings from the rest
	const bool is_building = object.ai_script_name.ends_with("uilding") || object.ai_script_name == "Land Garrison" || object.ai_script_name == "Gate" || object.ai_script_name == "Missile Base CP" || object.name.starts_with("b ") || object.name.starts_with("w ");
	const sim::Fixed speed = is_building ? sim::Fixed() : to_fixed(object.speed) * tick_length;
	const sim::Medium medium = get_medium(object);
	sim::EntityType type{
		.medium = object.name == "b  Dock" || object.name == "b  Navy Yard" || object.ai_script_name == "Stationary Naval Resource" ? sim::Medium::Water : medium,
		.speed = speed,
		.turn_rate = to_fixed(object.turn_rate) * tick_length,
		// buildings have twice the radius that fits their size, so units probably do too
		.radius = to_fixed(object.collision_radius / 2.0f),
		.size = speed == sim::Fixed() ? object.tile_count : 0,
		.is_obstacle = speed == sim::Fixed() && !is_walkable(object),
		.hit_points = object.hit_points,
		.damage = object.weapon_type ? object.attack_damage : 0,
		.attack_range = to_fixed(object.attack_range),
		.splash_radius = to_fixed(object.splash_radius),
		.ticks_between_attacks = to_ticks(object.attack_interval_seconds),
		.weapon = object.weapon_type ? uint32_t(*object.weapon_type) : 0,
		.armor = object.armor,
		.family = object.family_index,
		.attack_class = object.attack_class.value_or(UINT32_MAX),
		.sight_range = to_fixed(object.sight_range),
		.is_building = is_building,
		.is_worker = object.ai_script_name == "Citizen" || object.ai_script_name == "Fishing boat",
		.population = speed > sim::Fixed() ? object.population : 0,
		// heroes
		.is_unique = object.name.starts_with("h ") || object.name.starts_with("h1 ") || object.name.starts_with("h2 "),
		.improvement = object.upgrade_index,
		.auras = {},
		.converts = object.ai_script_name == "Land Priest" || object.ai_script_name == "Building Priest",
		.is_house = object.name == "b  House",
		.is_gate = object.ai_script_name == "Gate",
		.is_wall = object.name.starts_with("b  Wall - "),
		.capacity = object.ai_script_name == "Sea Transport" || object.ai_script_name == "helicopter transport" ? object.capacity : 0,
		.is_wonder = object.name.starts_with("w "),
		.is_market = object.name == "b  Market (CP)",
		.ticks_per_food = object.name == robotic_farm ? to_ticks(seconds_per_robotic_food) : 0
	};
	if (object.accepts_all_resources) type.accepts.fill(true);
	else if (object.resource_type)
	{
		// both are in the order food, wood, stone, gold and iron
		const sim::Resource resource = sim::Resource(uint32_t(*object.resource_type) - uint32_t(formats::ResourceType::Food));
		if (object.resource_amount > 0.0f)
		{
			type.resource = resource;
			// farms never run out
			type.resource_amount = is_building ? 0 : uint32_t(object.resource_amount);
		}
		else type.accepts[std::size_t(resource)] = true;
	}
	// trees have the amount only in the scenarios
	if (object.name.starts_with("Tree "))
	{
		type.resource = sim::Resource::Wood;
		type.resource_amount = 400;
	}
	// birds are only for the eye
	if (medium == sim::Medium::Air) type.resource.reset();
	type.is_animal = speed > sim::Fixed() && type.resource && medium == sim::Medium::Land;
	// farms never run out, so more would make them too good
	if (is_building && type.resource) type.max_workers = 1;
	if (object.flight_seconds > 0 && (object.ai_script_name == "Air" || object.ai_script_name == "Bomber" || object.ai_script_name == "Space Fighter"))
	{
		type.is_plane = true;
		type.flight_ticks = to_ticks(object.flight_seconds);
	}
	if (object.ai_script_name == "Bomber" && type.damage > 0)
	{
		const bool is_nuclear = object.name.contains("BomberNuc");
		type.ammunition = is_nuclear ? 1 : bombs_per_flight;
		type.ticks_to_rearm = to_ticks(is_nuclear ? seconds_per_nuclear_bomb : seconds_per_bomb);
		// in a line along its way
		if (!is_nuclear) type.ticks_between_attacks = std::max(to_ticks(cells_between_bombs / std::max(double(object.speed), 0.1)), 1u);
	}
	if (object.ai_script_name == "Airport" || object.ai_script_name == "Aircraft Carrier") type.hangar_capacity = object.capacity;
	if (object.ai_script_name == "Airport")
	{
		type.runway_length = airport_runway_length;
	}
	// what grows or lies around can't be attacked
	if (!is_building && speed == sim::Fixed()) type.hit_points = 0;
	return type;
}

// of the middle of each cell
std::vector<sim::Fixed> make_heights(const formats::TerrainMap& map)
{
	std::vector<sim::Fixed> heights;
	for (uint32_t y = 0; y < map.size; y++)
	{
		for (uint32_t x = 0; x < map.size; x++)
		{
			const sim::Fixed sum = to_fixed(map.get_corner_height(x, y)) + to_fixed(map.get_corner_height(x + 1, y)) + to_fixed(map.get_corner_height(x, y + 1)) + to_fixed(map.get_corner_height(x + 1, y + 1));
			heights.push_back(sum * sim::Fixed::from_ratio(1, 4));
		}
	}
	return heights;
}

// Space takes the place of the water, and spaceships that of ships.
void use_space(sim::Rules& rules, const std::vector<uint32_t>& spaceships)
{
	for (const uint32_t type : spaceships)
	{
		rules.types[type].medium = sim::Medium::Water;
		for (sim::Aura& aura : rules.types[type].auras) aura.medium = sim::Medium::Water;
	}
	for (sim::Tech& tech : rules.techs)
	{
		const bool is_for_water = tech.type && rules.types[*tech.type].medium == sim::Medium::Water && !std::ranges::contains(spaceships, *tech.type);
		// never
		if (is_for_water) tech.first_epoch = UINT32_MAX;
	}
}

// The terrain of a cell depends on the height of its middle.
std::vector<sim::Terrain> make_terrain(const formats::TerrainMap& map)
{
	std::vector<sim::Terrain> terrain;
	for (uint32_t y = 0; y < map.size; y++)
	{
		for (uint32_t x = 0; x < map.size; x++)
		{
			const sim::Fixed height = to_fixed(map.get_corner_height(x, y)) + to_fixed(map.get_corner_height(x + 1, y)) + to_fixed(map.get_corner_height(x, y + 1)) + to_fixed(map.get_corner_height(x + 1, y + 1));
			const bool is_blocked = !map.blocked_cells.empty() && map.blocked_cells[std::size_t(y) * map.size + x];
			if (map.get_terrain_index(x, y) == formats::TerrainMap::no_terrain || is_blocked) terrain.push_back(sim::Terrain::None);
			else terrain.push_back(height < sim::Fixed() || (!map.is_upright && map.get_terrain_index(x, y) == space_terrain) ? sim::Terrain::Water : sim::Terrain::Land);
		}
	}
	return terrain;
}
} // namespace

const std::array<StartingResources, 3> starting_resources{{
	{"Standard - Low", {500, 400, 0, 630, 0}},
	{"Standard - High", {800, 750, 100, 800, 100}},
	{"Deathmatch", {15000, 15000, 10000, 5000, 10000}}
}};

const std::array<StartingResources, 3> second_starting_resources{{
	{"Low", {400, 400, 400, 400, 200, 200, 200, 200, 200}},
	{"High", {800, 800, 800, 800, 400, 400, 400, 400, 400}},
	{"Deathmatch", {15000, 15000, 10000, 10000, 7500, 7500, 7500, 7500, 7500}}
}};

GameRules::GameRules(sim::Rules rules, std::vector<const formats::TechEntry*> techs, std::map<uint32_t, uint32_t> predecessors, std::vector<GameCivilization> civilizations) : rules(std::move(rules)), techs(std::move(techs)), predecessors(std::move(predecessors)), civilizations(std::move(civilizations))
{
	// their objects are numbered in order
	for (uint32_t i = 0; i < this->rules.types.size(); i++) types_by_object_id.emplace(i, i);
}

GameRules::GameRules(const GameData& data, bool is_for_missions)
{
	for (uint32_t epoch = 0; epoch < data.epochs.size(); epoch++) epochs_by_tech_number.emplace(data.epochs[epoch].advance.id, epoch);
	for (const formats::ObjectEntry& object : data.objects)
	{
		if ((object.name.starts_with("Sp15 - ") && object.ai_script_name != "Space Fighter") || object.name == space_dock) spaceships.push_back(uint32_t(rules.types.size()));
		types_by_object_id.emplace(object.id, uint32_t(rules.types.size()));
		sim::EntityType type = make_type(object);
		type.auras = make_auras(object, object.area_effect, type.medium, data);
		const std::string_view family = object.family_index < data.families.size() ? std::string_view(data.families[object.family_index].name) : std::string_view();
		const auto is_a = [&](std::string_view kind) { return family.starts_with(kind); };
		type.fires_on_the_move = type.speed > sim::Fixed() && !type.is_worker && (is_a("Tank") || is_a("Mech") || is_a("Ship") || is_a("Battleship") || is_a("Submarine") || is_a("Helicopter") || object.name.contains("AA Tank") || object.name.contains("AA - Tank"));
		if (type.improvement && *type.improvement >= data.upgrades.size()) type.improvement.reset();
		rules.types.push_back(std::move(type));
	}
	for (std::size_t i = 0; i < data.objects.size(); i++)
	{
		if (!data.objects[i].projectile_id || rules.types[i].converts) continue;
		const auto projectile = types_by_object_id.find(*data.objects[i].projectile_id);
		if (projectile == types_by_object_id.end()) continue;
		// the table's speeds are per tick or so; this looks right
		constexpr sim::Fixed cells_per_tick = sim::Fixed::from_ratio(9, sim::ticks_per_second);
		rules.types[i].shot_speed = std::max(to_fixed(data.objects[projectile->second].speed), sim::Fixed::from_ratio(1, 2)) * cells_per_tick;
	}
	set_skills(data);
	set_unit_powers(data, is_for_missions);
	for (const formats::UpgradeEntry& upgrade : data.upgrades) rules.improvements.push_back(make_improvement(upgrade));
	rules.ticks_to_wonder_victory = to_ticks(wonder_victory_seconds);
	for (const formats::FamilyEntry& family : data.families) rules.family_percentages.emplace_back(family.damage_percentages.begin(), family.damage_percentages.end());
	for (std::size_t i = 0; i < std::min(data.weapon_types.size(), rules.weapon_percentages.size()); i++) rules.weapon_percentages[i] = data.weapon_types[i].damage_percentages;

	const auto add_tech = [&](const formats::TechEntry& entry, std::optional<uint32_t> type, uint32_t first_epoch, uint32_t last_epoch)
	{
		sim::Tech tech{
			.type = type,
			.costs = {entry.costs.food, entry.costs.wood, entry.costs.stone, entry.costs.gold, entry.costs.iron},
			.ticks = to_ticks(double(entry.duration_ms) / 1000.0),
			.first_epoch = first_epoch,
			.last_epoch = last_epoch,
			.producers = {}
		};
		for (const uint32_t producer : entry.producer_ids)
		{
			if (const auto producer_type = types_by_object_id.find(producer); producer_type != types_by_object_id.end()) tech.producers.push_back(producer_type->second);
		}
		if (tech.producers.empty()) return;
		// The original turns a settlement into one when five citizens move in, so this is what they cost.
		if (entry.name == town_center) tech.costs[std::size_t(sim::Resource::Food)] += town_food;
		rules.techs.push_back(std::move(tech));
		techs.push_back(&entry);
	};
	for (uint32_t epoch = 0; epoch < data.epochs.size(); epoch++)
	{
		for (const formats::TechEntry& entry : data.epochs[epoch].techs)
		{
			if (!is_usable(entry, is_for_missions) || !entry.object_id) continue;
			const auto type = types_by_object_id.find(*entry.object_id);
			if (type == types_by_object_id.end()) continue;
			const sim::EntityType& created = rules.types[type->second];
			// add_gates() makes those
			if (created.is_gate) continue;
			// what can't do anything yet
			if (!is_for_missions && !created.is_building && !created.is_worker && created.damage == 0 && !created.converts && created.capacity == 0 && created.hangar_capacity == 0 && created.auras.empty() && created.powers.empty() && created.skills.ability == sim::Ability::None) continue;
			add_tech(entry, type->second, entry.first_epoch, entry.last_epoch);
		}
		if (epoch == 0) continue;
		add_tech(data.epochs[epoch].advance, std::nullopt, epoch - 1, epoch - 1);
		if (rules.techs.empty() || rules.techs.back().type) continue;
		// the tech tree doesn't say where
		std::vector<uint32_t>& producers = rules.techs.back().producers;
		for (uint32_t i = 0; i < rules.types.size(); i++)
		{
			if (rules.types[i].is_building && std::ranges::all_of(rules.types[i].accepts, std::identity()) && !std::ranges::contains(producers, i)) producers.push_back(i);
		}
	}
	add_gates(data, is_for_missions);
	add_upgrades(data, is_for_missions);
	set_powers(data);
	replace_old_versions(data);
	// missions may ask for them
	if (!is_for_missions) remove_useless_buildings();
	add_training_improvements();
	civilizations = make_civilizations(data, rules);
	if (!is_for_missions) return;
	const auto find_type = [&](std::string_view name) { return uint32_t(std::ranges::find(data.objects, name, &formats::ObjectEntry::name) - data.objects.begin()); };
	const uint32_t capitol = find_type("b  Capitol");
	const auto center = std::ranges::find(rules.techs, std::optional(find_type(town_center)), &sim::Tech::type);
	if (capitol < data.objects.size() && center != rules.techs.end())
	{
		sim::Resources costs = center->costs;
		costs[std::size_t(sim::Resource::Food)] -= town_food;
		rules.capitol = {.type = capitol, .replaced_type = *center->type, .costs = costs};
	}
	for (uint32_t i = 0; i < techs.size(); i++)
	{
		const bool is_gate = rules.techs[i].type && rules.types[*rules.techs[i].type].is_gate;
		const bool is_for_script = rules.techs[i].research && script_research.contains(*rules.techs[i].research);
		if (is_for_script || !is_useful(i) || (!is_gate && !is_usable(*techs[i], false) && techs[i]->object_id)) mission_techs.insert(i);
	}
}

namespace
{
// Energy, duration, victims and most distances are those of the game's table. How much harm is done and how often is our own choice, close to what the table seems to say.
std::optional<sim::Power> make_power(const formats::CalamityEntry& entry, const GameData& data)
{
	using Kind = sim::Power::Kind;
	constexpr sim::Fixed tick_length = sim::Fixed::from_ratio(1, sim::ticks_per_second);
	sim::Power power{
		.energy = entry.energy,
		.radius = to_fixed(entry.radius),
		.ticks = to_ticks(double(entry.duration_ms) / 1000.0)
	};
	const auto set_victims = [&]
	{
		power.victims.assign(data.objects.size(), false);
		for (const uint32_t type : find_types_in_set(data, entry.victims)) power.victims[type] = true;
	};
	const auto set_harm = [&](Kind kind, double seconds, uint32_t damage)
	{
		power.kind = kind;
		power.interval = to_ticks(seconds);
		power.damage = damage;
	};
	switch (entry.number)
	{
	case 3:
		set_harm(Kind::Earthquake, 0.7, 30);
		power.radius = sim::Fixed::from_int(5);
		power.ticks = to_ticks(20.0);
		set_victims();
		return power;
	case 4:
		set_harm(Kind::Hurricane, 1.0, 60);
		power.radius = sim::Fixed::from_int(3);
		power.speed = sim::Fixed::from_ratio(1, 2) * tick_length;
		set_victims();
		return power;
	case 7:
		set_harm(Kind::Plague, 3.0, 6);
		power.radius = sim::Fixed::from_int(2);
		power.ticks = to_ticks(60.0);
		power.spread_radius = to_fixed(entry.radius) + sim::Fixed::from_ratio(1, 2);
		power.spread_chance = uint32_t(std::lround(entry.spread_chance * 100.0f));
		set_victims();
		return power;
	case 8:
		set_harm(Kind::Malaria, 1.0, 8);
		power.radius = sim::Fixed::from_ratio(5, 2);
		power.ticks = to_ticks(20.0);
		set_victims();
		return power;
	case 9:
		set_harm(Kind::Volcano, 0.4, 60);
		power.radius = sim::Fixed::from_int(6);
		power.ticks = to_ticks(20.0);
		power.victims.assign(data.objects.size(), true);
		return power;
	case 10:
		set_harm(Kind::Firestorm, 4.0, 50);
		set_victims();
		return power;
	case 13:
		power.kind = Kind::Shield;
		power.radius = to_fixed(entry.range);
		return power;
	case 15:
		power.kind = Kind::TimeWarp;
		power.radius = sim::Fixed::from_int(4);
		power.ticks = to_ticks(20.0);
		return power;
	case 16:
		power.kind = Kind::Teleport;
		power.range = to_fixed(entry.range);
		return power;
	case 18:
		set_harm(Kind::AntiMatterStorm, 1.0, 60);
		power.radius = sim::Fixed::from_int(3);
		power.ticks = to_ticks(30.0);
		power.speed = tick_length;
		set_victims();
		return power;
	case 19:
		set_harm(Kind::NanoVirus, 3.0, 60);
		power.radius = sim::Fixed::from_int(2);
		power.ticks = to_ticks(21.0);
		power.spread_radius = to_fixed(entry.radius) + sim::Fixed::from_ratio(1, 2);
		power.spread_chance = uint32_t(std::lround(entry.spread_chance * 100.0f));
		set_victims();
		return power;
	case 20:
	case 21:
	case 22:
	case 34:
		power.kind = Kind::BattleCry;
		power.radius = to_fixed(entry.range);
		return power;
	case 32:
		set_harm(Kind::MeteorStorm, 0.7, 60);
		power.victims.assign(data.objects.size(), true);
		return power;
	default: return std::nullopt;
	}
}
} // namespace

void GameRules::set_unit_powers(const GameData& data, bool is_for_missions)
{
	// how far those go that only fight hand to hand
	constexpr sim::Fixed min_range = sim::Fixed::from_int(6);
	for (const formats::TechEpoch& epoch : data.epochs)
	{
		for (const formats::TechEntry& entry : epoch.techs)
		{
			if (!entry.power || (entry.is_for_scenarios && !is_for_missions)) continue;
			const auto calamity = std::ranges::find_if(data.calamities, [&](const formats::CalamityEntry& other) { return !other.name.empty() && other.number == *entry.power; });
			if (calamity == data.calamities.end()) continue;
			std::optional<sim::Power> power = make_power(*calamity, data);
			if (!power) continue;
			if (power->range == sim::Fixed()) power->range = min_range;
			for (std::size_t i = 0; i < data.objects.size(); i++)
			{
				if (!std::ranges::contains(entry.producer_ids, data.objects[i].id) || data.objects[i].name.empty() || data.objects[i].max_energy == 0) continue;
				sim::EntityType& type = rules.types[i];
				type.powers.push_back(uint32_t(rules.powers.size()));
				type.max_energy = data.objects[i].max_energy;
				type.energy_per_tick = uint32_t(std::lround(data.objects[i].energy_per_second * float(sim::energy_unit) / float(sim::ticks_per_second)));
			}
			rules.powers.push_back(std::move(*power));
			powers.push_back(&entry);
		}
	}
}

void GameRules::set_skills(const GameData& data)
{
	// our own choice, as is what the bombs do
	constexpr uint32_t soldiers_per_flight = 8;
	constexpr double seconds_to_load = 60.0;
	// the table has this number, but doesn't tell what it is
	constexpr sim::Fixed teleport_range = sim::Fixed::from_int(99);
	const auto find_type = [&](std::string_view name) -> std::optional<uint32_t>
	{
		const auto object = std::ranges::find(data.objects, name, &formats::ObjectEntry::name);
		return object == data.objects.end() ? std::nullopt : std::optional(uint32_t(object - data.objects.begin()));
	};
	for (std::size_t i = 0; i < data.objects.size(); i++)
	{
		sim::Skills& skills = rules.types[i].skills;
		skills.recruits_defeated = data.objects[i].name.ends_with("(Crusader)");
		skills.sets_on_fire = data.objects[i].name.ends_with("(Flaming)");
	}
	if (const std::optional<uint32_t> ninja = find_type("Inf15 - Cyber Ninja")) rules.types[*ninja].skills.disables_buildings = true;
	if (const std::optional<uint32_t> emissary = find_type("Emissary")) rules.types[*emissary].skills.is_cloaked = true;
	const std::optional<uint32_t> commando = find_type("Inf10 - SAS Explosive Expert");
	if (const std::optional<uint32_t> bomb = find_type("Bomb for SAS Explosive Expert"); commando && bomb) rules.types[*commando].skills = {.ability = sim::Ability::PlantBomb, .ability_type = *bomb};
	const std::optional<uint32_t> base = find_type("cp Missile Base");
	if (const std::optional<uint32_t> missile = find_type("cp ICBM"); base && missile)
	{
		// the table has the missile's damage at the base, which would shoot like a tower
		sim::EntityType& type = rules.types[*missile];
		type.damage = std::exchange(rules.types[*base].damage, 0);
		type.splash_radius = std::exchange(rules.types[*base].splash_radius, sim::Fixed());
		type.weapon = rules.types[*base].weapon;
		type.attack_class = rules.types[*base].attack_class;
		sim::Skills& skills = rules.types[*base].skills;
		skills = {.ability = sim::Ability::LaunchMissile, .ability_type = *missile};
		const auto find_costs = [&]
		{
			for (const formats::TechEpoch& epoch : data.epochs)
			{
				const auto entry = std::ranges::find(epoch.techs, std::optional(data.objects[*missile].id), &formats::TechEntry::object_id);
				if (entry != epoch.techs.end()) skills.ability_costs = {entry->costs.food, entry->costs.wood, entry->costs.stone, entry->costs.gold, entry->costs.iron};
			}
		};
		find_costs();
	}
	if (const std::optional<uint32_t> teleporter = find_type("b  Teleporter")) rules.types[*teleporter].skills = {.ability = sim::Ability::Teleport, .teleported_units = data.objects[*teleporter].capacity, .teleport_range = teleport_range};
	const std::optional<uint32_t> soldier = find_type("Inf10 - Doughboy");
	if (const std::optional<uint32_t> plane = find_type("a Paratrooper Plane"); plane && soldier && data.objects[*plane].flight_seconds > 0)
	{
		sim::EntityType& type = rules.types[*plane];
		type.medium = sim::Medium::Air;
		type.is_plane = true;
		type.flight_ticks = to_ticks(data.objects[*plane].flight_seconds);
		type.ammunition = soldiers_per_flight;
		type.ticks_to_rearm = to_ticks(seconds_to_load / soldiers_per_flight);
		type.skills = {.ability = sim::Ability::DropTroops, .ability_type = *soldier};
	}
}

// What needs the tech of a power is only for the civilizations that have it, and what that replaces is for all others.
void GameRules::set_powers(const GameData& data)
{
	for (const formats::PowerEntry& power : data.powers)
	{
		if (!power.tech_id) continue;
		const uint32_t number = power.bonus - uint32_t(formats::original_bonus_count);
		std::set<uint32_t> old_types;
		std::set<uint32_t> new_types;
		for (const formats::TechEpoch& epoch : data.epochs)
		{
			const auto entry = std::ranges::find(epoch.techs, *power.tech_id, &formats::TechEntry::id);
			if (entry == epoch.techs.end() || !entry->event_index) continue;
			const auto event = std::ranges::find(data.events, *entry->event_index, &formats::EventEntry::index);
			if (event == data.events.end()) continue;
			for (const formats::EffectEntry& effect : data.effects)
			{
				if (effect.kind != formats::EffectKind::Replacement || !std::ranges::contains(event->effects, effect.number)) continue;
				const auto old_type = types_by_object_id.find(effect.object_id);
				const auto new_type = types_by_object_id.find(effect.value);
				if (old_type == types_by_object_id.end() || new_type == types_by_object_id.end()) continue;
				old_types.insert(old_type->second);
				new_types.insert(new_type->second);
			}
		}
		for (std::size_t i = 0; i < rules.techs.size(); i++)
		{
			sim::Tech& tech = rules.techs[i];
			const auto creates = [&](const std::set<uint32_t>& types) { return (tech.type && types.contains(*tech.type)) || std::ranges::any_of(tech.upgrades, [&](const sim::Upgrade& upgrade) { return types.contains(upgrade.new_type); }); };
			if (techs[i]->required_id == power.tech_id || creates(new_types)) tech.power = number;
			else if (creates(old_types)) tech.replacing_power = number;
		}
	}
}

// Everything that trains units or researches a lot can learn to do it faster.
void GameRules::add_training_improvements()
{
	constexpr uint32_t gain = 15;
	constexpr uint32_t cost = 50;
	constexpr std::ptrdiff_t min_research_count = 8;
	const auto is_worth_it = [&](uint32_t producer)
	{
		std::ptrdiff_t research_count = 0;
		for (const sim::Tech& tech : rules.techs)
		{
			if (tech.advances_epoch() || !std::ranges::contains(tech.producers, producer)) continue;
			if (tech.type && !rules.types[*tech.type].is_building) return true;
			research_count++;
		}
		return research_count >= min_research_count;
	};
	std::optional<uint32_t> settlement;
	for (const sim::Tech& tech : rules.techs)
	{
		if (tech.type && techs[std::size_t(&tech - rules.techs.data())]->name == settlement_name) settlement = tech.type;
	}
	// by the improvement that they had
	std::map<std::optional<uint32_t>, uint32_t> new_improvements;
	for (uint32_t i = 0; i < rules.types.size(); i++)
	{
		sim::EntityType& type = rules.types[i];
		if (type.is_worker || !is_worth_it(i)) continue;
		const auto [improvement, is_new] = new_improvements.try_emplace(type.improvement, uint32_t(rules.improvements.size()));
		if (is_new)
		{
			sim::Improvement added = type.improvement ? rules.improvements[*type.improvement] : sim::Improvement();
			added.gains[std::size_t(sim::Stat::Training)] = gain;
			added.costs[std::size_t(sim::Stat::Training)] = cost;
			rules.improvements.push_back(added);
		}
		type.improvement = improvement->second;
		// the capitol can't be built, so this costs as much as for a settlement
		if (settlement && std::ranges::none_of(rules.techs, [&](const sim::Tech& tech) { return tech.type == i; })) type.priced_type = settlement;
	}
}

// An upgrade's event tells what it replaces with what, and that of research what it changes.
void GameRules::add_upgrades(const GameData& data, bool is_for_missions)
{
	const auto find_type = [&](uint32_t object_id) -> std::optional<uint32_t>
	{
		const auto type = types_by_object_id.find(object_id);
		if (type == types_by_object_id.end() || !std::ranges::contains(rules.techs, std::optional(type->second), &sim::Tech::type)) return std::nullopt;
		return type->second;
	};
	std::set<uint32_t> new_types;
	// by the number of the entry
	std::map<uint32_t, uint32_t> research_numbers;
	std::vector<std::pair<uint32_t, uint32_t>> requirements;
	for (const formats::TechEpoch& epoch : data.epochs)
	{
		for (const formats::TechEntry& entry : epoch.techs)
		{
			if (entry.object_id || entry.name.empty()) continue;
			const auto event = std::ranges::find(data.events, entry.event_index, [](const formats::EventEntry& other) { return std::optional(other.index); });
			const bool has_event = entry.event_index && event != data.events.end();
			// some do nothing themselves, but scripts wait for them
			const bool is_for_script = is_for_missions && (!has_event || entry.is_for_scenarios);
			if (!is_for_script && (!has_event || entry.is_for_scenarios)) continue;
			sim::Tech tech{
				.type = std::nullopt,
				.costs = {entry.costs.food, entry.costs.wood, entry.costs.stone, entry.costs.gold, entry.costs.iron},
				.ticks = to_ticks(double(entry.duration_ms) / 1000.0),
				.first_epoch = entry.first_epoch,
				.last_epoch = entry.last_epoch,
				.producers = {}
			};
			// the only one is unused
			if (std::ranges::all_of(tech.costs, [](uint32_t cost) { return cost == 0; })) continue;
			for (const uint32_t number : is_for_script ? std::vector<uint32_t>() : event->effects)
			{
				const auto effect = std::ranges::find(data.effects, number, &formats::EffectEntry::number);
				if (effect == data.effects.end() || effect->kind != formats::EffectKind::Replacement) continue;
				const std::optional<uint32_t> old_type = find_type(effect->object_id);
				const std::optional<uint32_t> new_type = find_type(effect->value);
				if (old_type && new_type && rules.types[*old_type].size == rules.types[*new_type].size && new_types.insert(*new_type).second) tech.upgrades.push_back({.old_type = *old_type, .new_type = *new_type});
			}
			for (const uint32_t producer : entry.producer_ids)
			{
				if (const auto type = types_by_object_id.find(producer); type != types_by_object_id.end()) tech.producers.push_back(type->second);
			}
			if (tech.producers.empty()) continue;
			if (is_for_script)
			{
				tech.research = uint32_t(rules.research.size());
				script_research.insert(*tech.research);
				rules.research.emplace_back();
			}
			else if (tech.upgrades.empty())
			{
				if (!is_usable(entry, false)) continue;
				const auto make_type_auras = [&](uint32_t area_effect, uint32_t type) { return make_auras(data.objects[type], area_effect, rules.types[type].medium, data); };
				std::optional<sim::Research> research = make_research(data, rules, *event, make_type_auras);
				if (!research) continue;
				tech.research = uint32_t(rules.research.size());
				research_numbers.emplace(entry.id, *tech.research);
				if (entry.required_id) requirements.emplace_back(*tech.research, *entry.required_id);
				rules.research.push_back(*std::move(research));
			}
			rules.techs.push_back(std::move(tech));
			techs.push_back(&entry);
		}
	}
	for (const auto& [research, required_id] : requirements)
	{
		if (const auto required = research_numbers.find(required_id); required != research_numbers.end()) rules.research[research].requirement = required->second;
	}
}

// For what is replaced without an upgrade: only the newest building can be built, and units get one.
void GameRules::replace_old_versions(const GameData& data)
{
	const auto replace = [&](std::size_t old_tech, std::size_t new_tech)
	{
		sim::Tech& tech = rules.techs[old_tech];
		const uint32_t first_epoch = rules.techs[new_tech].first_epoch;
		if (first_epoch > tech.first_epoch) tech.last_epoch = std::min(tech.last_epoch, first_epoch - 1);
	};
	const auto find_tech = [&](uint32_t object_id) -> std::optional<std::size_t>
	{
		const auto type = types_by_object_id.find(object_id);
		if (type == types_by_object_id.end()) return std::nullopt;
		const auto tech = std::ranges::find(rules.techs, std::optional(type->second), &sim::Tech::type);
		return tech == rules.techs.end() ? std::nullopt : std::optional(std::size_t(tech - rules.techs.begin()));
	};
	for (const sim::Tech& tech : rules.techs)
	{
		for (const sim::Upgrade& upgrade : tech.upgrades) predecessors.emplace(upgrade.new_type, upgrade.old_type);
	}
	for (const formats::EffectEntry& effect : data.effects)
	{
		if (effect.kind != formats::EffectKind::Replacement) continue;
		const std::optional<std::size_t> old_tech = find_tech(effect.object_id);
		const std::optional<std::size_t> new_tech = find_tech(effect.value);
		const auto is_upgrade = [&](const sim::Upgrade& upgrade) { return new_tech && upgrade.new_type == rules.techs[*new_tech].type; };
		if (std::ranges::any_of(rules.techs, [&](const sim::Tech& tech) { return std::ranges::any_of(tech.upgrades, is_upgrade); })) continue;
		if (!old_tech || !new_tech) continue;
		// a power does it from the start
		if (rules.techs[*new_tech].power && rules.techs[*old_tech].replacing_power == rules.techs[*new_tech].power) continue;
		const uint32_t old_type = *rules.techs[*old_tech].type;
		const uint32_t new_type = *rules.techs[*new_tech].type;
		if (!predecessors.emplace(new_type, old_type).second) continue;
		if (rules.types[new_type].is_building)
		{
			replace(*old_tech, *new_tech);
			continue;
		}
		// about what the others cost
		constexpr double seconds_to_upgrade = 60.0;
		sim::Tech upgrade = rules.techs[*new_tech];
		upgrade.type.reset();
		upgrade.ticks = to_ticks(seconds_to_upgrade);
		upgrade.upgrades = {{.old_type = old_type, .new_type = new_type}};
		rules.techs.push_back(std::move(upgrade));
		techs.push_back(techs[*new_tech]);
	}
	// The last epoch of whatever a unit can become. Cavalry has no successor in later epochs, for example, so it isn't there anymore.
	const auto get_end_of_line = [&](uint32_t first_type)
	{
		uint32_t end = 0;
		std::set<uint32_t> visited;
		std::vector<uint32_t> line{first_type};
		while (!line.empty())
		{
			const uint32_t type = line.back();
			line.pop_back();
			if (rules.types[type].is_building || !visited.insert(type).second) continue;
			for (const sim::Tech& tech : rules.techs)
			{
				if (tech.type == type) end = std::max(end, tech.last_epoch);
			}
			for (const auto& [new_type, old_type] : predecessors)
			{
				if (old_type == type) line.push_back(new_type);
			}
		}
		return end;
	};
	// they are only upgraded by the player, however late
	for (sim::Tech& tech : rules.techs)
	{
		if (tech.type) tech.kept_until = get_end_of_line(*tech.type);
		for (const sim::Upgrade& upgrade : tech.upgrades) tech.kept_until = std::max(tech.kept_until, get_end_of_line(upgrade.new_type));
	}
}

std::size_t GameRules::get_place(uint32_t tech) const
{
	if (!rules.techs[tech].type) return tech;
	uint32_t type = *rules.techs[tech].type;
	std::set<uint32_t> visited;
	for (auto previous = predecessors.find(type); previous != predecessors.end() && visited.insert(type).second; previous = predecessors.find(type)) type = previous->second;
	const auto first = std::ranges::find(rules.techs, std::optional(type), &sim::Tech::type);
	return first == rules.techs.end() ? tech : std::size_t(first - rules.techs.begin());
}

// The original makes them out of walls, so they aren't in the tech tree. Here, they are built like the walls of their epoch.
void GameRules::add_gates(const GameData& data, bool is_for_missions)
{
	constexpr std::string_view wall_prefix = "b  Wall - ";
	constexpr uint32_t gate_cost_factor = 5;
	for (std::size_t i = 0; i < techs.size(); i++)
	{
		if (!rules.techs[i].type || !data.objects[*rules.techs[i].type].name.starts_with(wall_prefix)) continue;
		const std::string gate_name = "b  Gate - " + data.objects[*rules.techs[i].type].name.substr(wall_prefix.size());
		const auto gate = std::ranges::find(data.objects, gate_name, &formats::ObjectEntry::name);
		if (gate == data.objects.end()) continue;
		sim::Tech tech = rules.techs[i];
		tech.type = uint32_t(gate - data.objects.begin());
		for (uint32_t& cost : tech.costs) cost *= gate_cost_factor;
		rules.techs.insert(rules.techs.begin() + std::ptrdiff_t(i) + 1, std::move(tech));
		const formats::TechEntry* gate_entry = techs[i];
		// in missions, they can be there without the walls
		for (const formats::TechEpoch& epoch : data.epochs)
		{
			const auto entry = std::ranges::find(epoch.techs, std::optional(gate->id), &formats::TechEntry::object_id);
			if (is_for_missions && entry != epoch.techs.end()) gate_entry = &*entry;
		}
		techs.insert(techs.begin() + std::ptrdiff_t(i) + 1, gate_entry);
		i++;
	}
}

// Many buildings only have effects that don't exist yet.
bool GameRules::is_useful(uint32_t index) const
{
	const sim::Tech& tech = rules.techs[index];
	if (!tech.type || techs[index]->name.contains("Wall")) return true;
	const sim::EntityType& type = rules.types[*tech.type];
	if (!type.is_building || type.is_gate || type.damage > 0 || type.resource || type.is_house || type.is_wonder || type.is_market || type.ticks_per_food > 0 || type.converts || type.skills.ability != sim::Ability::None || !type.auras.empty() || std::ranges::contains(type.accepts, true)) return true;
	return std::ranges::any_of(rules.techs, [&](const sim::Tech& other) { return std::ranges::contains(other.producers, *tech.type); });
}

void GameRules::remove_useless_buildings()
{
	std::vector<sim::Tech> useful_techs;
	std::vector<const formats::TechEntry*> useful_entries;
	for (std::size_t i = 0; i < rules.techs.size(); i++)
	{
		if (!is_useful(uint32_t(i))) continue;
		useful_techs.push_back(rules.techs[i]);
		useful_entries.push_back(techs[i]);
	}
	rules.techs = std::move(useful_techs);
	techs = std::move(useful_entries);
}

std::optional<uint32_t> GameRules::find_epoch(uint32_t tech_number) const
{
	const auto epoch = epochs_by_tech_number.find(tech_number);
	return epoch == epochs_by_tech_number.end() ? std::nullopt : std::optional(epoch->second);
}

bool is_in_space(const formats::TerrainMap& map)
{
	return !map.is_upright && std::ranges::contains(map.terrain_indices, space_terrain);
}

sim::Setup make_setup(const formats::Scenario& scenario, const GameRules& game_rules, std::vector<sim::Setup::Player> players)
{
	sim::Setup setup{.map_size = scenario.terrain.size, .terrain = make_terrain(scenario.terrain), .heights = make_heights(scenario.terrain), .rules = game_rules.rules, .players = std::move(players), .entities = {}};
	// something unknown is just there
	const uint32_t unknown_type = uint32_t(setup.rules.types.size());
	setup.rules.types.push_back(sim::EntityType{});
	if (is_in_space(scenario.terrain)) use_space(setup.rules, game_rules.spaceships);
	const sim::Fixed half = sim::Fixed::from_ratio(1, 2);
	std::map<uint32_t, uint32_t> carriers;
	for (std::size_t i = 0; i < scenario.objects.size(); i++)
	{
		// that of nature may be missing
		if (scenario.objects[i].instance_id != 0) carriers.emplace(scenario.objects[i].instance_id, uint32_t(i));
	}
	for (const formats::MapObject& object : scenario.objects)
	{
		const auto type = game_rules.types_by_object_id.find(object.object_id);
		sim::Setup::Entity entity{
			.type = type == game_rules.types_by_object_id.end() ? unknown_type : type->second,
			.player = sim::PlayerId(object.owner),
			.position = {sim::Fixed::from_int(object.cell_x) + half, sim::Fixed::from_int(object.cell_y) + half},
			.facing = {sim::Fixed::from_int(1), sim::Fixed()}
		};
		if (object.carrier_id)
		{
			if (const auto carrier = carriers.find(*object.carrier_id); carrier != carriers.end()) entity.carrier = carrier->second;
		}
		if (object.transform)
		{
			const std::array<float, 12>& rows = *object.transform;
			const sim::Vec2 position{to_fixed(rows[3]), to_fixed(rows[7])};
			const sim::Fixed size = sim::Fixed::from_int(setup.map_size);
			if (position.x >= sim::Fixed() && position.y >= sim::Fixed() && position.x < size && position.y < size) entity.position = position;
			// where the second axis of the model points to
			const sim::Vec2 facing = sim::normalize({to_fixed(rows[1]), to_fixed(rows[5])});
			if (facing != sim::Vec2()) entity.facing = facing;
			// they run along the first axis
			if (object.length > 0.0f) entity.span = sim::normalize({to_fixed(rows[0]), to_fixed(rows[4])}) * to_fixed(object.length / 2.0f);
		}
		setup.entities.push_back(entity);
	}
	setup.territories = scenario.terrain.territories;
	setup.roads = scenario.terrain.roads;
	return setup;
}
} // namespace app
