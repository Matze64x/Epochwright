#include "sim/world.hpp"

#include <algorithm>
#include <tuple>
#include <optional>
#include <span>
#include <utility>

#include "sim/formation.hpp"
#include "sim/turn.hpp"

namespace sim
{
namespace
{
constexpr Fixed half = Fixed::from_ratio(1, 2);
constexpr Fixed one = Fixed::from_int(1);
// how close it has to come to a point on the way
// how much faster it is there
constexpr Fixed road_speed = Fixed::from_ratio(13, 10);
constexpr Fixed waypoint_radius = Fixed::from_ratio(3, 10);
// how many cells of its path it looks ahead for a shortcut
constexpr uint32_t max_look_ahead = 24;
// within this distance it looks for a straight way to the destination
constexpr Fixed max_direct_distance = Fixed::from_int(48);
constexpr uint32_t max_ticks_without_progress = 30;
constexpr uint32_t max_failed_attempts = 4;
// how far from its destination it stops trying if there is no room
constexpr Fixed crowded_distance = Fixed::from_ratio(3, 2);
// so that a crowd spreads out instead of jumping apart
constexpr Fixed max_push = Fixed::from_ratio(1, 10);

Terrain get_terrain(Medium medium)
{
	return medium == Medium::Water ? Terrain::Water : Terrain::Land;
}

} // namespace

std::vector<Vec2> World::find_places(std::span<const EntityId> group, std::span<const Vec2> starts, const NavGrid& nav, uint32_t area, Vec2 target, const Formation& formation) const
{
	const bool is_flying = area == NavGrid::no_area;
	CellIndex goal_cell = *nav.find_cell(target);
	// as close as it gets
	if (!is_flying && nav.get_area(goal_cell) != area)
	{
		goal_cell = *nav.find_closest_in_area(target, area);
		target = nav.get_center(goal_cell);
	}
	if (group.size() == 1) return {target};
	Vec2 center;
	for (const Vec2 start : starts) center += start;
	const Fixed count = Fixed::from_int(int64_t(group.size()));
	center = {center.x / count, center.y / count};
	Vec2 forward = normalize(target - center);
	if (forward == Vec2()) forward = entities[group[0]].facing;

	// Those who fight from close by go to the front, and those who don't fight to the back. Among them, who is in front stays there, and who is
	// on the right goes to the right, so that they don't cross.
	struct Member
	{
		std::size_t index;
		uint32_t rank;
		Fixed ahead;
		Fixed right;
	};
	constexpr Fixed close_range = Fixed::from_int(2);
	std::vector<Member> members;
	for (std::size_t i = 0; i < group.size(); i++)
	{
		const EntityType& type = get_type(entities[group[i]]);
		const Vec2 offset = starts[i] - center;
		const uint32_t rank = type.is_worker || type.damage == 0 || type.converts ? 2 : type.attack_range > close_range ? 1 : 0;
		members.push_back({.index = i, .rank = rank, .ahead = dot(offset, forward), .right = -dot(offset, get_left(forward))});
	}
	std::ranges::stable_sort(members, [](const Member& a, const Member& b) { return a.rank != b.rank ? a.rank < b.rank : a.ahead > b.ahead; });
	std::vector<Fixed> radii;
	for (const Member& member : members) radii.push_back(get_type(entities[group[member.index]]).radius);
	// nothing is in the way up there
	const FormationSettings settings{.goal = target, .forward = forward, .formation = formation, .kind = is_flying ? Terrain::Land : nav.get_terrain(goal_cell)};
	const std::vector<std::vector<Vec2>> rows = make_formation(is_flying ? nullptr : &nav, settings, radii);
	// if there is no place left for some, they come as close as the others let them
	std::vector<Vec2> places(group.size(), target);
	std::size_t first = 0;
	for (const std::vector<Vec2>& row : rows)
	{
		const std::span<Member> row_members = std::span(members).subspan(first, row.size());
		std::ranges::stable_sort(row_members, std::ranges::greater(), &Member::right);
		for (std::size_t i = 0; i < row.size(); i++) places[row_members[i].index] = row[i];
		first += row.size();
	}
	return places;
}

void World::send_group(std::span<const EntityId> group, std::span<const Vec2> places, const NavGrid& nav, uint32_t area)
{
	if (area == NavGrid::no_area)
	{
		for (std::size_t i = 0; i < group.size(); i++) send(entities[group[i]], places[i], {});
		return;
	}
	std::vector<CellIndex> starts;
	for (const EntityId id : group) starts.push_back(*nav.find_closest_in_area(entities[id].position, area));
	// one search to the middle one of the places, from where all others can be reached
	Vec2 middle;
	for (const Vec2 place : places) middle += place;
	const Fixed count = Fixed::from_int(int64_t(places.size()));
	middle = {middle.x / count, middle.y / count};
	const Vec2 goal = *std::ranges::min_element(places, {}, [&](Vec2 place) { return get_length(place - middle); });
	path_search.run(nav, *nav.find_closest_in_area(goal, area), starts);
	for (std::size_t i = 0; i < group.size(); i++) send(entities[group[i]], places[i], path_search.get_path(starts[i]));
}

void World::move_to(Entity& entity, Vec2 target)
{
	const EntityType& type = get_type(entity);
	const NavGrid& nav = get_grid(type);
	if (type.medium == Medium::Air)
	{
		send(entity, target, {});
		return;
	}
	const std::optional<CellIndex> start = nav.find_closest_of_kind(entity.position, get_terrain(type.medium));
	if (!start) return;
	const uint32_t area = nav.get_area(*start);
	const std::optional<CellIndex> target_cell = nav.find_cell(target);
	if (!target_cell || nav.get_area(*target_cell) != area) target = nav.get_center(*nav.find_closest_in_area(target, area));
	path_search.run(nav, *nav.find_cell(target), std::span(&*start, 1));
	send(entity, target, path_search.get_path(*start));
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

// The farthest point of the rest of its path that it can go to in a straight line, and the position in the path after it.
std::pair<Vec2, uint32_t> World::find_waypoint(const Entity& entity, Vec2 position, uint32_t path_position) const
{
	const EntityType& type = get_type(entity);
	const NavGrid& nav = get_grid(type);
	const Terrain kind = get_terrain(type.medium);
	const auto is_direct = [&](Vec2 point)
	{
		return type.medium == Medium::Air || (get_length(point - position) <= max_direct_distance && nav.has_free_line(position, point, type.radius, kind));
	};
	if (nav.has_roads() && type.medium == Medium::Land && path_position < entity.path.size())
	{
		// it doesn't cut corners as long as the way uses a road
		constexpr uint32_t road_look_ahead = 4;
		const uint32_t last = uint32_t(std::min<std::size_t>(entity.path.size(), std::size_t(path_position) + max_look_ahead));
		const auto is_road = [&](CellIndex cell) { return nav.is_road(cell); };
		const auto path = std::span(entity.path).subspan(path_position, last - path_position);
		if (const auto road = std::ranges::find_if(path, is_road); road != path.end())
		{
			uint32_t next = path_position;
			// up to the road, or along it
			const uint32_t start = uint32_t(road - path.begin()) + path_position;
			const uint32_t end = start > path_position ? start + 1 : std::min(path_position + road_look_ahead, last);
			for (uint32_t i = next + 1; i < end && is_direct(nav.get_center(entity.path[i])); i++) next = i;
			return {nav.get_center(entity.path[next]), next + 1};
		}
	}
	if (path_position >= entity.path.size() || is_direct(entity.destination)) return {entity.destination, uint32_t(entity.path.size())};
	uint32_t next = path_position;
	const uint32_t end = uint32_t(std::min<std::size_t>(entity.path.size(), std::size_t(path_position) + max_look_ahead));
	for (uint32_t i = next + 1; i < end && is_direct(nav.get_center(entity.path[i])); i++) next = i;
	return {nav.get_center(entity.path[next]), next + 1};
}

std::vector<Vec2> World::get_way(const Entity& entity) const
{
	std::vector<Vec2> way;
	if (!entity.is_moving) return way;
	way.push_back(entity.waypoint);
	uint32_t path_position = entity.path_position;
	while (way.back() != entity.destination)
	{
		const auto [point, next] = find_waypoint(entity, way.back(), path_position);
		way.push_back(point);
		path_position = next;
	}
	return way;
}

void World::choose_waypoint(Entity& entity)
{
	std::tie(entity.waypoint, entity.path_position) = find_waypoint(entity, entity.position, entity.path_position);
	entity.closest_distance = get_length(entity.waypoint - entity.position);
	entity.ticks_since_closest = 0;
}

void World::find_new_path(Entity& entity)
{
	const EntityType& type = get_type(entity);
	const NavGrid& nav = get_grid(type);
	entity.failed_attempts++;
	// others are where it wants to go, so this is close enough
	const bool is_there = entity.order == Order::Move && get_length(entity.destination - entity.position) <= crowded_distance;
	if (type.medium == Medium::Air || is_there || entity.failed_attempts > max_failed_attempts)
	{
		stop(entity);
		return;
	}
	const std::optional<CellIndex> start = nav.find_closest_of_kind(entity.position, get_terrain(type.medium));
	if (!start || nav.get_area(*start) == NavGrid::no_area)
	{
		stop(entity);
		return;
	}
	std::optional<CellIndex> goal = nav.find_cell(entity.destination);
	if (!goal || nav.get_area(*goal) != nav.get_area(*start))
	{
		// something was built there, so it comes as close as it can
		goal = nav.find_closest_in_area(entity.destination, nav.get_area(*start));
		entity.destination = nav.get_center(*goal);
		if (entity.order == Order::AttackMove) entity.attack_move_destination = entity.destination;
	}
	path_search.run(nav, *goal, std::span(&*start, 1));
	entity.path = path_search.get_path(*start);
	entity.path_position = 0;
	choose_waypoint(entity);
}

void World::move(Entity& entity)
{
	const EntityType& type = get_type(entity);
	const bool is_last = entity.path_position >= entity.path.size();
	const bool keeps_pace = entity.pace > Fixed() && (entity.order == Order::Move || entity.order == Order::AttackMove);
	Fixed speed = keeps_pace ? std::min(type.speed, entity.pace) : type.speed;
	if (const NavGrid& nav = get_grid(type); nav.has_roads() && type.medium == Medium::Land)
	{
		const std::optional<CellIndex> cell = nav.find_cell(entity.position);
		if (cell && nav.is_road(*cell)) speed = speed * road_speed;
	}
	Vec2 way = entity.waypoint - entity.position;
	Fixed distance = get_length(way);
	if (is_last && distance <= speed)
	{
		if (can_stand_at(entity, entity.waypoint)) entity.position = entity.waypoint;
		stop(entity);
		return;
	}
	if (!is_last && distance <= waypoint_radius)
	{
		choose_waypoint(entity);
		// it gets ahead
		entity.failed_attempts = 0;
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
	const Fixed step = std::min(distance, speed * std::max(dot(entity.facing, direction), Fixed()));
	const Vec2 position = entity.position + direction * step;
	if (can_stand_at(entity, position)) entity.position = position;
	// along the obstacle
	else if (can_stand_at(entity, {position.x, entity.position.y})) entity.position.x = position.x;
	else if (can_stand_at(entity, {entity.position.x, position.y})) entity.position.y = position.y;
}

void World::avoid_new_obstacles()
{
	for (const EntityId id : movable_entities)
	{
		Entity& entity = entities[id];
		const EntityType& type = get_type(entity);
		if (!entity.is_on_map() || type.medium == Medium::Air) continue;
		const NavGrid& nav = get_grid(type);
		const Terrain kind = get_terrain(type.medium);
		if (entity.is_moving)
		{
			const auto is_blocked = [&](CellIndex cell) { return !nav.is_free(cell); };
			const std::span<const CellIndex> rest = std::span(entity.path).subspan(std::min<std::size_t>(entity.path_position, entity.path.size()));
			if (std::ranges::none_of(rest, is_blocked) && nav.has_free_line(entity.position, entity.waypoint, Fixed(), kind)) continue;
			const uint32_t failed_attempts = entity.failed_attempts;
			find_new_path(entity);
			entity.failed_attempts = failed_attempts;
			continue;
		}
		// it doesn't stay inside of a building
		if (entity.order != Order::Idle || entity.is_frozen || entity.warp_ticks > 0 || nav.is_free(*nav.find_cell(entity.position))) continue;
		const std::optional<CellIndex> way_out = nav.find_closest_of_kind(entity.position, kind);
		if (!way_out || nav.get_area(*way_out) == NavGrid::no_area) continue;
		set_order(entity, Order::Move);
		send(entity, nav.get_center(*way_out), {});
	}
}

// Pushes those apart that stand too close.
void World::separate_entities()
{
	sort_into_cells();
	const auto is_working = [](const Entity& entity) { return entity.order == Order::Gather || entity.order == Order::Build; };
	const int64_t reach = (max_radius * Fixed::from_int(2)).floor() + 1;
	const int64_t last = int64_t(grid.get_size()) - 1;
	for (const EntityId id : movable_entities)
	{
		const Entity& entity = entities[id];
		const EntityType& type = get_type(entity);
		// what flies passes above or below others, and only waits next to them
		const auto ignores_others = [&](const Entity& flyer) { return type.medium == Medium::Air && (type.is_plane || flyer.is_moving); };
		Vec2 push;
		if (ignores_others(entity))
		{
			pushes[id] = push;
			continue;
		}
		const int64_t cell_x = entity.position.x.floor();
		const int64_t cell_y = entity.position.y.floor();
		for (int64_t y = std::max<int64_t>(cell_y - reach, 0); y <= std::min(cell_y + reach, last); y++)
		{
			for (int64_t x = std::max<int64_t>(cell_x - reach, 0); x <= std::min(cell_x + reach, last); x++)
			{
				for (const EntityId other_id : get_movable_in_cell(grid.get_index(uint32_t(x), uint32_t(y))))
				{
					const Entity& other = entities[other_id];
					const EntityType& other_type = get_type(other);
					if (other_id == id || other_type.medium != type.medium || other_type.is_plane || ignores_others(other)) continue;
					// those that work close together don't mind
					if (!entity.is_moving && !other.is_moving && (is_working(entity) || is_working(other))) continue;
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
		if (can_stand_at(entity, entity.position + push)) entity.position += push;
	}
}

bool World::can_stand_at(const Entity& entity, Vec2 position) const
{
	const EntityType& type = get_type(entity);
	const NavGrid& nav = get_grid(type);
	const std::optional<CellIndex> cell = nav.find_cell(position);
	if (!cell) return false;
	if (type.medium == Medium::Air) return true;
	const Terrain kind = get_terrain(type.medium);
	if (!nav.is_free(position.x.floor(), position.y.floor(), kind))
	{
		// something was built around it, so it can get out
		const std::optional<CellIndex> old_cell = nav.find_cell(entity.position);
		return old_cell && nav.get_terrain(*old_cell) == kind && !nav.is_free(*old_cell) && nav.get_terrain(*cell) == kind;
	}
	return std::ranges::none_of(gates, [&](EntityId id)
	{
		const Entity& gate = entities[id];
		if (!gate.is_alive || !are_enemies(entity.player, gate.player)) return false;
		const Fixed extent = Fixed::from_ratio(rules.types[gate.type].size, 2);
		const Vec2 offset = position - gate.position;
		const bool is_inside = offset.x >= -extent && offset.x < extent && offset.y >= -extent && offset.y < extent;
		if (!is_inside) return false;
		// whoever stood there already can leave
		const Vec2 old_offset = entity.position - gate.position;
		return !(old_offset.x >= -extent && old_offset.x < extent && old_offset.y >= -extent && old_offset.y < extent);
	});
}
} // namespace sim
