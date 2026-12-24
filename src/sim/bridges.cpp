#include <algorithm>
#include <array>
#include <cstddef>

#include "sim/world.hpp"

namespace sim
{
namespace
{
constexpr Fixed half = Fixed::from_ratio(1, 2);
constexpr Fixed one = Fixed::from_int(1);
// from the middle of a bridge to its sides, wide enough for two next to each other
constexpr Fixed half_width = one;
// in both directions together
constexpr int max_step_count = 40;

// the cells whose middle is on it, with those of its ends
template<class Visit>
void visit_bridge(const NavGrid& grid, Vec2 middle, Vec2 span, const Visit& visit)
{
	const Fixed reach = get_length(span) + half_width;
	const int64_t extent = reach.floor() + 1;
	for (int64_t y = middle.y.floor() - extent; y <= middle.y.floor() + extent; y++)
	{
		for (int64_t x = middle.x.floor() - extent; x <= middle.x.floor() + extent; x++)
		{
			if (!grid.is_inside(x, y)) continue;
			const CellIndex cell = grid.get_index(uint32_t(x), uint32_t(y));
			const Vec2 center = grid.get_center(cell);
			if (get_length(center - World::get_closest_point(middle, span, center)) <= half_width) visit(cell);
		}
	}
}
} // namespace

Vec2 World::get_closest_point(Vec2 middle, Vec2 span, Vec2 from)
{
	const Fixed length = get_length(span);
	if (length == Fixed()) return middle;
	const Vec2 direction = normalize(span);
	return middle + direction * std::clamp(dot(from - middle, direction), -length, length);
}

// Its ends are as far away as the closest land on both sides that somebody can walk to.
std::optional<World::Bridge> World::find_bridge(Vec2 position, uint32_t direction) const
{
	const Fixed large = Fixed::from_ratio(924, 1000);
	const Fixed small = Fixed::from_ratio(383, 1000);
	const Fixed equal = Fixed::from_ratio(707, 1000);
	const std::array<Vec2, bridge_direction_count> directions{Vec2{one, Fixed()}, Vec2{large, small}, Vec2{equal, equal}, Vec2{small, large}, Vec2{Fixed(), one}, Vec2{-small, large}, Vec2{-equal, equal}, Vec2{-large, small}};
	const Vec2 way = directions[direction % bridge_direction_count];
	const std::optional<CellIndex> start = grid.find_cell(position);
	if (!start || !water_grid || water_grid->get_terrain(*start) != Terrain::Water) return std::nullopt;
	int step_count = 0;
	const auto find_end = [&](Vec2 step) -> std::optional<Vec2>
	{
		for (Vec2 place = position; step_count <= max_step_count; step_count++)
		{
			place += step;
			const std::optional<CellIndex> cell = grid.find_cell(place);
			if (!cell) return std::nullopt;
			// a bit farther, so that it doesn't end at the edge of the water
			const std::optional<CellIndex> next = grid.find_cell(place + step);
			if (next && water_grid->get_terrain(*cell) == Terrain::Land && grid.is_free(*cell) && water_grid->get_terrain(*next) == Terrain::Land && grid.is_free(*next)) return grid.get_center(*next);
		}
		return std::nullopt;
	};
	const std::optional<Vec2> first = find_end(way * -half);
	const std::optional<Vec2> last = first ? find_end(way * half) : std::nullopt;
	if (!last) return std::nullopt;
	const Vec2 span = (*last - *first) * half;
	return Bridge{.middle = *first + span, .span = span};
}

bool World::can_build_bridge(const Bridge& bridge) const
{
	bool is_free = true;
	visit_bridge(grid, bridge.middle, bridge.span, [&](CellIndex cell)
	{
		// steep banks are no obstacles for it
		if (water_grid->get_terrain(cell) != Terrain::None && (!water_grid->is_free(cell) || !grid.is_free(cell))) is_free = false;
		for (const EntityId id : buildings)
		{
			const Entity& other = entities[id];
			const EntityType& type = get_type(other);
			if (!other.is_alive) continue;
			const Vec2 place = grid.get_center(cell);
			const Vec2 first = get_first_cell(other.position, type.size);
			const bool is_inside = place.x >= first.x && place.y >= first.y && place.x < first.x + Fixed::from_int(type.size) && place.y < first.y + Fixed::from_int(type.size);
			if (is_inside || (type.is_bridge && get_length(place - get_closest_point(other.position, other.span, place)) <= half_width)) is_free = false;
		}
	});
	return is_free;
}

bool World::is_under_bridge(CellIndex cell) const
{
	const Vec2 place = grid.get_center(cell);
	return water_grid && std::ranges::any_of(buildings, [&](EntityId id) { return entities[id].is_alive && get_type(entities[id]).is_bridge && get_length(place - get_closest_point(entities[id].position, entities[id].span, place)) <= half_width; });
}

EntityId World::add_bridge(uint32_t type, PlayerId player, const Bridge& bridge)
{
	const EntityId id = add_entity(type, player, bridge.middle, normalize(bridge.span));
	entities[id].span = bridge.span;
	return id;
}

// Whoever walks can use a finished one, while ships pass below. If it goes down, it takes with it who is on it.
void World::open_bridge(const Entity& bridge, bool is_open)
{
	const auto change = [&](NavGrid& nav)
	{
		visit_bridge(nav, bridge.position, bridge.span, [&](CellIndex cell)
		{
			nav.set_terrain(cell, is_open || is_under_bridge(cell) ? Terrain::Land : water_grid->get_terrain(cell));
		});
	};
	change(grid);
	if (forest_grid) change(*forest_grid);
	has_grid_changed = true;
	if (is_open) return;
	has_new_obstacle = true;
	const std::vector<EntityId> candidates = movable_entities;
	for (const EntityId id : candidates)
	{
		const Entity& entity = entities[id];
		if (!entity.is_on_map() || get_type(entity).medium != Medium::Land) continue;
		const std::optional<CellIndex> cell = grid.find_cell(entity.position);
		const bool was_on_it = get_length(entity.position - get_closest_point(bridge.position, bridge.span, entity.position)) <= half_width + half;
		if (cell && was_on_it && grid.get_terrain(*cell) != Terrain::Land) remove_entity(id);
	}
}
} // namespace sim
