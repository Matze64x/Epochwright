#include <algorithm>
#include <array>
#include <cstdlib>
#include <optional>
#include <vector>

#include "sim/world.hpp"

namespace sim
{
namespace
{
constexpr std::array<std::array<int64_t, 2>, World::gate_direction_count> directions{{{0, 1}, {1, 0}, {1, -1}, {1, 1}}};
// between a friend and a part of the gate
constexpr int64_t opening_range = 2;
} // namespace

std::array<Vec2, World::gate_length> World::get_gate_cells(Vec2 position, uint32_t direction)
{
	std::array<Vec2, gate_length> cells;
	const std::array<int64_t, 2>& step = directions[direction % gate_direction_count];
	for (std::size_t i = 0; i < gate_length; i++) cells[i] = position + Vec2{Fixed::from_int(step[0] * int64_t(i)), Fixed::from_int(step[1] * int64_t(i))};
	return cells;
}

std::optional<EntityId> World::find_wall(PlayerId player, Vec2 position) const
{
	const std::optional<CellIndex> cell = grid.find_cell(position);
	const auto wall = std::ranges::find_if(buildings, [&](EntityId id)
	{
		const Entity& entity = entities[id];
		return entity.is_alive && entity.player == player && get_type(entity).is_wall && grid.find_cell(entity.position) == cell;
	});
	return wall == buildings.end() ? std::nullopt : std::optional(*wall);
}

bool World::can_build_gate(PlayerId player, const EntityType& type, Vec2 position, uint32_t direction) const
{
	return std::ranges::all_of(get_gate_cells(position, direction), [&](Vec2 cell) { return grid.find_cell(cell) && (can_build_at(type, cell) || find_wall(player, cell)); });
}

void World::clear_wall(PlayerId player, Vec2 position)
{
	const std::optional<EntityId> wall = find_wall(player, position);
	if (!wall) return;
	if (entities[*wall].ticks_to_build > 0) abandon(*wall);
	else remove_entity(*wall);
}

EntityId World::add_gate(uint32_t type, PlayerId player, Vec2 position, uint32_t direction)
{
	const std::array<Vec2, gate_length> cells = get_gate_cells(position, direction);
	for (const Vec2 cell : cells) clear_wall(player, cell);
	const Vec2 facing = normalize(cells[1] - cells[0]);
	const EntityId first = EntityId(entities.size());
	for (std::size_t i = 0; i < gate_length; i++)
	{
		// the towers look at each other
		const EntityId id = add_entity(type, player, cells[i], i + 1 == gate_length ? -facing : facing);
		entities[id].gate_group = first;
	}
	set_gate_tower(first);
	set_gate_tower(first + EntityId(gate_length) - 1);
	return first;
}

void World::set_gate_tower(EntityId id)
{
	update_obstacle(entities[id], false);
	entities[id].is_gate_tower = true;
	update_obstacle(entities[id], true);
}

// for those that a map has
void World::find_gate_groups()
{
	const auto are_neighbors = [&](EntityId a, EntityId b)
	{
		const int64_t x = entities[a].position.x.floor() - entities[b].position.x.floor();
		const int64_t y = entities[a].position.y.floor() - entities[b].position.y.floor();
		return a != b && entities[a].player == entities[b].player && std::abs(x) <= 1 && std::abs(y) <= 1;
	};
	for (const EntityId first : gates)
	{
		if (entities[first].gate_group) continue;
		std::vector<EntityId> group{first};
		entities[first].gate_group = first;
		for (std::size_t i = 0; i < group.size() && group.size() < gate_length; i++)
		{
			for (const EntityId other : gates)
			{
				if (group.size() == gate_length || entities[other].gate_group || !are_neighbors(group[i], other)) continue;
				entities[other].gate_group = first;
				group.push_back(other);
			}
		}
		if (group.size() < gate_length) continue;
		for (const EntityId id : group)
		{
			if (std::ranges::count_if(group, [&](EntityId other) { return are_neighbors(id, other); }) == 1) set_gate_tower(id);
		}
	}
}

void World::update_gate(EntityId id)
{
	const Entity& changed = entities[id];
	if (!changed.gate_group) return;
	for (const EntityId other : gates)
	{
		Entity& entity = entities[other];
		if (other == id || !entity.is_alive || entity.gate_group != changed.gate_group) continue;
		entity.hit_points = changed.hit_points;
		entity.ticks_to_build = changed.ticks_to_build;
		entity.total_ticks_to_build = changed.total_ticks_to_build;
	}
}

bool World::is_gate_open(const Entity& gate) const
{
	if (gate.is_locked || gate.ticks_to_build > 0) return false;
	const int64_t last = int64_t(grid.get_size()) - 1;
	return std::ranges::any_of(gates, [&](EntityId part)
	{
		if (entities[part].gate_group != gate.gate_group || !gate.gate_group) return false;
		const int64_t cell_x = entities[part].position.x.floor();
		const int64_t cell_y = entities[part].position.y.floor();
		for (int64_t y = std::max<int64_t>(cell_y - opening_range, 0); y <= std::min(cell_y + opening_range, last); y++)
		{
			for (int64_t x = std::max<int64_t>(cell_x - opening_range, 0); x <= std::min(cell_x + opening_range, last); x++)
			{
				const auto is_friend = [&](EntityId id) { return entities[id].is_on_map() && get_type(entities[id]).medium == Medium::Land && entities[id].player != 0 && !are_enemies(gate.player, entities[id].player); };
				if (std::ranges::any_of(get_movable_in_cell(grid.get_index(uint32_t(x), uint32_t(y))), is_friend)) return true;
			}
		}
		return false;
	});
}

void World::execute(const LockCommand& command)
{
	for (const EntityId id : command.entities)
	{
		if (id >= entities.size() || !entities[id].is_alive || entities[id].player != command.player || !get_type(entities[id]).is_gate) continue;
		for (const EntityId part : gates)
		{
			Entity& entity = entities[part];
			const bool is_same = part == id || (entity.gate_group && entity.gate_group == entities[id].gate_group);
			if (!is_same || !entity.is_alive || entity.is_locked == command.is_locked) continue;
			update_obstacle(entity, false);
			entity.is_locked = command.is_locked;
			update_obstacle(entity, true);
		}
	}
}
} // namespace sim
