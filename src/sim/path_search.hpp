#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include "sim/nav_grid.hpp"

namespace sim
{
// Finds the shortest ways from many cells to one goal with a single search, which starts at the goal and ends once it has
// reached all of them. Keeps its memory for the next search.
class PathSearch
{
public:
	// all starts have to be in the area of the goal
	void run(const NavGrid& grid, CellIndex goal, std::span<const CellIndex> starts);
	// from one of the starts, without it, to the goal
	std::vector<CellIndex> get_path(CellIndex start) const;

private:
	struct Node
	{
		// the search that last reached the cell
		uint32_t search = 0;
		uint32_t cost = 0;
		// on the way to the goal
		CellIndex next = 0;
		bool is_done = false;
	};
	struct Entry
	{
		CellIndex cell;
		uint32_t cost;
	};

	static constexpr uint32_t straight_cost = 10;
	static constexpr uint32_t diagonal_cost = 14;
	// between two cells of a road, about as much less as it takes less time, see road_speed in movement.cpp
	static constexpr uint32_t straight_road_cost = 8;
	static constexpr uint32_t diagonal_road_cost = 11;

	uint32_t search = 0;
	CellIndex goal = 0;
	std::vector<Node> nodes;
	// By cost modulo the number of buckets. As a step costs less than that, a bucket never mixes different costs.
	std::array<std::vector<Entry>, diagonal_cost + 1> buckets;
};
} // namespace sim
