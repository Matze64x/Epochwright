#include "sim/world.hpp"

#include <algorithm>
#include <map>
#include <optional>
#include <stdexcept>
#include <utility>
#include <variant>

#include "sim/formation.hpp"
#include "sim/hash.hpp"

namespace sim
{
namespace
{
constexpr Fixed half = Fixed::from_ratio(1, 2);
constexpr Fixed one = Fixed::from_int(1);
// between the members of a group, in addition to their size
constexpr Fixed formation_gap = Fixed::from_ratio(3, 10);
// how close it has to come to a point on the way
constexpr Fixed waypoint_radius = Fixed::from_ratio(3, 10);
// how many cells of its path it looks ahead for a shortcut
constexpr uint32_t max_look_ahead = 24;
// within this distance it looks for a straight way to the destination
constexpr Fixed max_direct_distance = Fixed::from_int(48);
constexpr uint32_t max_ticks_without_progress = 30;
constexpr uint32_t max_failed_attempts = 4;
// so that a crowd spreads out instead of jumping apart
constexpr Fixed max_push = Fixed::from_ratio(1, 10);

Terrain get_terrain(Medium medium)
{
	return medium == Medium::Water ? Terrain::Water : Terrain::Land;
}

uint64_t hash_setup(const Setup& setup)
{
	Hash hash;
	hash.add(setup.map_size);
	for (const Terrain terrain : setup.terrain) hash.add(uint64_t(terrain));
	hash.add(setup.types.size());
	for (const EntityType& type : setup.types)
	{
		hash.add(uint64_t(type.medium));
		hash.add(type.speed);
		hash.add(type.turn_rate);
		hash.add(type.radius);
		hash.add(type.obstacle_size);
	}
	return hash.get();
}

// A step of the given length on the way from one direction to the other. For small steps, that is an angle in radians.
Vec2 turn(Vec2 facing, Vec2 target, Fixed step)
{
	const Vec2 difference = target - facing;
	const Fixed distance = get_length(difference);
	if (distance <= step) return target;
	// the straight way to a direction behind it leads through the middle, so it turns sideways first
	if (dot(facing, target) < Fixed()) return normalize(facing + (cross(facing, target) < Fixed() ? -get_left(facing) : get_left(facing)) * step);
	return normalize(facing + normalize(difference) * step);
}
} // namespace

World::World(const Setup& setup) : setup_hash(hash_setup(setup)), types(setup.types), grid(setup.map_size, setup.terrain)
{
	for (const Setup::Entity& entity : setup.entities)
	{
		if (entity.type >= types.size()) throw std::invalid_argument("An entity has an unknown type");
		if (!grid.find_cell(entity.position)) throw std::invalid_argument("An entity is outside of the map");
		const EntityType& type = types[entity.type];
		if (type.speed > Fixed())
		{
			movable_entities.push_back(EntityId(entities.size()));
			max_radius = std::max(max_radius, type.radius);
		}
		else if (type.obstacle_size > 0)
		{
			const Fixed offset = half - Fixed::from_ratio(type.obstacle_size, 2);
			grid.add_obstacle((entity.position.x + offset).floor(), (entity.position.y + offset).floor(), type.obstacle_size);
		}
		entities.push_back(Entity{
			.type = entity.type,
			.player = entity.player,
			.position = entity.position,
			.facing = entity.facing,
			.previous_position = entity.position,
			.previous_facing = entity.facing,
			.destination = entity.position,
			.waypoint = entity.position,
			.path = {}
		});
	}
	grid.update_areas();
	first_in_cell.resize(grid.get_cell_count() + 1);
	pushes.resize(entities.size());
}

void World::tick(std::span<const Command> commands)
{
	for (const EntityId id : movable_entities)
	{
		entities[id].previous_position = entities[id].position;
		entities[id].previous_facing = entities[id].facing;
	}
	for (const Command& command : commands) std::visit([this](const auto& c) { execute(c); }, command);
	for (const EntityId id : movable_entities)
	{
		if (entities[id].is_moving) move(entities[id]);
	}
	separate_entities();
	tick_count++;
}

uint64_t World::get_hash() const
{
	Hash hash;
	hash.add(setup_hash);
	hash.add(tick_count);
	for (const Entity& entity : entities)
	{
		hash.add(entity.type);
		hash.add(entity.player);
		hash.add(entity.position);
		hash.add(entity.facing);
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

void World::execute(const MoveCommand& command)
{
	// what flies has no area, as it can go everywhere
	std::map<uint32_t, std::vector<EntityId>> groups;
	const Fixed map_size = Fixed::from_int(grid.get_size());
	const Fixed smallest = Fixed::from_raw(1);
	const Vec2 target{std::clamp(command.target.x, Fixed(), map_size - smallest), std::clamp(command.target.y, Fixed(), map_size - smallest)};
	for (const EntityId id : select_entities(command.player, command.entities))
	{
		const Entity& entity = entities[id];
		const EntityType& type = types[entity.type];
		uint32_t area = NavGrid::no_area;
		if (type.medium != Medium::Air)
		{
			const std::optional<CellIndex> cell = grid.find_closest_of_kind(entity.position, get_terrain(type.medium));
			if (!cell) continue;
			area = grid.get_area(*cell);
		}
		groups[area].push_back(id);
	}
	for (const auto& [area, group] : groups) move_group(group, area, target);
}

void World::execute(const StopCommand& command)
{
	for (const EntityId id : select_entities(command.player, command.entities)) stop(entities[id]);
}

std::vector<EntityId> World::select_entities(PlayerId player, std::span<const EntityId> ids) const
{
	std::vector<EntityId> selected;
	for (const EntityId id : ids)
	{
		if (id < entities.size() && entities[id].player == player && types[entities[id].type].speed > Fixed()) selected.push_back(id);
	}
	std::ranges::sort(selected);
	const auto duplicates = std::ranges::unique(selected);
	selected.erase(duplicates.begin(), duplicates.end());
	return selected;
}

void World::move_group(std::span<const EntityId> group, uint32_t area, Vec2 target)
{
	const bool is_flying = area == NavGrid::no_area;
	CellIndex goal_cell = *grid.find_cell(target);
	// as close as it gets
	if (!is_flying && grid.get_area(goal_cell) != area)
	{
		goal_cell = *grid.find_closest_in_area(target, area);
		target = grid.get_center(goal_cell);
	}

	Vec2 center;
	Fixed radius;
	for (const EntityId id : group)
	{
		center += entities[id].position;
		radius = std::max(radius, types[entities[id].type].radius);
	}
	const Fixed count = Fixed::from_int(int64_t(group.size()));
	center = {center.x / count, center.y / count};
	Vec2 forward = normalize(target - center);
	if (forward == Vec2()) forward = entities[group[0]].facing;
	const Fixed spacing = radius * Fixed::from_int(2) + formation_gap;

	std::vector<std::vector<Vec2>> rows;
	if (group.size() == 1) rows.push_back({target});
	else if (is_flying)
	{
		// nothing is in the way up there
		const uint32_t column_count = uint32_t(integer_sqrt(group.size() * 2 - 1)) + 1;
		for (std::size_t i = 0; i < group.size(); i++)
		{
			if (i % column_count == 0) rows.emplace_back();
			const Fixed sideways = spacing * Fixed::from_ratio(int64_t(column_count) - 1 - 2 * int64_t(i % column_count), 2);
			rows.back().push_back(target - get_left(forward) * sideways - forward * (spacing * Fixed::from_int(int64_t(i / column_count))));
		}
	}
	else rows = make_formation(grid, FormationSettings{.goal = target, .forward = forward, .count = uint32_t(group.size()), .spacing = spacing, .radius = Fixed(), .kind = grid.get_terrain(goal_cell)});

	std::vector<CellIndex> starts(group.size());
	if (!is_flying)
	{
		for (std::size_t i = 0; i < group.size(); i++) starts[i] = *grid.find_closest_in_area(entities[group[i]].position, area);
		path_search.run(grid, goal_cell, starts);
	}

	// who is in front goes to the front, and who is on the right to the right, so that they don't cross
	struct Member
	{
		std::size_t index;
		Fixed ahead;
		Fixed right;
	};
	std::vector<Member> members;
	for (std::size_t i = 0; i < group.size(); i++)
	{
		const Vec2 offset = entities[group[i]].position - center;
		members.push_back({.index = i, .ahead = dot(offset, forward), .right = -dot(offset, get_left(forward))});
	}
	std::ranges::stable_sort(members, std::ranges::greater(), &Member::ahead);
	std::size_t first = 0;
	const auto send_member = [&](const Member& member, Vec2 destination)
	{
		send(entities[group[member.index]], destination, is_flying ? std::vector<CellIndex>() : path_search.get_path(starts[member.index]));
	};
	for (const std::vector<Vec2>& row : rows)
	{
		const std::span<Member> row_members = std::span(members).subspan(first, row.size());
		std::ranges::stable_sort(row_members, std::ranges::greater(), &Member::right);
		for (std::size_t i = 0; i < row.size(); i++) send_member(row_members[i], row[i]);
		first += row.size();
	}
	// there was no place left for them, so they come as close as the others let them
	for (; first < members.size(); first++) send_member(members[first], target);
}

void World::send(Entity& entity, Vec2 destination, std::vector<CellIndex> path)
{
	entity.is_moving = true;
	entity.destination = destination;
	entity.path = std::move(path);
	entity.path_position = 0;
	entity.failed_attempts = 0;
	choose_waypoint(entity);
}

void World::stop(Entity& entity)
{
	entity.is_moving = false;
	entity.path.clear();
	entity.path_position = 0;
}

void World::choose_waypoint(Entity& entity)
{
	const EntityType& type = types[entity.type];
	const Terrain kind = get_terrain(type.medium);
	const auto is_direct = [&](Vec2 point)
	{
		return type.medium == Medium::Air || (get_length(point - entity.position) <= max_direct_distance && grid.has_free_line(entity.position, point, type.radius, kind));
	};
	if (entity.path_position >= entity.path.size() || is_direct(entity.destination))
	{
		entity.waypoint = entity.destination;
		entity.path_position = uint32_t(entity.path.size());
	}
	else
	{
		// the last cell of the path that it can walk to in a straight line
		uint32_t next = entity.path_position;
		const uint32_t end = uint32_t(std::min<std::size_t>(entity.path.size(), std::size_t(entity.path_position) + max_look_ahead));
		for (uint32_t i = next + 1; i < end && is_direct(grid.get_center(entity.path[i])); i++) next = i;
		entity.waypoint = grid.get_center(entity.path[next]);
		entity.path_position = next + 1;
	}
	entity.closest_distance = get_length(entity.waypoint - entity.position);
	entity.ticks_since_closest = 0;
}

void World::find_new_path(Entity& entity)
{
	const EntityType& type = types[entity.type];
	entity.failed_attempts++;
	if (type.medium == Medium::Air || entity.failed_attempts > max_failed_attempts)
	{
		stop(entity);
		return;
	}
	const std::optional<CellIndex> start = grid.find_closest_of_kind(entity.position, get_terrain(type.medium));
	const std::optional<CellIndex> goal = grid.find_cell(entity.destination);
	if (!start || !goal || grid.get_area(*goal) != grid.get_area(*start))
	{
		stop(entity);
		return;
	}
	path_search.run(grid, *goal, std::span(&*start, 1));
	entity.path = path_search.get_path(*start);
	entity.path_position = 0;
	choose_waypoint(entity);
}

void World::move(Entity& entity)
{
	const EntityType& type = types[entity.type];
	const bool is_last = entity.path_position >= entity.path.size();
	Vec2 way = entity.waypoint - entity.position;
	Fixed distance = get_length(way);
	if (is_last && distance <= type.speed)
	{
		if (can_stand_at(type, entity.waypoint)) entity.position = entity.waypoint;
		stop(entity);
		return;
	}
	if (!is_last && distance <= waypoint_radius)
	{
		choose_waypoint(entity);
		way = entity.waypoint - entity.position;
		distance = get_length(way);
	}

	if (distance < entity.closest_distance)
	{
		entity.closest_distance = distance;
		entity.ticks_since_closest = 0;
	}
	// slow ones that turn first need more time
	else if (++entity.ticks_since_closest > max_ticks_without_progress + uint32_t((Fixed::from_int(4) / std::max(type.turn_rate, Fixed::from_ratio(1, 100))).floor()))
	{
		find_new_path(entity);
		return;
	}

	const Vec2 direction = normalize(way);
	entity.facing = turn(entity.facing, direction, type.turn_rate);
	const Fixed step = std::min(distance, type.speed * std::max(dot(entity.facing, direction), Fixed()));
	const Vec2 position = entity.position + direction * step;
	if (can_stand_at(type, position)) entity.position = position;
	// along the obstacle
	else if (can_stand_at(type, {position.x, entity.position.y})) entity.position.x = position.x;
	else if (can_stand_at(type, {entity.position.x, position.y})) entity.position.y = position.y;
}

// Pushes those apart that stand too close, if one of them moves.
void World::separate_entities()
{
	const auto get_cell = [&](EntityId id) { return *grid.find_cell(entities[id].position); };
	std::ranges::fill(first_in_cell, 0);
	for (const EntityId id : movable_entities) first_in_cell[get_cell(id) + 1]++;
	for (std::size_t i = 1; i < first_in_cell.size(); i++) first_in_cell[i] += first_in_cell[i - 1];
	sorted_entities.resize(movable_entities.size());
	// the ends of the ranges become their starts
	for (std::size_t i = movable_entities.size(); i-- > 0;) sorted_entities[--first_in_cell[get_cell(movable_entities[i]) + 1]] = movable_entities[i];
	// now the range of a cell starts at the entry after its own
	const auto get_range = [&](CellIndex cell)
	{
		const uint32_t first = first_in_cell[cell + 1];
		const uint32_t end = cell + 2 < first_in_cell.size() ? first_in_cell[cell + 2] : uint32_t(sorted_entities.size());
		return std::span(sorted_entities).subspan(first, end - first);
	};

	const int64_t reach = (max_radius * Fixed::from_int(2)).floor() + 1;
	const int64_t last = int64_t(grid.get_size()) - 1;
	for (const EntityId id : movable_entities)
	{
		const Entity& entity = entities[id];
		const EntityType& type = types[entity.type];
		Vec2 push;
		const int64_t cell_x = entity.position.x.floor();
		const int64_t cell_y = entity.position.y.floor();
		for (int64_t y = std::max<int64_t>(cell_y - reach, 0); y <= std::min(cell_y + reach, last); y++)
		{
			for (int64_t x = std::max<int64_t>(cell_x - reach, 0); x <= std::min(cell_x + reach, last); x++)
			{
				for (const EntityId other_id : get_range(grid.get_index(uint32_t(x), uint32_t(y))))
				{
					const Entity& other = entities[other_id];
					const EntityType& other_type = types[other.type];
					if (other_id == id || other_type.medium != type.medium || (!entity.is_moving && !other.is_moving)) continue;
					const Vec2 offset = entity.position - other.position;
					const Fixed overlap = type.radius + other_type.radius - get_length(offset);
					if (overlap <= Fixed()) continue;
					Vec2 direction = normalize(offset);
					// exactly at the same place
					if (direction == Vec2()) direction = id < other_id ? Vec2{one, Fixed()} : Vec2{-one, Fixed()};
					// to the side as well, so that two that meet head-on get past each other
					if (entity.is_moving) direction = normalize(direction - get_left(direction) * half);
					push += direction * (overlap * half);
				}
			}
		}
		pushes[id] = push;
	}
	for (const EntityId id : movable_entities)
	{
		Vec2 push = pushes[id];
		if (push == Vec2()) continue;
		if (get_length(push) > max_push) push = normalize(push) * max_push;
		Entity& entity = entities[id];
		if (can_stand_at(types[entity.type], entity.position + push)) entity.position += push;
	}
}

bool World::can_stand_at(const EntityType& type, Vec2 position) const
{
	const std::optional<CellIndex> cell = grid.find_cell(position);
	if (!cell) return false;
	if (type.medium == Medium::Air) return true;
	return grid.is_free(position.x.floor(), position.y.floor(), get_terrain(type.medium));
}
} // namespace sim
