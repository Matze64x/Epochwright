#pragma once

#include <array>
#include <cstddef>
#include <span>
#include <string>
#include <vector>

#include "formats/damage_tables.hpp"

namespace formats
{
// How units can be improved, from db/dbupgrade.dat (see docs/formats/dat.md).
struct UpgradeEntry
{
	struct Stat
	{
		// what a level adds, as a part of the original value; 0 can't be improved
		float gain;
		// what the first level costs, as a multiple of what the unit costs
		float cost;
	};

	std::string name;
	Stat attack;
	Stat hit_points;
	Stat speed;
	Stat range;
	// against each type of weapon
	std::array<Stat, weapon_type_count> armor;
};

std::vector<UpgradeEntry> read_upgrade_table(std::span<const std::byte> data);
} // namespace formats
