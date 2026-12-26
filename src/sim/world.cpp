#include "sim/world.hpp"

#include <algorithm>
#include <iterator>
#include <functional>
#include <stdexcept>
#include <utility>
#include <variant>

#include "sim/hash.hpp"

namespace sim
{
namespace
{
constexpr Fixed half = Fixed::from_ratio(1, 2);
// how often it checks who has lost
constexpr uint64_t defeat_interval = 20;
// how often a type can be improved: each stat, and altogether
constexpr uint32_t max_stat_level = 5;
constexpr uint32_t max_total_level = 10;
constexpr uint32_t min_armor_base = 10;
constexpr uint32_t max_morale = 5;

Skills join(const Skills& a, const Skills& b)
{
	Skills result = a.ability != Ability::None ? a : b;
	result.is_cloaked = a.is_cloaked || b.is_cloaked;
	result.hides_when_idle = a.hides_when_idle || b.hides_when_idle;
	result.passes_forests = a.passes_forests || b.passes_forests;
	result.takes_towns = a.takes_towns || b.takes_towns;
	result.recruits_defeated = a.recruits_defeated || b.recruits_defeated;
	result.sets_on_fire = a.sets_on_fire || b.sets_on_fire;
	result.disables_buildings = a.disables_buildings || b.disables_buildings;
	return result;
}

// only if there are any, so that games without them stay the same
// those that don't exist in the game are left out, so that they don't change the first one's
void add_resources(Hash& hash, const Rules& rules, const Resources& resources)
{
	for (std::size_t i = 0; i < rules.resource_count; i++) hash.add(resources[i]);
}

void add_work(Hash& hash, const Rules& rules, const std::array<uint32_t, work_count>& values)
{
	for (std::size_t i = 0; i < (rules.resource_count > first_resource_count ? work_count : first_work_count); i++) hash.add(values[i]);
}

void add_skills(Hash& hash, const Rules& rules, const Skills& skills)
{
	if (skills == Skills()) return;
	for (const uint32_t value : {uint32_t(skills.ability), skills.ability_type, skills.first_ability_epoch, skills.last_ability_epoch}) hash.add(value);
	add_resources(hash, rules, skills.ability_costs);
	if (skills.teleported_units > 0)
	{
		hash.add(skills.teleported_units);
		hash.add(skills.teleport_range);
	}
	for (const bool value : {skills.is_cloaked, skills.hides_when_idle, skills.passes_forests, skills.takes_towns, skills.recruits_defeated, skills.sets_on_fire, skills.disables_buildings}) hash.add(value);
}

uint64_t hash_setup(const Setup& setup)
{
	Hash hash;
	const auto add_aura = [&](const Aura& aura)
	{
		hash.add(uint64_t(aura.kind));
		hash.add(aura.range);
		hash.add(aura.amount);
		hash.add(uint64_t(aura.medium));
	};
	hash.add(setup.map_size);
	for (const Terrain terrain : setup.terrain) hash.add(uint64_t(terrain));
	hash.add(setup.rules.types.size());
	for (const EntityType& type : setup.rules.types)
	{
		hash.add(uint64_t(type.medium));
		for (const Fixed value : {type.speed, type.turn_rate, type.radius, type.attack_range, type.splash_radius, type.sight_range}) hash.add(value);
		for (const uint32_t value : {type.size, type.hit_points, type.damage, type.ticks_between_attacks, type.weapon, type.family, type.attack_class, type.resource_amount, type.population, type.capacity, type.runway_length, type.max_workers, type.ammunition, type.ticks_to_rearm, type.training_rate}) hash.add(value);
		for (const bool value : {type.is_obstacle, type.is_building, type.is_worker, type.is_unique}) hash.add(value);
		for (const uint32_t value : type.armor) hash.add(value);
		for (std::size_t i = 0; i < setup.rules.resource_count; i++) hash.add(type.accepts[i]);
		hash.add(type.resource ? uint64_t(*type.resource) + 1 : 0);
		hash.add(type.improvement ? uint64_t(*type.improvement) + 1 : 0);
		if (type.priced_type) hash.add(*type.priced_type);
		for (const bool value : {type.converts, type.is_house, type.is_gate, type.is_wonder, type.is_plane, type.fires_on_the_move, type.is_animal}) hash.add(value);
		for (const uint32_t value : {type.flight_ticks, type.hangar_capacity})
		{
			if (value > 0) hash.add(value);
		}
		if (type.shot_speed > Fixed()) hash.add(type.shot_speed);
		if (type.is_wall) hash.add(true);
		if (type.replaces_walls) hash.add(true);
		if (type.is_road) hash.add(true);
		if (type.is_bridge) hash.add(true);
		if (type.gold_per_trip > 0) hash.add(type.gold_per_trip);
		if (type.detection_range > Fixed()) hash.add(type.detection_range);
		if (type.holds_territory) hash.add(true);
		if (type.is_market) hash.add(true);
		if (type.ticks_per_food > 0) hash.add(type.ticks_per_food);
		add_skills(hash, setup.rules, type.skills);
		for (const Aura& aura : type.auras) add_aura(aura);
		// only if there are any, so that games without them stay the same
		if (type.powers.empty()) continue;
		for (const uint32_t power : type.powers) hash.add(power);
		for (const uint32_t value : {type.max_energy, type.energy_per_tick}) hash.add(value);
	}
	for (const Power& power : setup.rules.powers)
	{
		for (const uint32_t value : {uint32_t(power.kind), power.energy, power.ticks, power.interval, power.damage, power.spread_chance}) hash.add(value);
		for (const Fixed value : {power.range, power.radius, power.spread_radius, power.speed}) hash.add(value);
		for (const bool value : power.victims) hash.add(value);
	}
	hash.add(setup.rules.techs.size());
	for (const Tech& tech : setup.rules.techs)
	{
		hash.add(tech.type ? uint64_t(*tech.type) + 1 : 0);
		add_resources(hash, setup.rules, tech.costs);
		for (const uint32_t value : {tech.ticks, tech.first_epoch, tech.last_epoch}) hash.add(value);
		hash.add(tech.kept_until);
		for (const std::vector<uint32_t>& all : tech.required_research)
		{
			for (const uint32_t research : all) hash.add(research);
		}
		// only if there are any, so that games without them stay the same
		if (tech.power || tech.replacing_power)
		{
			hash.add(tech.power ? uint64_t(*tech.power) + 1 : 0);
			hash.add(tech.replacing_power ? uint64_t(*tech.replacing_power) + 1 : 0);
		}
		for (const uint32_t producer : tech.producers) hash.add(producer);
		for (const Upgrade& upgrade : tech.upgrades)
		{
			hash.add(upgrade.old_type);
			hash.add(upgrade.new_type);
		}
	}
	for (const Tech& tech : setup.rules.techs)
	{
		if (tech.research) hash.add(*tech.research);
		if (tech.is_automatic) hash.add(true);
		if (tech.group) hash.add(uint64_t(*tech.group) + 1);
	}
	for (const Crown& crown : setup.rules.crowns)
	{
		hash.add(crown.gift);
		for (const auto& [epoch, needed] : crown.research_by_epoch)
		{
			hash.add(epoch);
			for (const uint32_t research : needed) hash.add(research);
		}
	}
	for (const Research& research : setup.rules.research)
	{
		for (const auto& [type, change] : research.types)
		{
			for (const uint32_t value : {type, change.hit_points, change.damage, change.recharge_rate, uint32_t(change.converts_priests), uint32_t(change.converts_buildings)}) hash.add(value);
			for (const Fixed value : {change.speed, change.attack_range, change.sight_range}) hash.add(value);
			// only if there are any, so that games without them stay the same
			if (change.cost_reduction > 0 || change.time_reduction > 0) hash.add(uint64_t(change.cost_reduction) << 32 | change.time_reduction);
			hash.add(change.auras.has_value());
			if (!change.auras) continue;
			for (const Aura& aura : *change.auras) add_aura(aura);
		}
		add_work(hash, setup.rules, research.gathering_time_reduction);
		hash.add(research.population);
		hash.add(research.requirement ? uint64_t(*research.requirement) + 1 : 0);
	}
	for (const std::vector<uint32_t>& row : setup.rules.family_percentages)
	{
		for (const uint32_t percentage : row) hash.add(percentage);
	}
	for (const auto& row : setup.rules.weapon_percentages)
	{
		for (const uint32_t percentage : row) hash.add(percentage);
	}
	if (setup.rules.capitol)
	{
		hash.add(setup.rules.capitol->type);
		hash.add(setup.rules.capitol->replaced_type);
		add_resources(hash, setup.rules, setup.rules.capitol->costs);
	}
	for (const Improvement& improvement : setup.rules.improvements)
	{
		for (const uint32_t gain : improvement.gains) hash.add(gain);
		for (const uint32_t cost : improvement.costs) hash.add(cost);
	}
	for (const uint32_t value : {setup.rules.max_population, setup.rules.carried_amount, setup.rules.ticks_per_resource, setup.rules.ticks_to_wonder_victory, setup.rules.last_epoch}) hash.add(value);
	for (const Fixed height : setup.heights) hash.add(height);
	// only if there are any, so that games without them stay the same
	for (const uint16_t territory : setup.territories) hash.add(territory);
	for (const CellIndex cell : setup.roads) hash.add(cell);
	if (!setup.territories.empty())
	{
		for (const EntityType& type : setup.rules.types) hash.add(type.claims_territory);
		hash.add(setup.rules.population_per_territory);
	}
	for (const Setup::Player& player : setup.players)
	{
		const Civilization& civilization = player.civilization;
		hash.add(civilization.types.size());
		for (const auto& [type, bonus] : civilization.types)
		{
			hash.add(type);
			for (const uint32_t gain : bonus.gains) hash.add(gain);
			for (const uint32_t value : {bonus.attack_rate, bonus.splash_radius, bonus.ammunition, bonus.cost_reduction, bonus.time_reduction}) hash.add(value);
			if (bonus.sight > 0 || bonus.workers > 0) hash.add(uint64_t(bonus.sight) << 32 | bonus.workers);
			if (bonus.energy_rate > 0) hash.add(bonus.energy_rate);
			add_skills(hash, setup.rules, bonus.skills);
		}
		add_work(hash, setup.rules, civilization.gathering);
		for (const uint32_t value : {civilization.population, civilization.conversion_resistance, civilization.high_ground}) hash.add(value);
		if (civilization.power) hash.add(uint64_t(*civilization.power) + 1);
		for (const uint32_t group : civilization.groups) hash.add(group);
		// only if there are any, so that games without them stay the same
		if (civilization.trade > 0) hash.add(civilization.trade);
		if (civilization.wonder_reward > 0) hash.add(civilization.wonder_reward);
		if (civilization.has_free_research) hash.add(true);
		if (civilization.resource_reduction != Resources()) add_resources(hash, setup.rules, civilization.resource_reduction);
		if (civilization.conversion_reward != Resources()) add_resources(hash, setup.rules, civilization.conversion_reward);
		if (civilization.enslaves_workers || civilization.refund > 0 || civilization.swaps_gold_and_iron) hash.add(uint64_t(civilization.refund) << 2 | uint64_t(civilization.enslaves_workers) << 1 | uint64_t(civilization.swaps_gold_and_iron));
	}
	return hash.get();
}
} // namespace

World::World(const Setup& setup) : setup_hash(hash_setup(setup)), rules(setup.rules), grid(setup.map_size, setup.terrain), heights(setup.heights), script(setup.script), is_producer(setup.rules.types.size())
{
	old_types.resize(rules.types.size());
	for (const Tech& tech : rules.techs)
	{
		for (const Upgrade& upgrade : tech.upgrades)
		{
			if (upgrade.old_type >= rules.types.size() || upgrade.new_type >= rules.types.size()) throw std::invalid_argument("A tech upgrades an unknown type");
			// this rules out circles as well
			if (upgrade.old_type == upgrade.new_type || old_types[upgrade.new_type] || get_first_type(upgrade.old_type) == upgrade.new_type) throw std::invalid_argument("The upgrades contradict each other");
			old_types[upgrade.new_type] = upgrade.old_type;
		}
		if (tech.research && *tech.research >= rules.research.size()) throw std::invalid_argument("A tech does unknown research");
		if (tech.type && *tech.type >= rules.types.size()) throw std::invalid_argument("A tech creates an unknown type");
		for (const uint32_t producer : tech.producers)
		{
			if (producer >= rules.types.size()) throw std::invalid_argument("A tech has an unknown producer");
			is_producer[producer] = true;
		}
	}
	for (const EntityType& type : rules.types)
	{
		if (type.priced_type && *type.priced_type >= rules.types.size()) throw std::invalid_argument("A type has the price of an unknown one");
		if (type.improvement && *type.improvement >= rules.improvements.size()) throw std::invalid_argument("A type has an unknown improvement");
	}
	for (const Research& research : rules.research)
	{
		if (research.requirement && *research.requirement >= rules.research.size()) throw std::invalid_argument("Research needs something unknown");
		if (std::ranges::any_of(research.types, [&](const auto& change) { return change.first >= rules.types.size(); })) throw std::invalid_argument("Research changes an unknown type");
	}
	if (!heights.empty() && heights.size() != setup.terrain.size()) throw std::invalid_argument("The heights don't fit the map");
	for (const Setup::Player& player : setup.players)
	{
		const PlayerId id = PlayerId(players.size());
		players.push_back({.team = player.team, .epoch = player.epoch, .resources = player.resources});
		players.back().first_epoch = player.epoch;
		players.back().enemies = player.enemies;
		players.back().forbidden_techs = player.forbidden_techs;
		players.back().forbidden_powers = player.forbidden_powers;
		players.back().allowed_techs = player.allowed_techs;
		civilizations.push_back(player.civilization);
		player_types.emplace_back();
		for (const auto& [type, bonus] : player.civilization.types)
		{
			if (type >= rules.types.size()) throw std::invalid_argument("A civilization has a bonus for an unknown type");
			if (bonus.cost_reduction > 100 || bonus.time_reduction > 100) throw std::invalid_argument("A civilization saves more than everything");
			update_type(id, type);
		}
		if (std::ranges::any_of(player.civilization.resource_reduction, [](uint32_t reduction) { return reduction > 100; })) throw std::invalid_argument("A civilization saves more than everything");
		// whoever starts later has done everything up to then
		for (const Tech& tech : rules.techs)
		{
			if (tech.first_epoch > player.epoch || !is_for(id, tech) || player.forbidden_techs.contains(uint32_t(&tech - rules.techs.data()))) continue;
			for (const Upgrade& upgrade : tech.upgrades) players[id].upgraded_types.emplace(upgrade.old_type, upgrade.new_type);
			if (tech.research && !(rules.has_research_of_first_epoch && tech.first_epoch == player.epoch)) finish_research(id, *tech.research);
		}
		for (const uint32_t index : player.done_techs)
		{
			if (index >= rules.techs.size()) throw std::invalid_argument("A player has done something unknown");
			const Tech& tech = rules.techs[index];
			for (const Upgrade& upgrade : tech.upgrades) players[id].upgraded_types.emplace(upgrade.old_type, upgrade.new_type);
			if (tech.research) finish_research(id, *tech.research);
		}
	}
	for (const Crown& crown : rules.crowns)
	{
		const auto is_unknown = [&](uint32_t research) { return research >= rules.research.size(); };
		if (is_unknown(crown.gift) || std::ranges::any_of(crown.research_by_epoch, [&](const auto& needed) { return needed.second.empty() || std::ranges::any_of(needed.second, is_unknown); })) throw std::invalid_argument("A crown needs unknown research");
	}
	set_up_crowns();
	const auto has_skill = [&](const auto& condition)
	{
		if (std::ranges::any_of(rules.types, [&](const EntityType& type) { return condition(type.skills); })) return true;
		return std::ranges::any_of(civilizations, [&](const Civilization& civilization) { return std::ranges::any_of(civilization.types, [&](const auto& bonus) { return condition(bonus.second.skills); }); });
	};
	has_gathering_helpers = std::ranges::any_of(rules.types, [](const EntityType& type) { return std::ranges::contains(type.auras, Aura::Kind::Gathering, &Aura::kind); });
	has_hiding = has_skill([](const Skills& skills) { return skills.is_cloaked || skills.hides_when_idle || skills.ability == Ability::Cloak; });
	if (has_skill([](const Skills& skills) { return skills.passes_forests; })) forest_grid.emplace(setup.map_size, setup.terrain);
	if (std::ranges::any_of(rules.types, &EntityType::is_bridge)) water_grid.emplace(setup.map_size, setup.terrain);
	for (const CellIndex cell : setup.roads)
	{
		if (cell >= grid.get_cell_count()) throw std::invalid_argument("A road is outside of the map");
		add_road(cell);
	}
	first_in_cell.resize(grid.get_cell_count() + 1);
	for (const Setup::Entity& entity : setup.entities)
	{
		if (entity.type >= rules.types.size()) throw std::invalid_argument("An entity has an unknown type");
		if (!grid.find_cell(entity.position)) throw std::invalid_argument("An entity is outside of the map");
		if (entity.player >= players.size()) players.resize(std::size_t(entity.player) + 1);
		player_types.resize(players.size());
		civilizations.resize(players.size());
		const EntityId id = add_entity(entity.type, entity.player, entity.position, entity.facing);
		if (!rules.types[entity.type].is_bridge) continue;
		// from the maps of others, so it could be anything
		constexpr Fixed max_span = Fixed::from_int(20);
		if (get_length(entity.span) > max_span) throw std::invalid_argument("A bridge is too long");
		entities[id].span = entity.span;
		open_bridge(entities[id], true);
	}
	find_gate_groups();
	if (players.empty()) players.resize(1);
	player_types.resize(players.size());
	civilizations.resize(players.size());
	grid.update_areas();
	if (forest_grid) forest_grid->update_areas();
	if (water_grid) water_grid->update_areas();
	has_grid_changed = false;
	for (std::size_t i = 0; i < setup.entities.size(); i++)
	{
		if (!setup.entities[i].carrier) continue;
		if (*setup.entities[i].carrier >= setup.entities.size()) throw std::invalid_argument("An entity is in an unknown one");
		put_inside(EntityId(i), *setup.entities[i].carrier);
	}
	remove_dead();
	sort_into_cells();
	start_territories(setup);
	if (setup.script) start_script();
	if (setup.make_mission)
	{
		if (!script) throw std::invalid_argument("A mission needs a script, even if it is empty");
		mission = setup.make_mission();
	}
}

void World::tick(std::span<const Command> commands)
{
	for (const EntityId id : movable_entities)
	{
		entities[id].previous_position = entities[id].position;
		entities[id].previous_facing = entities[id].facing;
		entities[id].previous_altitude = entities[id].altitude;
	}
	for (const Command& command : commands) std::visit([this](const auto& c) { execute(c); }, command);
	update_shots();
	if (!rules.powers.empty()) update_powers();
	if (has_gathering_helpers)
	{
		gathering_helpers.clear();
		std::ranges::copy_if(movable_entities, std::back_inserter(gathering_helpers), [&](EntityId id) { return std::ranges::contains(get_type(entities[id]).auras, Aura::Kind::Gathering, &Aura::kind); });
	}
	// those that are added meanwhile start with the next tick
	const std::size_t movable_count = movable_entities.size();
	const std::size_t building_count = buildings.size();
	for (std::size_t i = 0; i < movable_count; i++)
	{
		const EntityId id = movable_entities[i];
		if (!entities[id].is_on_map()) continue;
		// aircraft carriers
		if (get_type(entities[id]).hangar_capacity > 0)
		{
			update_hangar(id);
			update_production(id);
		}
		update_unit(id);
		if (entities[id].order == Order::Idle && !entities[id].orders.empty() && !entities[id].is_frozen && entities[id].warp_ticks == 0) go_to_next_order(id);
	}
	for (std::size_t i = 0; i < building_count; i++)
	{
		if (entities[buildings[i]].is_alive) update_building(buildings[i]);
	}
	for (std::size_t i = 0; i < movable_count; i++)
	{
		Entity& entity = entities[movable_entities[i]];
		if (entity.is_on_map() && entity.is_moving && !get_type(entity).is_plane) move(entity);
	}
	remove_dead();
	add_defectors();
	if (has_territories()) update_territories();
	if (tick_count % ticks_per_second == 0) update_crowns();
	if (script) update_script();
	if (mission)
	{
		MissionControl control(*this);
		mission->tick(control);
		remove_dead();
	}
	if (has_hiding) update_hiding();
	separate_entities();
	if (has_grid_changed)
	{
		grid.update_areas();
		if (forest_grid) forest_grid->update_areas();
		if (water_grid) water_grid->update_areas();
	}
	has_grid_changed = false;
	if (std::exchange(has_new_obstacle, false)) avoid_new_obstacles();
	tick_count++;
	if (tick_count % ticks_per_second == 0) update_statistics();
	// the script decides then
	if (script || tick_count % defeat_interval != 0) return;
	update_defeats();
	if (rules.ticks_to_wonder_victory > 0) update_wonders();
}

std::optional<uint32_t> World::get_winner() const
{
	if (script)
	{
		for (std::size_t i = 0; i < players.size(); i++)
		{
			if (script_state.players[i].has_won) return players[i].team;
		}
		return std::nullopt;
	}
	for (const Player& player : players)
	{
		if (rules.ticks_to_wonder_victory > 0 && player.wonder_ticks >= rules.ticks_to_wonder_victory) return player.team;
	}
	std::optional<uint32_t> winner;
	bool has_loser = false;
	for (std::size_t i = 1; i < players.size(); i++)
	{
		if (players[i].is_defeated) has_loser = true;
		else if (winner && *winner != players[i].team) return std::nullopt;
		else winner = players[i].team;
	}
	return has_loser ? winner : std::nullopt;
}

void World::update_type(PlayerId player, uint32_t index)
{
	const EntityType& type = rules.types[index];
	const auto found_bonus = civilizations[player].types.find(index);
	const Bonus bonus = found_bonus == civilizations[player].types.end() ? Bonus() : found_bonus->second;
	const auto found_levels = players[player].improvement_levels.find(index);
	std::array<uint32_t, stat_count> gains{};
	if (type.improvement && found_levels != players[player].improvement_levels.end())
	{
		for (std::size_t i = 0; i < stat_count; i++) gains[i] = rules.improvements[*type.improvement].gains[i] * found_levels->second[i];
	}
	Research::Change change;
	std::optional<std::vector<Aura>> auras;
	for (const uint32_t research : players[player].research)
	{
		const auto found = rules.research[research].types.find(index);
		if (found == rules.research[research].types.end()) continue;
		const Research::Change& other = found->second;
		change.hit_points += other.hit_points;
		change.damage += other.damage;
		change.speed += other.speed;
		change.attack_range += other.attack_range;
		change.sight_range += other.sight_range;
		change.converts_priests |= other.converts_priests;
		change.converts_buildings |= other.converts_buildings;
		change.recharge_rate += other.recharge_rate;
		// the newest one is the best
		if (other.auras) auras = other.auras;
	}
	const auto add_bonus = [](uint32_t value, uint32_t percentage) { return uint32_t((uint64_t(value) * (100 + percentage) + 50) / 100); };
	const auto improve = [&](uint32_t value, Stat stat) { return uint32_t(uint64_t(add_bonus(value, bonus.gains[std::size_t(stat)])) * (100 + gains[std::size_t(stat)]) / 100); };
	const auto get_ratio = [](uint32_t percentage) { return Fixed::from_ratio(100 + percentage, 100); };
	const auto improve_distance = [&](Fixed value, Stat stat) { return value * get_ratio(bonus.gains[std::size_t(stat)]) * get_ratio(gains[std::size_t(stat)]); };
	EntityType improved = type;
	improved.damage = improve(type.damage > 0 ? type.damage + change.damage : 0, Stat::Damage);
	improved.hit_points = improve(add_bonus(type.hit_points, change.hit_points), Stat::HitPoints);
	improved.speed = improve_distance(type.speed > Fixed() ? type.speed + change.speed : Fixed(), Stat::Speed);
	improved.attack_range = improve_distance(type.attack_range + change.attack_range, Stat::Range);
	// who shoots farther also has to see farther
	improved.sight_range = type.sight_range * get_ratio(bonus.sight) + change.sight_range + std::max(improved.attack_range - type.attack_range, Fixed());
	improved.training_rate = improve(type.training_rate, Stat::Training);
	if (auras) improved.auras = *std::move(auras);
	improved.converts_priests |= change.converts_priests;
	improved.converts_buildings |= change.converts_buildings;
	improved.recharge_rate += change.recharge_rate;
	for (std::size_t i = 0; i < weapon_count; i++)
	{
		const std::size_t stat = std::size_t(Stat::Armor) + i;
		// so that something without armor gets some
		const uint32_t base = std::max(type.armor[i], min_armor_base);
		improved.armor[i] = type.armor[i] + add_bonus(base, bonus.gains[stat]) - base + base * gains[stat] / 100;
	}
	improved.ticks_between_attacks = type.ticks_between_attacks * 100 / (100 + bonus.attack_rate);
	improved.energy_per_tick = type.energy_per_tick * (100 + bonus.energy_rate) / 100;
	if (type.max_workers > 0) improved.max_workers += bonus.workers;
	improved.skills = join(type.skills, bonus.skills);
	improved.splash_radius = type.splash_radius * get_ratio(bonus.splash_radius);
	improved.ammunition = add_bonus(type.ammunition, bonus.ammunition);
	improved.flight_ticks = add_bonus(type.flight_ticks, bonus.ammunition);
	improved.ticks_to_rearm = type.ticks_to_rearm * 100 / (100 + bonus.ammunition);
	if (const auto found_change = players[player].changes.find(index); found_change != players[player].changes.end())
	{
		const Player::Change& added = found_change->second;
		const auto add = [](uint32_t value, int64_t amount, int64_t least) { return uint32_t(std::clamp<int64_t>(int64_t(value) + amount, least, 100'000'000)); };
		// what can't be attacked or attack stays so
		if (improved.hit_points > 0) improved.hit_points = add(improved.hit_points, added.hit_points, 1);
		if (improved.damage > 0) improved.damage = add(improved.damage, added.damage, 0);
		if (improved.speed > Fixed()) improved.speed = std::max(improved.speed + added.speed, Fixed::from_ratio(1, 1000));
		if (improved.attack_range > Fixed()) improved.attack_range = std::max(improved.attack_range + added.attack_range, Fixed::from_ratio(1, 2));
		improved.sight_range = std::max(improved.sight_range + added.sight_range, Fixed());
	}
	if (player_types[player].empty()) player_types[player] = rules.types;
	player_types[player][index] = std::move(improved);
}

void World::improve_type(PlayerId player, uint32_t type)
{
	const uint32_t old_hit_points = get_type(player, type).hit_points;
	update_type(player, type);
	const uint32_t new_hit_points = get_type(player, type).hit_points;
	if (new_hit_points == old_hit_points) return;
	for (Entity& entity : entities)
	{
		if (entity.is_alive && entity.player == player && entity.type == type && entity.ticks_to_build == 0) entity.hit_points = std::max(entity.hit_points + new_hit_points, old_hit_points + 1) - old_hit_points;
	}
}

void World::finish_research(PlayerId player, uint32_t research)
{
	if (!players[player].research.insert(research).second) return;
	for (const auto& [type, change] : rules.research[research].types) improve_type(player, type);
}

uint32_t World::get_first_type(uint32_t type) const
{
	while (old_types[type]) type = *old_types[type];
	return type;
}

uint32_t World::get_current_type(PlayerId player, uint32_t type) const
{
	const std::map<uint32_t, uint32_t>& upgraded_types = players[player].upgraded_types;
	for (auto upgrade = upgraded_types.find(type); upgrade != upgraded_types.end(); upgrade = upgraded_types.find(type)) type = upgrade->second;
	return type;
}

void World::do_upgrades(PlayerId player_id, const Tech& tech)
{
	Player& player = players[player_id];
	std::vector<Upgrade> upgrades;
	for (const Upgrade& upgrade : tech.upgrades)
	{
		// One tech upgrades walls, towers and gates, and may be done before an earlier one. Then those that are still older catch up.
		std::vector<Upgrade> chain{upgrade};
		while (rules.types[upgrade.old_type].is_building)
		{
			const std::optional<uint32_t> older = old_types[chain.back().old_type];
			if (!older || player.upgraded_types.contains(*older)) break;
			chain.push_back({.old_type = *older, .new_type = chain.back().old_type});
		}
		upgrades.insert(upgrades.end(), chain.rbegin(), chain.rend());
	}
	for (const Upgrade& upgrade : upgrades)
	{
		player.upgraded_types.emplace(upgrade.old_type, upgrade.new_type);
		// the new ones are as good as the old ones were
		if (const auto old_levels = player.improvement_levels.find(upgrade.old_type); old_levels != player.improvement_levels.end())
		{
			const std::array<uint8_t, stat_count> levels = old_levels->second;
			std::array<uint8_t, stat_count>& new_levels = player.improvement_levels[upgrade.new_type];
			std::ranges::transform(levels, new_levels, new_levels.begin(), [](uint8_t a, uint8_t b) { return std::max(a, b); });
			update_type(player_id, upgrade.new_type);
		}
		for (Entity& entity : entities)
		{
			if (!entity.is_alive || entity.player != player_id || entity.type != upgrade.old_type) continue;
			const EntityType& old_type = get_type(entity);
			const EntityType& new_type = get_type(player_id, upgrade.new_type);
			update_obstacle(entity, false);
			player.population += new_type.population - old_type.population;
			// as badly hurt as before
			if (old_type.hit_points > 0) entity.hit_points = std::max(uint32_t(uint64_t(entity.hit_points) * new_type.hit_points / old_type.hit_points), 1u);
			entity.attacks_left = new_type.ammunition - std::min(old_type.ammunition - std::min(entity.attacks_left, old_type.ammunition), new_type.ammunition);
			max_radius = std::max(max_radius, new_type.radius);
			entity.type = upgrade.new_type;
			update_obstacle(entity, true);
		}
	}
}

const Bonus* World::find_bonus(PlayerId player, const Tech& tech) const
{
	if (!tech.type) return nullptr;
	const auto bonus = civilizations[player].types.find(*tech.type);
	return bonus == civilizations[player].types.end() ? nullptr : &bonus->second;
}

bool World::builds_capitol(PlayerId player, const Tech& tech) const
{
	if (!rules.capitol || tech.type != rules.capitol->replaced_type) return false;
	return std::ranges::none_of(entities, [&](const Entity& entity) { return entity.is_alive && entity.player == player && entity.type == rules.capitol->type; });
}

Resources World::get_costs(PlayerId player, const Tech& tech) const
{
	Resources costs = builds_capitol(player, tech) ? rules.capitol->costs : tech.costs;
	if (const Bonus* const bonus = find_bonus(player, tech))
	{
		for (uint32_t& cost : costs) cost = (cost * (100 - bonus->cost_reduction) + 50) / 100;
	}
	for (std::size_t i = 0; i < resource_count; i++)
	{
		if (const uint32_t reduction = civilizations[player].resource_reduction[i]; reduction > 0) costs[i] = (costs[i] * (100 - reduction) + 50) / 100;
	}
	if (const uint32_t reduction = get_reduction(player, tech, &Research::Change::cost_reduction); reduction > 0)
	{
		for (uint32_t& cost : costs) cost = (cost * (100 - reduction) + 50) / 100;
	}
	if (const uint32_t percentage = players[player].cost_percentage; percentage != 100)
	{
		for (uint32_t& cost : costs) cost = uint32_t(uint64_t(cost) * percentage / 100);
	}
	return costs;
}

uint32_t World::get_ticks(PlayerId player, const Tech& tech) const
{
	const Bonus* const bonus = find_bonus(player, tech);
	const uint32_t ticks = bonus ? tech.ticks * (100 - bonus->time_reduction) / 100 : tech.ticks;
	return uint32_t(uint64_t(ticks * (100 - get_reduction(player, tech, &Research::Change::time_reduction)) / 100) * players[player].time_percentage / 100);
}

uint32_t World::get_reduction(PlayerId player, const Tech& tech, uint32_t Research::Change::* reduction) const
{
	// nothing is for free
	constexpr uint32_t max_reduction = 75;
	if (!tech.type) return 0;
	uint32_t sum = 0;
	for (const uint32_t research : players[player].research)
	{
		const auto change = rules.research[research].types.find(*tech.type);
		if (change != rules.research[research].types.end()) sum += change->second.*reduction;
	}
	return std::min(sum, max_reduction);
}

void World::advance_epoch(PlayerId player)
{
	players[player].epoch++;
	players[player].statistics.epoch_ticks.emplace(players[player].epoch, tick_count);
	for (const Tech& tech : rules.techs)
	{
		if (tech.is_automatic && tech.first_epoch == players[player].epoch && is_for(player, tech)) do_upgrades(player, tech);
	}
	if (civilizations[player].has_free_research) do_free_research(player);
}

// It isn't known before which one, but is the same on every machine.
void World::do_free_research(PlayerId player)
{
	std::vector<uint32_t> choices;
	for (uint32_t i = 0; i < rules.techs.size(); i++)
	{
		const Tech& tech = rules.techs[i];
		// levels of a unit aren't for everybody, so they don't count
		if (tech.research && !tech.group && tech.first_epoch == players[player].epoch && !players[player].research.contains(*tech.research) && !players[player].forbidden_techs.contains(i)) choices.push_back(*tech.research);
	}
	if (choices.empty()) return;
	Hash hash;
	hash.add(tick_count);
	hash.add(player);
	finish_research(player, choices[hash.get() % choices.size()]);
}

void World::reward_wonder(PlayerId player)
{
	const uint32_t percentage = civilizations[player].wonder_reward;
	const uint32_t epoch = players[player].epoch;
	const auto advance = std::ranges::find_if(rules.techs, [&](const Tech& tech) { return tech.advances_epoch() && tech.first_epoch == epoch; });
	if (percentage == 0 || advance == rules.techs.end()) return;
	const Resources costs = get_costs(player, *advance);
	for (std::size_t i = 0; i < resource_count; i++) players[player].resources[i] += costs[i] * percentage / 100;
}

uint32_t World::get_ticks(PlayerId player, const Tech& tech, uint32_t producer) const
{
	const uint32_t ticks = get_ticks(player, tech);
	// the epochs take as long for everybody
	return tech.advances_epoch() ? ticks : ticks * 100 / std::max(get_type(player, producer).training_rate, 1u);
}

uint32_t World::get_max_population(PlayerId player) const
{
	uint32_t population = rules.max_population * (100 + civilizations[player].population) / 100;
	for (const uint32_t research : players[player].research) population += rules.research[research].population;
	const uint32_t territory_count = uint32_t(std::ranges::count(territory_owners, player));
	if (territory_count > 1) population += (territory_count - 1) * rules.population_per_territory;
	return std::min(population, players[player].max_population.value_or(population));
}

std::optional<Resources> World::get_improvement_costs(PlayerId player, uint32_t type, std::size_t stat) const
{
	if (type >= rules.types.size() || !rules.types[type].improvement) return std::nullopt;
	const Improvement& improvement = rules.improvements[*rules.types[type].improvement];
	if (improvement.gains[stat] == 0) return std::nullopt;
	uint32_t level = 0;
	const std::map<uint32_t, std::array<uint8_t, stat_count>>& all_levels = players[player].improvement_levels;
	if (const auto levels = all_levels.find(type); levels != all_levels.end())
	{
		level = levels->second[stat];
		uint32_t total = 0;
		for (const uint8_t other_level : levels->second) total += other_level;
		if (level >= max_stat_level || total >= max_total_level) return std::nullopt;
	}
	const uint32_t priced_type = rules.types[type].priced_type.value_or(type);
	const auto tech = std::ranges::find_if(rules.techs, [&](const Tech& t) { return t.type == priced_type && t.first_epoch <= players[player].epoch; });
	if (tech == rules.techs.end()) return std::nullopt;
	Resources costs = get_costs(player, *tech);
	for (uint32_t& cost : costs) cost = cost * improvement.costs[stat] * (level + 1) / 100;
	return costs;
}

uint32_t World::get_morale(const Entity& entity) const
{
	uint32_t best = 0;
	const auto visit = [&](EntityId id)
	{
		const Entity& source = entities[id];
		if (!source.is_on_map() || source.ticks_to_build > 0 || !are_friends(entity.player, source.player)) return;
		for (const Aura& aura : get_type(source).auras)
		{
			const bool is_town = aura.kind == Aura::Kind::TownMorale;
			if ((!is_town && aura.kind != Aura::Kind::Morale) || get_distance(entity, source) > aura.range) continue;
			uint32_t level = aura.amount;
			if (is_town)
			{
				level = uint32_t(std::ranges::count_if(buildings, [&](EntityId house_id)
				{
					const Entity& house = entities[house_id];
					return house.is_alive && rules.types[house.type].is_house && house.ticks_to_build == 0 && house.player == source.player && get_distance(house, source) <= aura.range;
				}));
			}
			best = std::max(best, std::min(level, max_morale));
		}
	};
	if (entity.player == 0) return 0;
	for (const EntityId id : buildings) visit(id);
	for (const EntityId id : movable_entities) visit(id);
	return best;
}

bool World::are_friends(PlayerId a, PlayerId b) const
{
	return players[a].team == players[b].team || (b < players[a].allies.size() && players[a].allies[b]);
}

bool World::are_enemies(PlayerId a, PlayerId b) const
{
	if (a == 0 || b == 0) return false;
	if (!players[a].enemies.empty()) return a != b && b < players[a].enemies.size() && players[a].enemies[b];
	return players[a].team != players[b].team;
}

bool World::can_afford(PlayerId player, const Resources& costs) const
{
	const Resources& resources = players[player].resources;
	if (!civilizations[player].swaps_gold_and_iron) return std::ranges::equal(costs, resources, std::less_equal());
	constexpr std::size_t gold = std::size_t(Resource::Gold);
	constexpr std::size_t iron = std::size_t(Resource::Iron);
	for (std::size_t i = 0; i < resource_count; i++)
	{
		if (i != gold && i != iron && costs[i] > resources[i]) return false;
	}
	return uint64_t(costs[gold]) + costs[iron] <= uint64_t(resources[gold]) + resources[iron];
}

bool World::is_for(PlayerId player, const Tech& tech) const
{
	const std::optional<uint32_t>& power = civilizations[player].power;
	if (tech.group && !std::ranges::contains(civilizations[player].groups, *tech.group)) return false;
	return (!tech.power || tech.power == power) && (!tech.replacing_power || tech.replacing_power != power);
}

bool World::is_available(PlayerId player, uint32_t tech_index, uint32_t producer_type) const
{
	const Tech& tech = rules.techs[tech_index];
	if (!is_for(player, tech) || tech.is_automatic) return false;
	const uint32_t epoch = players[player].epoch;
	if (players[player].forbidden_techs.contains(tech_index)) return false;
	const bool is_allowed = players[player].allowed_techs.contains(tech_index);
	if (tech.advances_epoch() && epoch >= rules.last_epoch) return false;
	const bool is_outdated = !is_allowed && epoch > tech.last_epoch && !(epoch <= tech.kept_until && players[player].first_epoch <= tech.last_epoch);
	if ((epoch < tech.first_epoch && !is_allowed) || is_outdated || !std::ranges::contains(tech.producers, producer_type)) return false;
	const std::map<uint32_t, uint32_t>& upgraded_types = players[player].upgraded_types;
	const auto is_current = [&](uint32_t type) { return !upgraded_types.contains(type) && (!old_types[type] || upgraded_types.contains(*old_types[type])); };
	const auto has_done = [&](const std::vector<uint32_t>& all) { return std::ranges::all_of(all, [&](uint32_t research) { return players[player].research.contains(research); }); };
	if (!is_allowed && !tech.required_research.empty() && std::ranges::none_of(tech.required_research, has_done)) return false;
	if (!tech.upgrades.empty()) return std::ranges::any_of(tech.upgrades, [&](const Upgrade& upgrade) { return is_current(upgrade.old_type); });
	if (tech.research)
	{
		const std::set<uint32_t>& done = players[player].research;
		const std::optional<uint32_t>& requirement = rules.research[*tech.research].requirement;
		return !done.contains(*tech.research) && (!requirement || done.contains(*requirement));
	}
	if (!tech.type) return true;
	if (!is_current(*tech.type)) return false;
	if (!rules.types[*tech.type].is_unique) return true;
	return std::ranges::none_of(entities, [&](const Entity& entity)
	{
		if (!entity.is_alive || entity.player != player) return false;
		return entity.type == tech.type || std::ranges::any_of(entity.queue, [&](uint32_t queued) { return rules.techs[queued].type == tech.type; });
	});
}

Vec2 World::align_building(const EntityType& type, Vec2 position)
{
	const Vec2 first = get_first_cell(position, type.size);
	const Fixed offset = Fixed::from_ratio(type.size, 2);
	return {Fixed::from_int(first.x.floor()) + offset, Fixed::from_int(first.y.floor()) + offset};
}

Vec2 World::get_building_facing(uint32_t direction)
{
	const Fixed one = Fixed::from_int(1);
	const std::array<Vec2, building_direction_count> facings{Vec2{Fixed(), one}, Vec2{-one, Fixed()}, Vec2{Fixed(), -one}, Vec2{one, Fixed()}};
	return facings[direction % building_direction_count];
}

Vec2 World::get_runway_direction(Vec2 facing)
{
	const auto get_size = [](Fixed value) { return value < Fixed() ? -value : value; };
	if (get_size(facing.x) > get_size(facing.y)) return get_building_facing(facing.x > Fixed() ? 3 : 1);
	return get_building_facing(facing.y < Fixed() ? 2 : 0);
}

bool World::can_build_at(const EntityType& type, Vec2 position, uint32_t direction) const
{
	// the cells from the first to before the last ones, with the runway
	struct Area
	{
		int64_t first_x;
		int64_t first_y;
		int64_t last_x;
		int64_t last_y;
	};
	const auto get_area = [](const EntityType& t, Vec2 middle, Vec2 runway)
	{
		const Vec2 first = get_first_cell(middle, t.size);
		Area area{first.x.floor(), first.y.floor(), first.x.floor() + t.size, first.y.floor() + t.size};
		const int64_t x = runway.x.floor() * int64_t(t.runway_length);
		const int64_t y = runway.y.floor() * int64_t(t.runway_length);
		area.first_x += std::min<int64_t>(x, 0);
		area.first_y += std::min<int64_t>(y, 0);
		area.last_x += std::max<int64_t>(x, 0);
		area.last_y += std::max<int64_t>(y, 0);
		return area;
	};
	const Vec2 first = get_first_cell(position, type.size);
	const int64_t first_x = first.x.floor();
	const int64_t first_y = first.y.floor();
	const Terrain kind = type.medium == Medium::Water ? Terrain::Water : Terrain::Land;
	const Area area = get_area(type, position, get_building_facing(direction));
	const NavGrid& nav = kind == Terrain::Water && water_grid ? *water_grid : grid;
	for (int64_t y = area.first_y; y < area.last_y; y++)
	{
		for (int64_t x = area.first_x; x < area.last_x; x++)
		{
			if (!nav.is_free(x, y, kind)) return false;
			if (water_grid && is_under_bridge(grid.get_index(uint32_t(x), uint32_t(y)))) return false;
		}
	}
	if (type.is_road && grid.is_road(*grid.find_cell(position))) return false;
	// some are no obstacles, such as farms and runways
	for (const EntityId id : buildings)
	{
		if (!entities[id].is_alive) continue;
		const Area other = get_area(get_type(entities[id]), entities[id].position, get_runway_direction(entities[id].facing));
		if (area.first_x < other.last_x && other.first_x < area.last_x && area.first_y < other.last_y && other.first_y < area.last_y) return false;
	}
	if (kind == Terrain::Land) return true;
	// workers have to reach it from the coast
	for (int64_t y = first_y - 1; y <= first_y + type.size; y++)
	{
		for (int64_t x = first_x - 1; x <= first_x + type.size; x++)
		{
			if (grid.is_free(x, y, Terrain::Land)) return true;
		}
	}
	return false;
}

Vec2 World::get_first_cell(Vec2 position, uint32_t size)
{
	const Fixed offset = half - Fixed::from_ratio(size, 2);
	return {position.x + offset, position.y + offset};
}

Fixed World::get_distance(const Entity& from, const Entity& to) const
{
	Vec2 offset = (to.span == Vec2() ? to.position : get_closest_point(to.position, to.span, from.position)) - from.position;
	const Fixed extent = Fixed::from_ratio(get_type(to).size, 2) + Fixed::from_ratio(get_type(from).size, 2);
	const auto shorten = [&](Fixed value) { return std::max((value < Fixed() ? -value : value) - extent, Fixed()); };
	offset = {shorten(offset.x), shorten(offset.y)};
	return get_length(offset);
}

bool World::can_reach(const Entity& entity, const Entity& target) const
{
	if (target.span == Vec2()) return can_reach(entity, target.position, get_type(target).size);
	return can_reach(entity, target.position, 1) || can_reach(entity, target.position + target.span, 1) || can_reach(entity, target.position - target.span, 1);
}

Vec2 World::get_place_of(const Entity& target, const Entity& visitor) const
{
	if (target.span == Vec2()) return target.position;
	if (get_type(visitor).medium != Medium::Land) return get_closest_point(target.position, target.span, visitor.position);
	const Vec2 first = target.position - target.span;
	const Vec2 last = target.position + target.span;
	const bool is_first = get_length(first - visitor.position) <= get_length(last - visitor.position);
	const Vec2 closer = is_first ? first : last;
	return can_reach(visitor, closer, 1) ? closer : is_first ? last : first;
}

bool World::can_reach(const Entity& entity, Vec2 position, uint32_t target_size) const
{
	return can_reach_from(entity, find_reachable_area(entity), position, target_size);
}

std::optional<uint32_t> World::find_reachable_area(const Entity& entity) const
{
	const EntityType& type = get_type(entity);
	const NavGrid& nav = get_grid(type);
	if (type.medium == Medium::Air) return std::nullopt;
	const std::optional<CellIndex> start = nav.find_closest_of_kind(entity.position, type.medium == Medium::Water ? Terrain::Water : Terrain::Land);
	return start ? std::optional(nav.get_area(*start)) : std::nullopt;
}

bool World::can_reach_from(const Entity& entity, std::optional<uint32_t> area, Vec2 position, uint32_t target_size) const
{
	const EntityType& type = get_type(entity);
	const NavGrid& nav = get_grid(type);
	if (type.medium == Medium::Air) return true;
	if (!area) return false;
	const uint32_t size = std::max(target_size, 1u);
	const Vec2 first = get_first_cell(position, size);
	for (int64_t y = first.y.floor() - 1; y <= first.y.floor() + size; y++)
	{
		for (int64_t x = first.x.floor() - 1; x <= first.x.floor() + size; x++)
		{
			if (nav.is_inside(x, y) && nav.get_area(nav.get_index(uint32_t(x), uint32_t(y))) == *area) return true;
		}
	}
	return false;
}

uint64_t World::get_hash() const
{
	Hash hash;
	hash.add(setup_hash);
	hash.add(tick_count);
	for (const PlayerId owner : territory_owners) hash.add(owner);
	for (const CrownState& crown : crown_states) hash.add(uint64_t(crown.level) << 8 | crown.holder);
	for (const CellIndex cell : roads) hash.add(cell);
	for (const Player& player : players)
	{
		for (const uint32_t value : {player.team, player.epoch, player.population, uint32_t(player.is_defeated), player.wonder_ticks}) hash.add(value);
		for (const auto& [type, levels] : player.improvement_levels)
		{
			hash.add(type);
			for (const uint8_t level : levels) hash.add(level);
		}
		add_resources(hash, rules, player.resources);
		for (const auto& [old_type, new_type] : player.upgraded_types)
		{
			hash.add(old_type);
			hash.add(new_type);
		}
		for (const uint32_t research : player.research) hash.add(research);
		// games without cheats keep the hashes that they had before there were any
		if (player.works_fast) hash.add(true);
		for (const bool is_enemy : player.enemies) hash.add(is_enemy);
		for (const std::set<uint32_t>* const techs : {&player.forbidden_techs, &player.allowed_techs})
		{
			for (const uint32_t tech : *techs) hash.add(tech);
		}
		for (const uint32_t power : player.forbidden_powers) hash.add(power);
		for (const bool is_scouted : player.scouted) hash.add(is_scouted);
		for (const auto& [type, change] : player.changes)
		{
			hash.add(type);
			for (const int64_t value : {change.hit_points, change.damage}) hash.add(uint64_t(value));
			for (const Fixed value : {change.speed, change.attack_range, change.sight_range}) hash.add(value);
		}
	}
	for (const Disaster& disaster : disasters)
	{
		for (const Vec2 value : {disaster.position, disaster.heading}) hash.add(value);
		for (const uint64_t value : {uint64_t(disaster.power), uint64_t(disaster.player), uint64_t(disaster.ticks_left), disaster.seed}) hash.add(value);
	}
	if (script)
	{
		for (const ScriptState::Trigger& trigger : script_state.triggers)
		{
			for (const uint64_t value : {uint64_t(trigger.is_on), uint64_t(trigger.has_fired), trigger.met_since.value_or(UINT64_MAX), trigger.busy_until}) hash.add(value);
		}
		for (const ScriptState::PendingEffect& effect : script_state.pending)
		{
			hash.add(effect.tick);
			hash.add(effect.effect);
		}
		for (const ScriptState::Player& player : script_state.players)
		{
			for (const uint32_t value : player.variables) hash.add(value);
			add_resources(hash, rules, player.tribute);
			hash.add(uint64_t(player.is_active) << 2 | uint64_t(player.has_won) << 1 | uint64_t(player.has_lost));
		}
		for (const auto& [id, variables] : script_state.variables)
		{
			hash.add(id);
			for (const uint32_t value : variables) hash.add(value);
		}
		if (mission)
		{
			hash.add(mission->get_hash());
			for (const ScriptState::Player& player : script_state.players)
			{
				hash.add(player.is_peaceful);
				for (const ScriptState::Player::Goal& goal : player.goals)
				{
					hash.add(goal.position);
					hash.add(goal.bonus);
				}
			}
			for (const Player& player : players)
			{
				hash.add(player.max_population.value_or(UINT32_MAX));
				for (const uint32_t percentage : {player.damage_percentage, player.time_percentage, player.cost_percentage}) hash.add(percentage);
				for (const bool is_ally : player.allies) hash.add(is_ally);
				for (const bool is_enemy : player.enemies) hash.add(is_enemy);
			}
			for (const auto& [territory, player] : given_territories) hash.add(uint64_t(territory) << 8 | player);
			for (const Entity& entity : entities) hash.add(uint64_t(entity.is_reserved) << 1 | uint64_t(entity.is_invincible));
		}
		hash.add(script_state.patrols.size());
		hash.add(script_state.events.size());
		for (const uint64_t value : {script_state.hour_tick, uint64_t(script_state.hour), uint64_t(script_state.day_ticks)}) hash.add(value);
	}
	const auto add_optional = [&](const std::optional<Vec2>& value)
	{
		hash.add(value.has_value());
		if (value) hash.add(*value);
	};
	for (const Shot& shot : shots)
	{
		for (const uint32_t value : {shot.attacker, shot.target, shot.ticks_left, shot.total_ticks, uint32_t(shot.hits_place)}) hash.add(value);
		hash.add(shot.target_position);
		if (shot.weapon_type) hash.add(*shot.weapon_type);
	}
	for (const Entity& entity : entities)
	{
		hash.add(entity.is_alive);
		if (!entity.is_alive) continue;
		hash.add(entity.type);
		hash.add(entity.player);
		hash.add(entity.position);
		hash.add(entity.facing);
		hash.add(entity.hit_points);
		hash.add(uint64_t(entity.order));
		hash.add(entity.target);
		hash.add(entity.is_target_automatic);
		add_optional(entity.attack_move_destination);
		hash.add(uint64_t(entity.stance));
		add_optional(entity.guard_position);
		if (entity.guarded) hash.add(*entity.guarded);
		if (entity.pace > Fixed()) hash.add(entity.pace);
		if (!entity.orders.empty()) hash.add(entity.has_started_orders);
		for (const QueuedOrder& order : entity.orders)
		{
			for (const uint32_t value : {uint32_t(order.kind), order.target, uint32_t(order.is_origin)}) hash.add(value);
			hash.add(order.position);
			hash.add(order.pace);
		}
		hash.add(entity.next_alarm_tick);
		hash.add(entity.aim ? uint64_t(*entity.aim) + 1 : 0);
		hash.add(entity.ticks_until_attack);
		hash.add(entity.next_path_tick);
		hash.add(entity.approach_attempts);
		hash.add(entity.revenge_ticks);
		hash.add(entity.attacks_left);
		hash.add(entity.rearm_ticks);
		hash.add(entity.is_going_home);
		if (entity.is_frozen) hash.add(true);
		if (!get_type(entity).powers.empty()) hash.add(entity.energy);
		if (entity.order == Order::UsePower)
		{
			hash.add(entity.used_power);
			hash.add(entity.power_target);
		}
		if (entity.disease)
		{
			for (const uint64_t value : {uint64_t(*entity.disease), uint64_t(entity.disease_player), uint64_t(entity.disease_ticks), entity.disease_end}) hash.add(value);
		}
		if (entity.fear_ticks > 0 || entity.shield_ticks > 0 || entity.warp_ticks > 0)
		{
			for (const uint32_t value : {entity.fear_ticks, entity.shield_ticks, entity.warp_ticks}) hash.add(value);
		}
		// only if there are any, so that games without them stay the same
		if (entity.ability_ticks > 0 || entity.effect_ticks > 0 || entity.burning_ticks > 0 || entity.disabled_ticks > 0 || entity.quiet_ticks > 0 || entity.is_hidden)
		{
			for (const uint32_t value : {entity.ability_ticks, entity.effect_ticks, entity.burning_ticks, entity.disabled_ticks, entity.quiet_ticks, uint32_t(entity.is_hidden)}) hash.add(value);
		}
		if (get_type(entity).is_plane)
		{
			for (const Fixed value : {entity.altitude, entity.phase_distance}) hash.add(value);
			for (const uint32_t value : {uint32_t(entity.flight_phase), entity.flight_ticks_left, uint32_t(entity.is_breaking_off), entity.home ? *entity.home + 1 : 0}) hash.add(value);
		}
		if (entity.launch_ticks > 0) hash.add(entity.launch_ticks);
		if (entity.span != Vec2()) hash.add(entity.span);
		if (entity.trade_partner) hash.add(uint64_t(*entity.trade_partner) << 1 | uint64_t(entity.has_goods));
		if (entity.gate_group)
		{
			for (const uint32_t value : {*entity.gate_group, uint32_t(entity.is_gate_tower), uint32_t(entity.is_locked)}) hash.add(value);
		}
		hash.add(entity.carried_resource ? uint64_t(*entity.carried_resource) + 1 : 0);
		hash.add(entity.carried_amount);
		hash.add(entity.is_returning);
		hash.add(entity.work_ticks);
		hash.add(entity.resource_left);
		if (entity.is_carcass) hash.add(true);
		hash.add(entity.ticks_to_build);
		hash.add(entity.queue.size());
		for (const uint32_t tech : entity.queue) hash.add(tech);
		hash.add(entity.queue_ticks);
		hash.add(entity.total_queue_ticks);
		add_optional(entity.rally_point);
		if (entity.rally_target) hash.add(*entity.rally_target);
		hash.add(entity.carrier ? uint64_t(*entity.carrier) + 1 : 0);
		hash.add(entity.passengers.size());
		for (const EntityId passenger : entity.passengers) hash.add(passenger);
		hash.add(entity.unload_target);
		hash.add(entity.is_moving);
		if (!entity.is_moving) continue;
		hash.add(entity.destination);
		hash.add(entity.waypoint);
		hash.add(entity.path.size());
		for (const CellIndex cell : entity.path) hash.add(cell);
		hash.add(entity.path_position);
		hash.add(entity.closest_distance);
		hash.add(entity.ticks_since_closest);
		hash.add(entity.failed_attempts);
	}
	return hash.get();
}

EntityId World::add_entity(uint32_t type_index, PlayerId player, Vec2 position, Vec2 facing)
{
	const EntityId id = EntityId(entities.size());
	Entity entity;
	entity.type = type_index;
	entity.player = player;
	const EntityType& type = get_type(entity);
	entity.position = position;
	entity.facing = facing;
	entity.previous_position = position;
	entity.previous_facing = facing;
	entity.hit_points = type.hit_points;
	entity.resource_left = type.resource_amount;
	entity.attacks_left = type.ammunition;
	entity.energy = type.max_energy * energy_unit;
	entity.flight_ticks_left = type.flight_ticks;
	entity.destination = position;
	entity.waypoint = position;
	entities.push_back(std::move(entity));
	pushes.resize(entities.size());
	players[player].population += type.population;
	if (type.speed > Fixed())
	{
		movable_entities.push_back(id);
		max_radius = std::max(max_radius, type.radius);
	}
	else if (type.is_building) buildings.push_back(id);
	if (type.is_gate) gates.push_back(id);
	update_obstacle(entities[id], true);
	return id;
}

void World::put_inside(EntityId id, EntityId carrier_id)
{
	Entity& entity = entities[id];
	Entity& carrier = entities[carrier_id];
	const EntityType& type = get_type(entity);
	const EntityType& carrier_type = get_type(carrier);
	if (id == carrier_id || type.speed == Fixed() || carrier.carrier) return;
	if (type.is_plane && carrier_type.hangar_capacity > 0)
	{
		park(id, carrier_id);
		return;
	}
	if (carrier_type.speed > Fixed() && carrier_type.capacity > 0)
	{
		entity.carrier = carrier_id;
		entity.position = carrier.position;
		entity.previous_position = carrier.position;
		carrier.passengers.push_back(id);
		return;
	}
	// nobody can be in it, so it stands next to it
	if (type.medium == Medium::Air) return;
	const std::optional<CellIndex> cell = grid.find_closest_of_kind(carrier.position, type.medium == Medium::Water ? Terrain::Water : Terrain::Land);
	if (!cell) return;
	entity.position = grid.get_center(*cell);
	entity.previous_position = entity.position;
	entity.destination = entity.position;
	entity.waypoint = entity.position;
}

void World::add_road(CellIndex cell)
{
	if (grid.is_road(cell)) return;
	grid.add_road(cell);
	if (forest_grid) forest_grid->add_road(cell);
	roads.push_back(cell);
}

void World::remove_entity(EntityId id)
{
	Entity& entity = entities[id];
	if (!entity.is_alive) return;
	// what isn't finished doesn't count
	if (entity.ticks_to_build == 0) count_loss(entity);
	entity.is_alive = false;
	entity.is_moving = false;
	entity.orders.clear();
	entity.path.clear();
	entity.queue.clear();
	players[entity.player].population -= get_type(entity).population;
	update_obstacle(entity, false);
	if (get_type(entity).is_bridge && entity.ticks_to_build == 0) open_bridge(Entity(entity), false);
	if (entity.gate_group)
	{
		const std::vector<EntityId> parts = gates;
		for (const EntityId part : parts)
		{
			if (entities[part].is_alive && entities[part].gate_group == entity.gate_group) remove_entity(part);
		}
	}
	// nobody else can have its place otherwise
	if (entity.carrier) std::erase(entities[*entity.carrier].passengers, id);
	entity.carrier.reset();
	// they go down with it
	for (const EntityId passenger : std::exchange(entity.passengers, {})) remove_entity(passenger);
}

void World::remove_dead()
{
	const auto is_dead = [&](EntityId id) { return !entities[id].is_alive; };
	std::erase_if(movable_entities, [&](EntityId id) { return !entities[id].is_on_map(); });
	std::erase_if(buildings, is_dead);
	std::erase_if(gates, is_dead);
}

bool World::is_blocking(const Entity& entity) const
{
	const EntityType& type = get_type(entity);
	return type.speed == Fixed() && (type.is_obstacle || (type.is_gate && (entity.is_gate_tower || entity.is_locked)));
}

void World::update_obstacle(const Entity& entity, bool is_added)
{
	if (!is_blocking(entity)) return;
	const EntityType& type = get_type(entity);
	const Vec2 first = get_first_cell(entity.position, type.size);
	const auto change = [&](NavGrid& nav)
	{
		if (is_added) nav.add_obstacle(first.x.floor(), first.y.floor(), type.size);
		else nav.remove_obstacle(first.x.floor(), first.y.floor(), type.size);
	};
	change(grid);
	if (forest_grid && (type.is_building || type.resource != Resource::Wood)) change(*forest_grid);
	if (water_grid) change(*water_grid);
	has_grid_changed = true;
	has_new_obstacle = has_new_obstacle || is_added;
}

void World::sort_into_cells()
{
	const auto get_cell = [&](EntityId id) { return *grid.find_cell(entities[id].position); };
	std::ranges::fill(first_in_cell, 0);
	for (const EntityId id : movable_entities) first_in_cell[get_cell(id) + 1]++;
	for (std::size_t i = 1; i < first_in_cell.size(); i++) first_in_cell[i] += first_in_cell[i - 1];
	sorted_entities.resize(movable_entities.size());
	// the ends of the ranges become their starts, so the range of a cell then starts at the entry after its own
	for (std::size_t i = movable_entities.size(); i-- > 0;) sorted_entities[--first_in_cell[get_cell(movable_entities[i]) + 1]] = movable_entities[i];
}

std::span<const EntityId> World::get_movable_in_cell(CellIndex cell) const
{
	const std::size_t first = first_in_cell[std::size_t(cell) + 1];
	const std::size_t end = std::size_t(cell) + 2 < first_in_cell.size() ? first_in_cell[std::size_t(cell) + 2] : sorted_entities.size();
	return std::span(sorted_entities).subspan(first, end - first);
}

// Whoever has neither a wonder, buildings that train units nor units that could build or fight is out.
void World::update_defeats()
{
	std::vector<bool> has_anything(players.size());
	for (const EntityId id : buildings)
	{
		if (is_producer[entities[id].type] || rules.types[entities[id].type].is_wonder) has_anything[entities[id].player] = true;
	}
	const auto count_unit = [&](EntityId id)
	{
		const EntityType& type = get_type(entities[id]);
		if (type.is_worker || type.damage > 0) has_anything[entities[id].player] = true;
	};
	for (const EntityId id : movable_entities)
	{
		count_unit(id);
		std::ranges::for_each(entities[id].passengers, count_unit);
	}
	for (std::size_t i = 1; i < players.size(); i++) players[i].is_defeated = !has_anything[i];
}

void World::update_wonders()
{
	std::vector<bool> has_wonder(players.size());
	for (const EntityId id : buildings)
	{
		if (entities[id].is_alive && entities[id].ticks_to_build == 0 && rules.types[entities[id].type].is_wonder) has_wonder[entities[id].player] = true;
	}
	for (std::size_t i = 0; i < players.size(); i++) players[i].wonder_ticks = has_wonder[i] ? players[i].wonder_ticks + uint32_t(defeat_interval) : 0;
}
} // namespace sim
