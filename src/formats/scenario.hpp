#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "formats/scenario_script.hpp"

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
	// at 0, and a height of 1 is as long as a cell.
	std::vector<float> corner_heights;

	// Only on maps of the second game: the map isn't rotated against the cells and starts in the corner of the square. Its extent is in cells.
	bool is_upright = false;
	// per cell, where nobody can go; empty if there are none
	std::vector<bool> blocked_cells{};
	// per cell, whose territory it is; empty if they don't matter, and the highest number for those without one
	std::vector<uint16_t> territories{};
	// the cells with roads, and those with paths, on which nobody is faster
	std::vector<uint32_t> roads{};
	std::vector<uint32_t> paths{};

	uint8_t get_terrain_index(uint32_t x, uint32_t y) const { return terrain_indices[std::size_t(y) * size + x]; }
	float get_corner_height(uint32_t x, uint32_t y) const { return corner_heights[std::size_t(y) * (size + 1) + x]; }
};

// a map without any heights that has the same terrain everywhere
TerrainMap make_flat_terrain(uint32_t width, uint32_t height, uint8_t terrain_index);

// something that stands on the map, such as a tree, a building or a unit
struct MapObject
{
	// its entry in the object table is the one with this id
	uint32_t object_id;
	// the player it belongs to; 0 is nature
	uint32_t owner;
	uint32_t cell_x;
	uint32_t cell_y;
	// The first three rows of a matrix that places the model in the map's coordinates: cells, and the height as third one. Only
	// plants and resources have none; they stand on the ground in the middle of their cell.
	std::optional<std::array<float, 12>> transform;
	// Which of GraphicsEntry::alternative_looks it has, if there is a model for it; otherwise it looks as usual. Walls and gates
	// use this for their corners and diagonals.
	uint32_t look_index;
	// what the script calls it, with its owner in the highest byte
	uint32_t instance_id = 0;
	// the instance_id of the transport, airport or fortress that it is in; its own cell means nothing then
	std::optional<uint32_t> carrier_id{};
	// of bridges, in cells
	float length = 0.0f;
};

// what a player starts with
struct ScenarioPlayer
{
	struct Tech
	{
		int32_t number = 0;
		bool is_done = false;
		// the player can't have it
		bool is_forbidden = false;
	};

	std::string name;
	std::array<float, 3> color{};
	// without those that are as usual
	std::vector<Tech> techs;
	uint32_t food = 0;
	uint32_t wood = 0;
	uint32_t stone = 0;
	uint32_t gold = 0;
	uint32_t iron = 0;
	// by player, whom it sees as an enemy
	std::vector<bool> enemies;
};

// A map with everything on it (see docs/formats/scn.md).
struct Scenario
{
	TerrainMap terrain;
	std::vector<MapObject> objects;
	// Starts with nature. Empty if this isn't from a campaign.
	std::vector<ScenarioPlayer> players;
	std::optional<ScenarioScript> script;
};

Scenario read_scenario(std::span<const std::byte> data);
} // namespace formats
