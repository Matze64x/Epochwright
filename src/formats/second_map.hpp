#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace formats
{
// Maps and scenarios of the second game (see docs/formats/lchunk.md). Positions are in cells, the first coordinate goes to the
// right and the second one up on the game's map. Everything that is on a map is within it.
struct SecondMap
{
	// a piece of a cliff, which fills a cell
	struct Cliff
	{
		uint32_t x;
		uint32_t y;
		// how it goes on at the bottom, right, top and left side of the cell: 1 for up, -1 for down, 0 for no cliff
		std::array<int8_t, 4> sides;
	};
	// everything but trees
	struct Unit
	{
		uint32_t id;
		// what the tables call it
		std::string type;
		std::array<float, 2> position;
		// in radians
		float angle;
		// 0 is nature
		uint32_t player;
	};
	struct Tree
	{
		// among the tree names
		uint32_t type;
		std::array<float, 2> position;
	};
	struct StartPosition
	{
		uint32_t player;
		std::array<float, 2> position;
	};

	// in cells
	uint32_t width = 0;
	uint32_t height = 0;
	// These are per corner, of which there is one more than cells in each direction, row by row. The water is at 0.
	std::vector<float> heights;
	// among the terrain names
	std::vector<uint16_t> terrain_indices;
	std::vector<std::string> terrain_names;
	// "Temperate", "Arid" or "Tropical", from whose tables the terrain is
	std::string climate;
	std::vector<Cliff> cliffs;
	// per cell, the number of the territory, or -1 where nobody can build
	std::vector<int32_t> territories;
	uint32_t territory_count = 0;
	std::vector<Unit> units;
	std::vector<std::string> tree_names;
	std::vector<Tree> trees;
	std::vector<StartPosition> start_positions;

	std::size_t get_corner(uint32_t x, uint32_t y) const { return std::size_t(y) * (width + 1) + x; }
};

SecondMap read_second_map(std::span<const std::byte> data);
} // namespace formats
