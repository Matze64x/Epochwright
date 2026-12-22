#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace formats
{
// Units, buildings and everything else on the map, from db/dbobjects.dat (see docs/formats/dat.md). It has only the columns
// whose meaning is confirmed.
struct ObjectEntry
{
	// empty for unused entries
	std::string name;
	// how other tables refer to it
	uint32_t id;
	// the file in "unit ai scripts" that controls it, without the extension; empty if there is none
	std::string ai_script_name;
	// how many map tiles it takes up in each direction
	uint32_t tile_count;
	float collision_radius;
	// its entry in the tech tree
	uint32_t tech_id;
};

std::vector<ObjectEntry> read_object_table(std::span<const std::byte> data);
} // namespace formats
