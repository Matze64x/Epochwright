#include <algorithm>
#include <map>
#include <optional>

#include "sim/world.hpp"

namespace sim
{
namespace
{
// the part of its hit points that a frenzy costs
constexpr uint32_t frenzy_price = 4;
constexpr uint32_t ticks_to_explode = 10 * ticks_per_second;

// so that a position is always on the map
} // namespace

void World::execute(const MoveCommand& command)
{
	// what flies has no area, as it can go everywhere
	std::map<std::pair<uint32_t, uint32_t>, std::vector<EntityId>> groups;
	const Vec2 target = clamp_to_map(grid, command.target);
	const std::vector<EntityId> selected = select_entities(command.player, command.entities);
	Fixed pace;
	Fixed fastest;
	for (const EntityId id : selected)
	{
		const EntityType& type = get_type(entities[id]);
		uint32_t area = NavGrid::no_area;
		if (type.medium != Medium::Air)
		{
			const NavGrid& nav = get_grid(type);
			const std::optional<CellIndex> cell = nav.find_closest_of_kind(entities[id].position, type.medium == Medium::Water ? Terrain::Water : Terrain::Land);
			// what was built in this tick has no area yet
			if (!cell || nav.get_area(*cell) == NavGrid::no_area) continue;
			area = nav.get_area(*cell);
		}
		const NavGrid* const nav = &get_grid(type);
		groups[{nav == &grid ? 0 : water_grid && nav == &*water_grid ? 2 : 1, area}].push_back(id);
		if (type.is_plane) continue;
		pace = pace == Fixed() ? type.speed : std::min(pace, type.speed);
		fastest = std::max(fastest, type.speed);
	}
	if (!command.formation.keeps_pace || pace == fastest) pace = Fixed();
	for (const auto& [key, group] : groups)
	{
		const NavGrid& nav = key.first == 0 ? grid : key.first == 1 ? *forest_grid : *water_grid;
		std::vector<Vec2> starts;
		for (const EntityId id : group) starts.push_back(command.is_queued ? get_last_position(entities[id]) : entities[id].position);
		const std::vector<Vec2> places = find_places(group, starts, nav, key.second, target, command.formation);
		std::vector<EntityId> leaving;
		std::vector<Vec2> their_places;
		for (std::size_t i = 0; i < group.size(); i++)
		{
			Entity& entity = entities[group[i]];
			const bool attacks = (command.attacks || command.patrols) && get_type(entity).damage > 0;
			const QueuedOrder::Kind kind = command.patrols ? QueuedOrder::Kind::Patrol : attacks ? QueuedOrder::Kind::AttackMove : QueuedOrder::Kind::Move;
			if (command.patrols || (command.is_queued && is_busy(entity)))
			{
				add_order(group[i], {.kind = kind, .position = places[i], .pace = pace}, command.is_queued);
				continue;
			}
			forget_orders(entity);
			set_order(entity, attacks ? Order::AttackMove : Order::Move);
			entity.pace = pace;
			leaving.push_back(group[i]);
			their_places.push_back(places[i]);
		}
		// they find their ways together
		if (!leaving.empty()) send_group(leaving, their_places, nav, key.second);
		for (const EntityId id : leaving)
		{
			if (entities[id].order == Order::AttackMove) entities[id].attack_move_destination = entities[id].destination;
		}
	}
}

void World::execute(const StopCommand& command)
{
	for (const EntityId id : select_entities(command.player, command.entities))
	{
		forget_orders(entities[id]);
		set_order(entities[id], Order::Idle);
	}
}

void World::execute(const InteractCommand& command)
{
	if (command.target >= entities.size() || !entities[command.target].is_on_map()) return;
	for (const EntityId id : select_entities(command.player, command.entities)) add_order(id, {.kind = QueuedOrder::Kind::Interact, .position = entities[command.target].position, .target = command.target}, command.is_queued);
}

void World::execute(const UnloadCommand& command)
{
	const Vec2 target = clamp_to_map(grid, command.target);
	for (const EntityId id : select_entities(command.player, command.entities))
	{
		const bool can_unload = !entities[id].passengers.empty() && get_type(entities[id]).hangar_capacity == 0;
		if (can_unload) add_order(id, {.kind = QueuedOrder::Kind::Unload, .position = target}, command.is_queued);
	}
}

void World::execute(const BuildCommand& command)
{
	if (command.tech >= rules.techs.size() || command.player >= players.size()) return;
	const Tech& tech = rules.techs[command.tech];
	if (!tech.type || !rules.types[*tech.type].is_building || !can_afford(command.player, get_costs(command.player, tech))) return;
	const uint32_t type_index = *get_created_type(command.player, tech);
	const EntityType& type = rules.types[type_index];
	if (type.is_bridge)
	{
		const std::optional<Bridge> bridge = find_bridge(clamp_to_map(grid, command.position), command.direction);
		if (!bridge || !can_build_bridge(*bridge) || check_territory(command.player, type, bridge->middle) != TerritoryCheck::Allowed) return;
		std::vector<EntityId> workers = select_entities(command.player, command.entities);
		std::erase_if(workers, [&](EntityId id)
		{
			const Entity& worker = entities[id];
			return !get_type(worker).is_worker || !is_available(command.player, command.tech, worker.type) || (!can_reach(worker, bridge->middle - bridge->span, 1) && !can_reach(worker, bridge->middle + bridge->span, 1));
		});
		if (workers.empty()) return;
		pay(command.player, get_costs(command.player, tech));
		const EntityId id = add_bridge(type_index, command.player, *bridge);
		entities[id].total_ticks_to_build = std::max(get_ticks(command.player, tech), 1u);
		entities[id].ticks_to_build = entities[id].total_ticks_to_build;
		entities[id].hit_points = 1;
		for (const EntityId worker : workers) add_order(worker, {.kind = QueuedOrder::Kind::Interact, .position = bridge->middle, .target = id}, command.is_queued);
		return;
	}
	const Vec2 position = align_building(type, clamp_to_map(grid, command.position));
	if (!grid.find_cell(position) || !(type.is_gate ? can_build_gate(command.player, type, position, command.direction) : can_build_at(type, position, command.direction) || can_replace_wall(command.player, type, position))) return;
	if (check_territory(command.player, type, position) != TerritoryCheck::Allowed) return;
	std::vector<EntityId> workers = select_entities(command.player, command.entities);
	std::erase_if(workers, [&](EntityId id) { return !get_type(entities[id]).is_worker || !is_available(command.player, command.tech, entities[id].type) || !can_reach(entities[id], position, rules.types[type_index].size); });
	if (workers.empty()) return;
	pay(command.player, get_costs(command.player, tech));
	if (type.replaces_walls) clear_wall(command.player, position);
	const EntityId id = type.is_gate ? add_gate(type_index, command.player, position, command.direction) : add_entity(type_index, command.player, position, get_building_facing(command.direction));
	entities[id].total_ticks_to_build = std::max(get_ticks(command.player, tech), 1u);
	entities[id].ticks_to_build = entities[id].total_ticks_to_build;
	entities[id].hit_points = 1;
	update_gate(id);
	for (const EntityId worker : workers) add_order(worker, {.kind = QueuedOrder::Kind::Interact, .position = position, .target = id}, command.is_queued);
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
	std::vector<uint32_t>& queue = building->queue;
	// something may have been finished meanwhile
	std::size_t index = std::min<std::size_t>(command.index, queue.size() - 1);
	while (index > 0 && queue[index] != command.tech) index--;
	if (queue[index] != command.tech) return;
	const Resources costs = get_costs(command.player, rules.techs[queue[index]]);
	for (std::size_t i = 0; i < resource_count; i++) players[command.player].resources[i] += costs[i];
	queue.erase(queue.begin() + std::ptrdiff_t(index));
	if (index == 0) building->queue_ticks = 0;
}

void World::execute(const RallyCommand& command)
{
	Entity* const building = find_building(command.player, command.building);
	if (!building) return;
	building->rally_point = clamp_to_map(grid, command.target);
	building->rally_target.reset();
	if (command.target_entity < entities.size() && entities[command.target_entity].is_on_map() && command.target_entity != command.building) building->rally_target = command.target_entity;
}

std::vector<EntityId> World::select_entities(PlayerId player, std::span<const EntityId> ids) const
{
	std::vector<EntityId> selected;
	for (const EntityId id : ids)
	{
		if (id < entities.size() && (entities[id].is_on_map() || is_in_hangar(entities[id])) && entities[id].player == player && !entities[id].is_frozen && entities[id].warp_ticks == 0 && get_type(entities[id]).speed > Fixed()) selected.push_back(id);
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
	if (command.player == 0 || command.receiver == 0 || command.player == command.receiver || command.player >= players.size() || command.receiver >= players.size() || command.resource >= rules.resource_count) return;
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
		for (std::size_t i = 0; i < rules.resource_count; i++)
		{
			uint32_t& amount = target.resources[i];
			if (!rules.is_unused[i]) amount += std::min(command.value, max_resources - std::min(amount, max_resources));
		}
		break;
	case Cheat::NextEpoch:
	{
		const auto is_epoch = [&](uint32_t tech) { return rules.techs[tech].advances_epoch(); };
		if (target.epoch >= rules.last_epoch || std::ranges::none_of(rules.techs, [&](const Tech& tech) { return tech.advances_epoch() && tech.first_epoch <= target.epoch && target.epoch <= tech.last_epoch; })) return;
		advance_epoch(command.target);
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
			if (type.is_bridge || type.is_road) return;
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
	if (skills.ability == Ability::None || !entity.is_alive || entity.ticks_to_build > 0 || entity.disabled_ticks > 0 || entity.ability_ticks > 0 || entity.is_frozen || entity.warp_ticks > 0) return false;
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
	forget_orders(entity);
	set_order(entity, Order::Idle);
	players[entity.player].population += new_type.population - old_type.population;
	entity.hit_points = std::max(uint32_t(uint64_t(entity.hit_points) * new_type.hit_points / std::max(old_type.hit_points, 1u)), 1u);
	entity.carried_resource.reset();
	entity.carried_amount = 0;
	max_radius = std::max(max_radius, new_type.radius);
	entity.type = new_index;
}

bool World::teleport(EntityId id, Vec2 target, Fixed range, uint32_t max_count)
{
	constexpr Fixed reach = Fixed::from_int(4);
	const Entity& building = entities[id];
	if (get_length(target - building.position) > range) return false;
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
	if (passengers.size() > max_count) passengers.resize(max_count);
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
		forget_orders(entity);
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
			entity.queue_ticks = entity.total_queue_ticks = get_ticks(command.player, rules.techs[entity.queue.front()], entity.type);
			entity.ability_ticks = 30 * ticks_per_second;
			break;
		case Ability::DropTroops:
			forget_orders(entity);
			set_order(entity, Order::Unload);
			entity.unload_target = target;
			entity.destination = target;
			break;
		case Ability::Teleport:
			if (teleport(id, target, skills.teleport_range, skills.teleported_units)) entities[id].ability_ticks = get_type(entities[id]).ticks_between_attacks;
			break;
		}
	}
}

void World::execute(const ExchangeCommand& command)
{
	const Entity* const market = find_building(command.player, command.market);
	if (!market || !get_type(*market).is_market || command.resource >= rules.resource_count || rules.is_unused[command.resource] || command.resource == uint32_t(Resource::Gold)) return;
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
