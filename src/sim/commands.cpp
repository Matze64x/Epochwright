#include <algorithm>
#include <map>
#include <optional>

#include "sim/world.hpp"

namespace sim
{
namespace
{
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
		const EntityType& type = rules.types[entity.type];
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
	if (command.target >= entities.size() || !entities[command.target].is_alive) return;
	const Entity& target = entities[command.target];
	const EntityType& target_type = rules.types[target.type];
	for (const EntityId id : select_entities(command.player, command.entities))
	{
		Entity& entity = entities[id];
		const EntityType& type = rules.types[entity.type];
		if (can_attack(entity, target)) set_order(entity, Order::Attack, command.target);
		else if (!type.is_worker) continue;
		else if (target.player == command.player && target_type.is_building && (target.ticks_to_build > 0 || target.hit_points < target_type.hit_points)) set_order(entity, Order::Build, command.target);
		else if (target_type.resource && (target.player == 0 || target.player == command.player)) set_order(entity, Order::Gather, command.target);
		else if (target.player == command.player && entity.carried_resource && target_type.accepts[std::size_t(*entity.carried_resource)] && entity.order == Order::Gather)
		{
			entity.is_returning = true;
			stop(entity);
		}
	}
}

void World::execute(const BuildCommand& command)
{
	if (command.tech >= rules.techs.size() || command.player >= players.size()) return;
	const Tech& tech = rules.techs[command.tech];
	if (!tech.type || !rules.types[*tech.type].is_building || !can_afford(command.player, tech)) return;
	const Vec2 position = align_building(rules.types[*tech.type], clamp_to_map(grid, command.position));
	if (!grid.find_cell(position) || !can_build_at(rules.types[*tech.type], position)) return;
	std::vector<EntityId> workers = select_entities(command.player, command.entities);
	std::erase_if(workers, [&](EntityId id) { return !rules.types[entities[id].type].is_worker || !is_available(command.player, tech, entities[id].type); });
	if (workers.empty()) return;
	pay(command.player, tech);
	const EntityId id = add_entity(*tech.type, command.player, position, {Fixed::from_int(1), Fixed()});
	entities[id].total_ticks_to_build = std::max(tech.ticks, 1u);
	entities[id].ticks_to_build = entities[id].total_ticks_to_build;
	entities[id].hit_points = 1;
	for (const EntityId worker : workers) set_order(entities[worker], Order::Build, id);
}

void World::execute(const TrainCommand& command)
{
	Entity* const building = find_building(command.player, command.building);
	if (!building || command.tech >= rules.techs.size() || building->queue.size() >= max_queue_length) return;
	const Tech& tech = rules.techs[command.tech];
	if (!is_available(command.player, tech, building->type) || !can_afford(command.player, tech)) return;
	if (tech.type && rules.types[*tech.type].is_building) return;
	// only once at a time
	if (!tech.type && std::ranges::any_of(buildings, [&](EntityId id) { return entities[id].player == command.player && std::ranges::contains(entities[id].queue, command.tech); })) return;
	pay(command.player, tech);
	building->queue.push_back(command.tech);
}

void World::execute(const CancelCommand& command)
{
	Entity* const building = find_building(command.player, command.building);
	if (!building || building->queue.empty()) return;
	const Tech& tech = rules.techs[building->queue.back()];
	for (std::size_t i = 0; i < resource_count; i++) players[command.player].resources[i] += tech.costs[i];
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
		if (id < entities.size() && entities[id].is_alive && entities[id].player == player && rules.types[entities[id].type].speed > Fixed()) selected.push_back(id);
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
	return entity.is_alive && entity.player == player && rules.types[entity.type].is_building && entity.ticks_to_build == 0 ? &entity : nullptr;
}

void World::pay(PlayerId player, const Tech& tech)
{
	for (std::size_t i = 0; i < resource_count; i++) players[player].resources[i] -= tech.costs[i];
}
} // namespace sim
