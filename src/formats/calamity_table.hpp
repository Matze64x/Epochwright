#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace formats
{
// What some units can do with their energy, such as the calamities of prophets, from db/dbcalamity.dat (see docs/formats/dat.md).
struct CalamityEntry
{
	std::string name;
	// TechEntry::power refers to it
	uint32_t number;
	// in map tiles; not all of them have one
	float radius;
	// from 0 to 1, for diseases
	float spread_chance;
	// in map tiles, for what happens around whoever does it
	float range;
	uint32_t duration_ms;
	// of the energy that it needs
	uint32_t energy;
	// UnitSetEntry::number of those that it is for
	uint32_t victims;
	// SoundEntry::number of what is heard when it starts
	std::optional<uint32_t> sound;
	// a string resource of Language.dll
	uint32_t name_string_id;
};

std::vector<CalamityEntry> read_calamity_table(std::span<const std::byte> data);
} // namespace formats
