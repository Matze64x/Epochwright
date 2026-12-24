#include "sim/path_search.hpp"

#include <algorithm>
#include <cstddef>

namespace sim
{
void PathSearch::run(const NavGrid& grid, CellIndex new_goal, std::span<const CellIndex> starts)
{
	goal = new_goal;
	search++;
	nodes.resize(grid.get_cell_count());
	for (std::vector<Entry>& bucket : buckets) bucket.clear();

	std::vector<CellIndex> pending_starts(starts.begin(), starts.end());
	std::ranges::sort(pending_starts);
	const auto duplicates = std::ranges::unique(pending_starts);
	pending_starts.erase(duplicates.begin(), duplicates.end());
	std::size_t pending_start_count = pending_starts.size();

	const Terrain kind = grid.get_terrain(goal);
	const int64_t size = grid.get_size();
	std::size_t pending_entry_count = 1;
	nodes[goal] = Node{.search = search, .cost = 0, .next = goal, .is_done = false};
	buckets[0].push_back(Entry{.cell = goal, .cost = 0});
	for (uint32_t cost = 0; pending_entry_count > 0 && pending_start_count > 0; cost++)
	{
		std::vector<Entry>& bucket = buckets[cost % buckets.size()];
		// nothing is added to this bucket meanwhile, since every step costs something but less than a whole round
		for (const Entry& entry : bucket)
		{
			pending_entry_count--;
			Node& node = nodes[entry.cell];
			// a shorter way was found after this one
			if (node.is_done || node.cost != entry.cost) continue;
			node.is_done = true;
			if (std::ranges::binary_search(pending_starts, entry.cell)) pending_start_count--;

			const int64_t x = entry.cell % size;
			const int64_t y = entry.cell / size;
			const bool is_on_road = grid.is_road(entry.cell);
			const auto visit = [&](int64_t step_x, int64_t step_y, uint32_t usual_cost)
			{
				const CellIndex neighbor = CellIndex((y + step_y) * size + x + step_x);
				Node& neighbor_node = nodes[neighbor];
				const uint32_t step_cost = !is_on_road || !grid.is_road(neighbor) ? usual_cost : usual_cost == straight_cost ? straight_road_cost : diagonal_road_cost;
				const uint32_t neighbor_cost = entry.cost + step_cost;
				if (neighbor_node.search == search && neighbor_node.cost <= neighbor_cost) return;
				neighbor_node = Node{.search = search, .cost = neighbor_cost, .next = entry.cell, .is_done = false};
				buckets[neighbor_cost % buckets.size()].push_back(Entry{.cell = neighbor, .cost = neighbor_cost});
				pending_entry_count++;
			};
			const bool right = grid.is_free(x + 1, y, kind);
			const bool left = grid.is_free(x - 1, y, kind);
			const bool up = grid.is_free(x, y + 1, kind);
			const bool down = grid.is_free(x, y - 1, kind);
			if (right) visit(1, 0, straight_cost);
			if (left) visit(-1, 0, straight_cost);
			if (up) visit(0, 1, straight_cost);
			if (down) visit(0, -1, straight_cost);
			// not around the corner of an obstacle
			if (right && up && grid.is_free(x + 1, y + 1, kind)) visit(1, 1, diagonal_cost);
			if (left && up && grid.is_free(x - 1, y + 1, kind)) visit(-1, 1, diagonal_cost);
			if (right && down && grid.is_free(x + 1, y - 1, kind)) visit(1, -1, diagonal_cost);
			if (left && down && grid.is_free(x - 1, y - 1, kind)) visit(-1, -1, diagonal_cost);
		}
		bucket.clear();
	}
}

std::vector<CellIndex> PathSearch::get_path(CellIndex start) const
{
	std::vector<CellIndex> path;
	if (nodes[start].search != search || !nodes[start].is_done) return path;
	for (CellIndex cell = start; cell != goal;)
	{
		cell = nodes[cell].next;
		path.push_back(cell);
	}
	return path;
}
} // namespace sim
