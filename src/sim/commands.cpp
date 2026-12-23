#include <algorithm>
#include <map>
#include <optional>

#include "sim/world.hpp"

namespace sim
{
namespace
{
constexpr std::size_t max_queue_length = 10;
// the part of its hit points that a frenzy costs
constexpr uint32_t frenzy_price = 4;
constexpr uint32_t ticks_to_explode = 10 * ticks_per_second;

// so that a position is always on the map
Vec2 clamp_to_map(const NavGrid& grid, Vec2 position)
{
	const Fixed largest = Fixed::from_int(grid.get_size()) - Fixed::from_raw(1);
	return {std::clamp(position.x, Fixed(), largest), std::clamp(position.y, Fixed(), largest)};
}
} // namespace

void World::execute(const MoveCommand& command)
{
	// what flies has no area, as it can go everywhere
	std::map<std::pair<bool, uint32_t>, std::vector<EntityId>> groups;
	const Vec2 target = clamp_to_map(grid, command.target);
	for (const EntityId id : select_entities(command.player, command.entities))
	{
		Entity& entity = entities[id];
		const EntityType& type = get_type(entity);
		uint32_t area = NavGrid::no_area;
		if (type.medium != Medium::Air)
		{
			const NavGrid& nav = get_grid(type);
			const std::optional<CellIndex> cell = nav.find_closest_of_kind(entity.position, type.medium == Medium::Water ? Terrain::Water : Terrain::Land);
			// what was built in this tick has no area yet
			if (!cell || nav.get_area(*cell) == NavGrid::no_area) continue;
			area = nav.get_area(*cell);
		}
		set_order(entity, command.attacks && type.damage > 0 ? Order::AttackMove : Order::Move);
		groups[{&get_grid(type) != &grid, area}].push_back(id);
	}
	for (const auto& [key, group] : groups)
	{
		move_group(group, key.first ? *forest_grid : grid, key.second, target);
		for (const EntityId id : group)
		{
			if (entities[id].order == Order::AttackMove) entities[id].attack_move_destination = entities[id].destination;
		}
	}
}

void World::execute(const StopCommand& command)
{
	for (const EntityId id : select_entities(command.player, command.entities)) set_order(entities[id], Order::Idle);
}

void World::execute(const InteractCommand& command)
{
	if (command.target >= entities.size() || !entities[command.target].is_on_map()) return;
	Entity& target = entities[command.target];
	const EntityType& target_type = get_type(target);
	for (const EntityId id : select_entities(command.player, command.entities))
	{
		Entity& entity = entities[id];
		const EntityType& type = get_type(entity);
		if (can_attack(entity, target)) set_order(entity, Order::Attack, command.target);
		else if (!type.is_worker && can_hurt(entity, target)) set_order(entity, Order::Attack, command.target);
		else if (target_type.capacity > 0 && target.player == command.player && type.medium == Medium::Land)
		{
			if (target.passengers.size() >= target_type.capacity) continue;
			set_order(entity, Order::Board, command.target);
			// ships come to the coast
			if (target.order != Order::Idle) continue;
			set_order(target, Order::Move);
			move_to(target, entity.position);
		}
		else if (type.is_plane)
		{
			if (is_in_hangar(entity) || !is_hangar_for(entity, command.target)) continue;
			set_order(entity, Order::Idle);
			entity.is_going_home = true;
			entity.home = command.target;
		}
		else if (!type.is_worker) continue;
		else if (target.player == command.player && target_type.is_building && (target.ticks_to_build > 0 || target.hit_points < target_type.hit_points)) set_order(entity, Order::Build, command.target);
		else if (target_type.resource && (target_type.medium == Medium::Water) == (type.medium == Medium::Water) && (target.player == 0 || target.player == command.player)) start_gathering(id, command.target);
		else if (target.player == command.player && entity.carried_resource && entity.carried_amount > 0 && target_type.accepts[std::size_t(*entity.carried_resource)])
		{
			// afterwards it goes on with what it did
			if (entity.order != Order::Gather) set_order(entity, Order::Gather, command.target);
			entity.approach_attempts = 0;
			entity.is_returning = true;
			stop(entity);
		}
	}
}

void World::execute(const UnloadCommand& command)
{
	const Vec2 target = clamp_to_map(grid, command.target);
	for (const EntityId id : select_entities(command.player, command.entities))
	{
		Entity& entity = entities[id];
		if (entity.passengers.empty() || get_type(entity).hangar_capacity > 0) continue;
		set_order(entity, Order::Unload);
		entity.unload_target = target;
		const std::optional<CellIndex> landing = grid.find_closest_of_kind(target, Terrain::Land);
		if (landing) move_to(entity, grid.get_center(*landing));
	}
}

void World::execute(const BuildCommand& command)
{
	if (command.tech >= rules.techs.size() || command.player >= players.size()) return;
	const Tech& tech = rules.techs[command.tech];
	if (!tech.type || !rules.types[*tech.type].is_building || !can_afford(command.player, get_costs(command.player, tech))) return;
	const uint32_t type_index = *get_created_type(command.player, tech);
	const EntityType& type = rules.types[type_index];
	const Vec2 position = align_building(type, clamp_to_map(grid, command.position));
	if (!grid.find_cell(position) || !(type.is_gate ? can_build_gate(command.player, type, position, command.direction) : can_build_at(type, position, command.direction))) return;
	std::vector<EntityId> workers = select_entities(command.player, command.entities);
	std::erase_if(workers, [&](EntityId id) { return !get_type(entities[id]).is_worker || !is_available(command.player, command.tech, entities[id].type) || !can_reach(entities[id], position, rules.types[type_index].size); });
	if (workers.empty()) return;
	pay(command.player, get_costs(command.player, tech));
	const EntityId id = type.is_gate ? add_gate(type_index, command.player, position, command.direction) : add_entity(type_index, command.player, position, get_building_facing(command.direction));
	entities[id].total_ticks_to_build = std::max(get_ticks(command.player, tech), 1u);
	entities[id].ticks_to_build = entities[id].total_ticks_to_build;
	entities[id].hit_points = 1;
	update_gate(id);
	for (const EntityId worker : workers) set_order(entities[worker], Order::Build, id);
}

void World::execute(const TrainCommand& command)
{
	Entity* const building = find_building(command.player, command.building);
	if (!building || command.tech >= rules.techs.size() || building->queue.size() >= max_queue_length) return;
	const Tech& tech = rules.techs[command.tech];
	if (!is_available(command.player, command.tech, building->type) || !can_afford(command.player, get_costs(command.player, tech))) return;
	if (tech.type && rules.types[*tech.type].is_building) return;
	// only once at a time
	if (!tech.type && std::ranges::any_of(entities, [&](const Entity& entity) { return entity.is_alive && entity.player == command.player && std::ranges::contains(entity.queue, command.tech); })) return;
	pay(command.player, get_costs(command.player, tech));
	building->queue.push_back(command.tech);
}

void World::abandon(EntityId id)
{
	const Entity& foundation = entities[id];
	const auto origin = std::ranges::find(rules.techs, std::optional(foundation.type), &Tech::type);
	const Resources costs = origin == rules.techs.end() ? Resources() : get_costs(foundation.player, *origin);
	for (std::size_t i = 0; i < resource_count; i++) players[foundation.player].resources[i] += uint32_t(uint64_t(costs[i]) * foundation.ticks_to_build / foundation.total_ticks_to_build);
	remove_entity(id);
}

void World::execute(const StanceCommand& command)
{
	if (uint32_t(command.stance) >= stance_count) return;
	for (const EntityId id : select_entities(command.player, command.entities))
	{
		Entity& entity = entities[id];
		entity.stance = command.stance;
		// what it does on its own may not fit anymore
		if (entity.order == Order::Attack && entity.is_target_automatic && !has_free_hand(entity)) set_order(entity, Order::Idle);
	}
}

void World::execute(const DestroyCommand& command)
{
	// nature belongs to nobody
	if (command.player == 0) return;
	for (const EntityId id : command.entities)
	{
		if (id >= entities.size()) continue;
		const Entity& entity = entities[id];
		if (!entity.is_alive || entity.player != command.player || get_type(entity).hit_points == 0) continue;
		if (entity.ticks_to_build > 0) abandon(id);
		else remove_entity(id);
	}
}

void World::execute(const CancelCommand& command)
{
	if (command.building >= entities.size()) return;
	if (const Entity& foundation = entities[command.building]; foundation.is_alive && foundation.player == command.player && foundation.ticks_to_build > 0)
	{
		abandon(command.building);
		return;
	}
	Entity* const building = find_building(command.player, command.building);
	if (!building || building->queue.empty()) return;
	const Resources costs = get_costs(command.player, rules.techs[building->queue.back()]);
	for (std::size_t i = 0; i < resource_count; i++) players[command.player].resources[i] += costs[i];
	building->queue.pop_back();
	if (building->queue.empty()) building->queue_ticks = 0;
}

void World::execute(const RallyCommand& command)
{
	if (Entity* const building = find_building(command.player, command.building)) building->rally_point = clamp_to_map(grid, command.target);
}

std::vector<EntityId> World::select_entities(PlayerId player, std::span<const EntityId> ids) const
{
	std::vector<EntityId> selected;
	for (const EntityId id : ids)
	{
		if (id < entities.size() && (entities[id].is_on_map() || is_in_hangar(entities[id])) && entities[id].player == player && !entities[id].is_frozen && get_type(entities[id]).speed > Fixed()) selected.push_back(id);
	}
	std::ranges::sort(selected);
	const auto duplicates = std::ranges::unique(selected);
	selected.erase(duplicates.begin(), duplicates.end());
	return selected;
}

Entity* World::find_building(PlayerId player, EntityId id)
{
	if (id >= entities.size()) return nullptr;
	Entity& entity = entities[id];
	return entity.is_alive && entity.player == player && (get_type(entity).is_building || get_type(entity).hangar_capacity > 0) && entity.ticks_to_build == 0 ? &entity : nullptr;
}

void World::execute(const ImproveCommand& command)
{
	if (command.player >= players.size() || command.stat >= stat_count) return;
	const std::optional<Resources> costs = get_improvement_costs(command.player, command.type, command.stat);
	if (!costs || !can_afford(command.player, *costs)) return;
	pay(command.player, *costs);
	players[command.player].improvement_levels[command.type][command.stat]++;
	improve_type(command.player, command.type);
}

void World::execute(const TributeCommand& command)
{
	if (command.player == 0 || command.receiver == 0 || command.player == command.receiver || command.player >= players.size() || command.receiver >= players.size() || command.resource >= resource_count) return;
	uint32_t& own = players[command.player].resources[command.resource];
	uint32_t& other = players[command.receiver].resources[command.resource];
	const uint32_t amount = std::min({command.amount, own, max_resources - std::min(other, max_resources)});
	own -= amount;
	other += amount;
	if (script) script_state.players[command.receiver].tribute[command.resource] += amount;
}

void World::execute(const SelectCommand& command)
{
	if (script && command.player < script_state.players.size()) script_state.players[command.player].selection = command.entities;
}

void World::execute(const CheatCommand& command)
{
	// nature doesn't cheat
	if (command.target == 0 || command.target >= players.size()) return;
	Player& target = players[command.target];
	switch (command.cheat)
	{
	case Cheat::Resources:
		for (uint32_t& amount : target.resources) amount += std::min(command.value, max_resources - std::min(amount, max_resources));
		break;
	case Cheat::NextEpoch:
	{
		const auto is_epoch = [&](uint32_t tech) { return rules.techs[tech].advances_epoch(); };
		if (std::ranges::none_of(rules.techs, [&](const Tech& tech) { return tech.advances_epoch() && tech.first_epoch <= target.epoch && target.epoch <= tech.last_epoch; })) return;
		target.epoch++;
		// it would lead to the one after that
		for (const EntityId id : buildings)
		{
			Entity& building = entities[id];
			if (building.player != command.target || building.queue.empty()) continue;
			if (is_epoch(building.queue.front())) building.queue_ticks = 0;
			std::erase_if(building.queue, is_epoch);
		}
		break;
	}
	case Cheat::FastWork: target.works_fast = command.value != 0; break;
	case Cheat::Create:
	{
		if (command.value >= rules.types.size()) return;
		const EntityType& type = rules.types[command.value];
		Vec2 position = clamp_to_map(grid, command.position);
		if (type.is_building)
		{
			position = align_building(type, position);
			if (type.is_gate)
			{
				if (can_build_gate(command.target, type, position, 0)) add_gate(command.value, command.target, position, 0);
				return;
			}
			if (!grid.find_cell(position) || !can_build_at(type, position)) return;
		}
		else if (type.medium != Medium::Air)
		{
			const std::optional<CellIndex> cell = grid.find_closest_of_kind(position, type.medium == Medium::Water ? Terrain::Water : Terrain::Land);
			if (!cell) return;
			position = grid.get_center(*cell);
		}
		else if (!grid.find_cell(position)) return;
		add_entity(command.value, command.target, position, get_building_facing(0));
		break;
	}
	case Cheat::Defeat:
		for (EntityId id = 0; id < entities.size(); id++)
		{
			if (entities[id].player == command.target) remove_entity(id);
		}
		break;
	}
}

void World::pay(PlayerId player, const Resources& costs)
{
	Resources& resources = players[player].resources;
	// only what can be swapped may be missing
	uint32_t missing = 0;
	for (std::size_t i = 0; i < resource_count; i++)
	{
		const uint32_t paid = std::min(costs[i], resources[i]);
		resources[i] -= paid;
		missing += costs[i] - paid;
	}
	for (const Resource resource : {Resource::Gold, Resource::Iron})
	{
		const uint32_t paid = std::min(missing, resources[std::size_t(resource)]);
		resources[std::size_t(resource)] -= paid;
		missing -= paid;
	}
}

Resources World::get_ability_costs(const Entity& entity) const
{
	const Skills& skills = get_type(entity).skills;
	Resources costs = skills.ability_costs;
	if (skills.ability != Ability::Hurry || entity.queue.empty()) return costs;
	const Resources usual = get_costs(entity.player, rules.techs[entity.queue.front()]);
	for (std::size_t i = 0; i < resource_count; i++) costs[i] += usual[i] / 2;
	return costs;
}

bool World::can_use_ability(const Entity& entity) const
{
	const Skills& skills = get_type(entity).skills;
	const uint32_t epoch = players[entity.player].epoch;
	if (skills.ability == Ability::None || !entity.is_alive || entity.ticks_to_build > 0 || entity.disabled_ticks > 0 || entity.ability_ticks > 0) return false;
	if (epoch < skills.first_ability_epoch || epoch > skills.last_ability_epoch) return false;
	if (skills.ability == Ability::Hurry && (entity.queue.empty() || !rules.techs[entity.queue.front()].type)) return false;
	if (skills.ability == Ability::Frenzy && entity.hit_points <= get_type(entity).hit_points / frenzy_price) return false;
	if (skills.ability != Ability::DropTroops && !entity.is_on_map()) return false;
	return can_afford(entity.player, get_ability_costs(entity));
}

void World::draft(EntityId id)
{
	Entity& entity = entities[id];
	const uint32_t new_index = get_current_type(entity.player, get_type(entity).skills.ability_type);
	const EntityType& old_type = get_type(entity);
	const EntityType& new_type = get_type(entity.player, new_index);
	set_order(entity, Order::Idle);
	players[entity.player].population += new_type.population - old_type.population;
	entity.hit_points = std::max(uint32_t(uint64_t(entity.hit_points) * new_type.hit_points / std::max(old_type.hit_points, 1u)), 1u);
	entity.carried_resource.reset();
	entity.carried_amount = 0;
	max_radius = std::max(max_radius, new_type.radius);
	entity.type = new_index;
}

bool World::teleport(EntityId id, Vec2 target)
{
	constexpr Fixed reach = Fixed::from_int(4);
	const Entity& building = entities[id];
	const Skills& skills = get_type(building).skills;
	if (get_length(target - building.position) > skills.teleport_range) return false;
	const std::optional<CellIndex> goal = grid.find_closest_of_kind(target, Terrain::Land);
	// what was built or destroyed in this tick changes the areas
	if (!goal || grid.get_area(*goal) == NavGrid::no_area || get_length(grid.get_center(*goal) - target) > reach) return false;
	std::vector<EntityId> passengers;
	for (const EntityId other : movable_entities)
	{
		const Entity& entity = entities[other];
		if (entity.is_on_map() && entity.player == building.player && get_type(entity).medium == Medium::Land && get_distance(building, entity) <= reach) passengers.push_back(other);
	}
	// the closest first
	std::ranges::sort(passengers, {}, [&](EntityId other) { return std::pair(get_distance(building, entities[other]), other); });
	if (passengers.size() > skills.teleported_units) passengers.resize(skills.teleported_units);
	const uint32_t area = grid.get_area(*goal);
	const Vec2 middle = grid.get_center(*goal);
	// each on a cell of its own, in growing squares
	std::vector<Vec2> places;
	for (int64_t distance = 0; distance <= reach.floor() && places.size() < passengers.size(); distance++)
	{
		for (int64_t y = -distance; y <= distance; y++)
		{
			for (int64_t x = -distance; x <= distance; x++)
			{
				if (std::max(std::abs(x), std::abs(y)) != distance) continue;
				const std::optional<CellIndex> cell = grid.find_cell(middle + Vec2{Fixed::from_int(x), Fixed::from_int(y)});
				if (cell && grid.get_area(*cell) == area) places.push_back(grid.get_center(*cell));
			}
		}
	}
	for (std::size_t i = 0; i < std::min(places.size(), passengers.size()); i++)
	{
		Entity& entity = entities[passengers[i]];
		set_order(entity, Order::Idle);
		entity.position = places[i];
		entity.previous_position = places[i];
	}
	return !passengers.empty();
}

void World::execute(const AbilityCommand& command)
{
	// the map's distances to missiles that cross it
	constexpr Fixed missile_speed = Fixed::from_ratio(8, ticks_per_second);
	const Vec2 target = clamp_to_map(grid, command.target);
	std::vector<EntityId> users = command.entities;
	std::ranges::sort(users);
	const auto duplicates = std::ranges::unique(users);
	users.erase(duplicates.begin(), duplicates.end());
	for (const EntityId id : users)
	{
		if (id >= entities.size() || command.player == 0 || entities[id].player != command.player || !can_use_ability(entities[id])) continue;
		Entity& entity = entities[id];
		const Skills skills = get_type(entity).skills;
		pay(command.player, get_ability_costs(entity));
		// shots move on in the same tick
		switch (skills.ability)
		{
		case Ability::None: break;
		case Ability::Frenzy:
			entity.hit_points -= get_type(entity).hit_points / frenzy_price;
			entity.effect_ticks = 20 * ticks_per_second;
			entity.ability_ticks = 60 * ticks_per_second;
			break;
		case Ability::Draft: draft(id); break;
		case Ability::PlantBomb:
			shots.push_back({.attacker = id, .target = id, .target_position = entity.position, .ticks_left = ticks_to_explode + 1, .total_ticks = ticks_to_explode, .hits_place = true, .start = entity.position, .weapon_type = skills.ability_type});
			entity.ability_ticks = 60 * ticks_per_second;
			break;
		case Ability::LaunchMissile:
		{
			const uint32_t ticks = std::max(uint32_t((get_length(target - entity.position) / missile_speed).floor()), uint32_t(3 * ticks_per_second));
			shots.push_back({.attacker = id, .target = id, .target_position = target, .ticks_left = ticks + 1, .total_ticks = ticks, .hits_place = true, .weapon_type = skills.ability_type});
			entity.ability_ticks = 120 * ticks_per_second;
			break;
		}
		case Ability::Cloak:
			entity.effect_ticks = 60 * ticks_per_second;
			entity.ability_ticks = 180 * ticks_per_second;
			break;
		case Ability::Hurry:
			entity.queue_ticks = get_ticks(command.player, rules.techs[entity.queue.front()], entity.type);
			entity.ability_ticks = 30 * ticks_per_second;
			break;
		case Ability::DropTroops:
			set_order(entity, Order::Unload);
			entity.unload_target = target;
			entity.destination = target;
			break;
		case Ability::Teleport:
			if (teleport(id, target)) entities[id].ability_ticks = get_type(entities[id]).ticks_between_attacks;
			break;
		}
	}
}

void World::execute(const ExchangeCommand& command)
{
	const Entity* const market = find_building(command.player, command.market);
	if (!market || !get_type(*market).is_market || command.resource >= resource_count || command.resource == uint32_t(Resource::Gold)) return;
	Resources& resources = players[command.player].resources;
	uint32_t& gold = resources[std::size_t(Resource::Gold)];
	uint32_t& other = resources[command.resource];
	if (command.is_sale)
	{
		if (other < exchanged_amount || gold > max_resources - gold_per_sale) return;
		other -= exchanged_amount;
		gold += gold_per_sale;
	}
	else
	{
		if (gold < gold_per_purchase || other > max_resources - exchanged_amount) return;
		gold -= gold_per_purchase;
		other += exchanged_amount;
	}
}
} // namespace sim
