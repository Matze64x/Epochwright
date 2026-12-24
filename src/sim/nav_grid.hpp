#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "sim/fixed.hpp"

namespace sim
{
enum class Terrain : uint8_t
{
	// outside of the map
	None,
	Land,
	Water
};

// an index into the cells, row by row
using CellIndex = uint32_t;

// Where on the map something can stand: a square of cells that are land or water and may be blocked by obstacles. Land and water
// never mix, so whatever can reach a cell shares its kind of terrain.
class NavGrid
{
public:
	// connected cells have the same area; blocked ones have none
	static constexpr uint32_t no_area = 0;

	NavGrid(uint32_t size, std::vector<Terrain> terrain);

	uint32_t get_size() const { return size; }
	std::size_t get_cell_count() const { return terrain.size(); }
	// a square of cells, whose parts outside of the map are ignored; the areas change with the next update_areas()
	void add_obstacle(int64_t first_x, int64_t first_y, uint32_t cell_count);
	void remove_obstacle(int64_t first_x, int64_t first_y, uint32_t cell_count);
	void update_areas();
	// whoever walks prefers roads, as they are faster there
	void add_road(CellIndex cell);
	// such as for a bridge; the areas change with the next update_areas()
	void set_terrain(CellIndex cell, Terrain kind) { terrain[cell] = kind; }
	bool has_roads() const { return !roads.empty(); }
	bool is_road(CellIndex cell) const { return !roads.empty() && roads[cell]; }

	bool is_inside(int64_t x, int64_t y) const { return x >= 0 && y >= 0 && x < int64_t(size) && y < int64_t(size); }
	bool is_free(CellIndex cell) const { return terrain[cell] != Terrain::None && obstacle_counts[cell] == 0; }
	bool is_free(int64_t x, int64_t y, Terrain kind) const;
	uint32_t get_area(CellIndex cell) const { return areas[cell]; }
	Terrain get_terrain(CellIndex cell) const { return terrain[cell]; }

	CellIndex get_index(uint32_t x, uint32_t y) const { return y * size + x; }
	// none outside of the square
	std::optional<CellIndex> find_cell(Vec2 position) const;
	Vec2 get_center(CellIndex cell) const;
	// the closest cell, in a straight line, that is free and meets the condition
	std::optional<CellIndex> find_closest_in_area(Vec2 position, uint32_t area) const;
	std::optional<CellIndex> find_closest_of_kind(Vec2 position, Terrain kind) const;

	// whether something with this radius can move straight from one place to the other
	bool has_free_line(Vec2 from, Vec2 to, Fixed radius, Terrain kind) const;

private:
	uint32_t size;
	std::vector<Terrain> terrain;
	std::vector<uint16_t> obstacle_counts;
	std::vector<uint32_t> areas;
	// per cell; empty without any
	std::vector<bool> roads;

	bool has_free_line(Vec2 from, Vec2 to, Terrain kind) const;
	void change_obstacles(int64_t first_x, int64_t first_y, uint32_t cell_count, int change);
	template<class Condition>
	std::optional<CellIndex> find_closest(Vec2 position, const Condition& condition) const;
};

// the closest place on the map
Vec2 clamp_to_map(const NavGrid& grid, Vec2 position);
} // namespace sim
