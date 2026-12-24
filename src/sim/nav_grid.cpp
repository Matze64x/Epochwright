#include "sim/nav_grid.hpp"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <utility>

namespace sim
{
namespace
{
constexpr Fixed half = Fixed::from_ratio(1, 2);
constexpr int64_t cell_length = int64_t(1) << Fixed::fraction_bits;
} // namespace

NavGrid::NavGrid(uint32_t size, std::vector<Terrain> terrain) : size(size), terrain(std::move(terrain)), obstacle_counts(this->terrain.size()), areas(this->terrain.size())
{
	if (this->terrain.size() != std::size_t(size) * size) throw std::invalid_argument("The terrain doesn't fit the size of the map");
	update_areas();
}

void NavGrid::add_obstacle(int64_t first_x, int64_t first_y, uint32_t cell_count)
{
	change_obstacles(first_x, first_y, cell_count, 1);
}

void NavGrid::remove_obstacle(int64_t first_x, int64_t first_y, uint32_t cell_count)
{
	change_obstacles(first_x, first_y, cell_count, -1);
}

void NavGrid::add_road(CellIndex cell)
{
	if (roads.empty()) roads.resize(terrain.size());
	roads[cell] = true;
}

void NavGrid::change_obstacles(int64_t first_x, int64_t first_y, uint32_t cell_count, int change)
{
	for (int64_t y = first_y; y < first_y + cell_count; y++)
	{
		for (int64_t x = first_x; x < first_x + cell_count; x++)
		{
			if (is_inside(x, y)) obstacle_counts[get_index(uint32_t(x), uint32_t(y))] += uint16_t(change);
		}
	}
}

void NavGrid::update_areas()
{
	std::ranges::fill(areas, no_area);
	uint32_t area = no_area;
	std::vector<CellIndex> pending;
	for (CellIndex start = 0; start < terrain.size(); start++)
	{
		if (areas[start] != no_area || !is_free(start)) continue;
		area++;
		areas[start] = area;
		pending.push_back(start);
		while (!pending.empty())
		{
			const CellIndex cell = pending.back();
			pending.pop_back();
			const int64_t x = cell % size;
			const int64_t y = cell / size;
			for (const auto& [neighbor_x, neighbor_y] : {std::pair(x + 1, y), std::pair(x - 1, y), std::pair(x, y + 1), std::pair(x, y - 1)})
			{
				if (!is_free(neighbor_x, neighbor_y, terrain[cell])) continue;
				const CellIndex neighbor = get_index(uint32_t(neighbor_x), uint32_t(neighbor_y));
				if (areas[neighbor] != no_area) continue;
				areas[neighbor] = area;
				pending.push_back(neighbor);
			}
		}
	}
}

bool NavGrid::is_free(int64_t x, int64_t y, Terrain kind) const
{
	if (!is_inside(x, y)) return false;
	const CellIndex cell = get_index(uint32_t(x), uint32_t(y));
	return terrain[cell] == kind && obstacle_counts[cell] == 0;
}

std::optional<CellIndex> NavGrid::find_cell(Vec2 position) const
{
	const int64_t x = position.x.floor();
	const int64_t y = position.y.floor();
	if (!is_inside(x, y)) return std::nullopt;
	return get_index(uint32_t(x), uint32_t(y));
}

Vec2 NavGrid::get_center(CellIndex cell) const
{
	return {Fixed::from_int(cell % size) + half, Fixed::from_int(cell / size) + half};
}

std::optional<CellIndex> NavGrid::find_closest_in_area(Vec2 position, uint32_t area) const
{
	return find_closest(position, [&](CellIndex cell) { return areas[cell] == area; });
}

std::optional<CellIndex> NavGrid::find_closest_of_kind(Vec2 position, Terrain kind) const
{
	return find_closest(position, [&](CellIndex cell) { return terrain[cell] == kind && obstacle_counts[cell] == 0; });
}

template<class Condition>
std::optional<CellIndex> NavGrid::find_closest(Vec2 position, const Condition& condition) const
{
	const int64_t last = int64_t(size) - 1;
	const int64_t center_x = std::clamp<int64_t>(position.x.floor(), 0, last);
	const int64_t center_y = std::clamp<int64_t>(position.y.floor(), 0, last);
	std::optional<CellIndex> closest;
	int64_t closest_distance = 0;
	const auto visit = [&](int64_t x, int64_t y)
	{
		if (!is_inside(x, y)) return;
		const CellIndex cell = get_index(uint32_t(x), uint32_t(y));
		if (!condition(cell)) return;
		const int64_t distance = (x - center_x) * (x - center_x) + (y - center_y) * (y - center_y);
		if (closest && distance >= closest_distance) return;
		closest = cell;
		closest_distance = distance;
	};
	// squares around the center that grow until nothing in them could be closer
	for (int64_t ring = 0; ring <= last && !(closest && ring * ring > closest_distance); ring++)
	{
		for (int64_t x = center_x - ring; x <= center_x + ring; x++)
		{
			visit(x, center_y - ring);
			visit(x, center_y + ring);
		}
		for (int64_t y = center_y - ring + 1; y < center_y + ring; y++)
		{
			visit(center_x - ring, y);
			visit(center_x + ring, y);
		}
	}
	return closest;
}

bool NavGrid::has_free_line(Vec2 from, Vec2 to, Fixed radius, Terrain kind) const
{
	const Vec2 side = get_left(normalize(to - from)) * radius;
	return has_free_line(from + side, to + side, kind) && has_free_line(from - side, to - side, kind);
}

bool NavGrid::has_free_line(Vec2 from, Vec2 to, Terrain kind) const
{
	int64_t x = from.x.floor();
	int64_t y = from.y.floor();
	const int64_t last_x = to.x.floor();
	const int64_t last_y = to.y.floor();
	const int64_t length_x = std::abs(to.x.get_raw() - from.x.get_raw());
	const int64_t length_y = std::abs(to.y.get_raw() - from.y.get_raw());
	const int64_t step_x = to.x >= from.x ? 1 : -1;
	const int64_t step_y = to.y >= from.y ? 1 : -1;
	// how far it is along each axis to the next border between cells
	const auto get_first_border = [](Fixed start, int64_t step)
	{
		const int64_t offset = start.get_raw() - (start.floor() << Fixed::fraction_bits);
		return step > 0 ? cell_length - offset : offset;
	};
	int64_t border_x = get_first_border(from.x, step_x);
	int64_t border_y = get_first_border(from.y, step_y);
	if (!is_free(x, y, kind)) return false;
	while (x != last_x || y != last_y)
	{
		// which border comes first: border_x / length_x against border_y / length_y, unless that axis has arrived
		const int64_t order = x == last_x ? 1 : y == last_y ? -1 : border_x * length_y - border_y * length_x;
		// exactly through a corner, which has to be free on both sides
		if (order == 0 && (!is_free(x + step_x, y, kind) || !is_free(x, y + step_y, kind))) return false;
		if (order <= 0)
		{
			x += step_x;
			border_x += cell_length;
		}
		if (order >= 0)
		{
			y += step_y;
			border_y += cell_length;
		}
		if (!is_free(x, y, kind)) return false;
	}
	return true;
}

Vec2 clamp_to_map(const NavGrid& grid, Vec2 position)
{
	const Fixed largest = Fixed::from_int(grid.get_size()) - Fixed::from_raw(1);
	return {std::clamp(position.x, Fixed(), largest), std::clamp(position.y, Fixed(), largest)};
}
} // namespace sim
