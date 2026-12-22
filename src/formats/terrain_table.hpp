#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace formats
{
// What the ground looks like, from db/dbterrain.dat (see docs/formats/dat.md). It has only the columns whose meaning is
// confirmed.
struct TerrainEntry
{
	// empty for unused entries
	std::string name;
	uint32_t id;
	// as stored: with backslashes and without an extension, and without the number that the files of its textures end with
	std::string texture_path;
	// the textures cover a cell each, row by row from the bottom
	uint32_t texture_column_count;
	uint32_t texture_row_count;
	// its name for the player, in the game's Language.dll
	uint32_t name_string_id;
};

std::vector<TerrainEntry> read_terrain_table(std::span<const std::byte> data);
} // namespace formats
