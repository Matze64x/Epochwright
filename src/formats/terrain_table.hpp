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
	// as stored: with backslashes and without an extension
	std::string texture_path;
	// its name for the player, in the game's Language.dll
	uint32_t name_string_id;
};

std::vector<TerrainEntry> read_terrain_table(std::span<const std::byte> data);
} // namespace formats
