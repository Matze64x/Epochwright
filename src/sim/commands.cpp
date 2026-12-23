#include <algorithm>
#include <map>
#include <optional>

#include "sim/world.hpp"

namespace sim
{
namespace
{
// what a cheat fills up to
constexpr uint32_t max_resources = 1000000;
constexpr std::size_t max_queue_length = 10;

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
	std::map<uint32_t, std::vector<EntityId>> groups;
	const Vec2 target = clamp_to_map(grid, command.target);
	for (const EntityId id : select_entities(command.player, command.entities))
	{
		Entity& entity = entities[id];
		const EntityType& type = get_type(entity);
		uint32_t area = NavGrid::no_area;
		if (type.medium != Medium::Air)
		{
			const std::optional<CellIndex> cell = grid.find_closest_of_kind(entity.position, type.medium == Medium::Water ? Terrain::Water : Terrain::Land);
			// what was built in this tick has no area yet
			if (!cell || grid.get_area(*cell) == NavGrid::no_area) continue;
			area = grid.get_area(*cell);
		}
		set_order(entity, command.attacks && type.damage > 0 ? Order::AttackMove : Order::Move);
		groups[area].push_back(id);
	}
	for (const auto& [area, group] : groups)
	{
		move_group(group, area, target);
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
	const EntityType& type = rules.types[*tech.type];
	const Vec2 position = align_building(type, clamp_to_map(grid, command.position));
	if (!grid.find_cell(position) || !(type.is_gate ? can_build_gate(command.player, type, position, command.direction) : can_build_at(type, position, command.direction))) return;
	std::vector<EntityId> workers = select_entities(command.player, command.entities);
	std::erase_if(workers, [&](EntityId id) { return !get_type(entities[id]).is_worker || !is_available(command.player, tech, entities[id].type) || !can_reach(entities[id], position, rules.types[*tech.type].size); });
	if (workers.empty()) return;
	pay(command.player, get_costs(command.player, tech));
	const EntityId id = type.is_gate ? add_gate(*tech.type, command.player, position, command.direction) : add_entity(*tech.type, command.player, position, get_building_facing(command.direction));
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
	if (!is_available(command.player, tech, building->type) || !can_afford(command.player, get_costs(command.player, tech))) return;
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
		if (id < entities.size() && (entities[id].is_on_map() || is_in_hangar(entities[id])) && entities[id].player == player && get_type(entities[id]).speed > Fixed()) selected.push_back(id);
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
