#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace formats
{
// The ground of a map: square cells, whose corners have a height each. The map itself is a rectangle that is rotated by 45
// degrees against the cells, so of the square that is stored here, the corners are empty. The first coordinate counts up fastest.
struct TerrainMap
{
	static constexpr uint8_t no_terrain = 0xff;

	// The map's extent along its own sides, in diagonals of a cell. The first side runs in the direction (1, 1) of the
	// cells, which is east, the second one in the direction (-1, 1), which is north.
	uint32_t width = 0;
	uint32_t height = 0;
	// how many cells the square has in each direction
	uint32_t size = 0;
	// per cell, the index in the terrain table or no_terrain
	std::vector<uint8_t> terrain_indices;
	// Per corner, of which there is one more than cells in each direction; 0 where there is no terrain around it. The water is
	// at 0. That a cell is as long and wide as a height of 1 is assumed.
	std::vector<float> corner_heights;

	uint8_t get_terrain_index(uint32_t x, uint32_t y) const { return terrain_indices[std::size_t(y) * size + x]; }
	float get_corner_height(uint32_t x, uint32_t y) const { return corner_heights[std::size_t(y) * (size + 1) + x]; }
};

// A map with everything on it (see docs/formats/scn.md), of which only the ground is read so far.
struct Scenario
{
	TerrainMap terrain;
};

Scenario read_scenario(std::span<const std::byte> data);
} // namespace formats
