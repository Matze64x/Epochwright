#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "formats/game_version.hpp"

namespace formats
{
// a list of objects, from db/dbunitset.dat (see docs/formats/dat.md)
struct UnitSetEntry
{
	uint32_t number;
	// ObjectEntry::family_index of those that belong to it
	std::vector<uint32_t> families;
	// ObjectEntry::id of further ones
	std::vector<uint32_t> object_ids;
	// the number of the set that continues it; 0 for none
	uint32_t next;
};

constexpr std::size_t original_bonus_count = 37;
// those that only the expansion has are the powers of civilizations
constexpr std::size_t bonus_count = 60;

// what civilizations can do better with a group of units, from db/dbcivilization.dat
struct BonusGroupEntry
{
	struct Bonus
	{
		// 0.2 is 20 percent
		float amount;
		// of what a civilization can spend, which is 1; 0 if there is no such bonus
		float price;
	};

	uint32_t name_string_id;
	// UnitSetEntry::number
	uint32_t unit_set;
	std::array<Bonus, bonus_count> bonuses;
};

// one of the game's own civilizations, from db/dbpremadecivs.dat
struct PremadeCivilizationEntry
{
	uint32_t number;
	uint32_t name_string_id;
	// tells for which epochs it is meant
	uint32_t period_string_id;
};

// one of the expansion's powers of civilizations, from db/dbcivpowers.dat
struct PowerEntry
{
	// in BonusGroupEntry::bonuses
	uint32_t bonus;
	// TechEntry::id of what a civilization with the power has done from the start; none for most
	std::optional<uint32_t> tech_id;
};

// what a civilization has, from a .civ file
struct CivilizationBonus
{
	// the position in the bonus table
	uint32_t group;
	// in BonusGroupEntry::bonuses
	uint32_t bonus;
};

struct CivilizationFile
{
	std::string name;
	std::vector<CivilizationBonus> bonuses;
};

std::vector<UnitSetEntry> read_unit_set_table(std::span<const std::byte> data);
// without the unused entries, as the files don't count them
std::vector<BonusGroupEntry> read_bonus_table(std::span<const std::byte> data, GameVersion version = GameVersion::Original);
std::vector<PremadeCivilizationEntry> read_premade_civilization_table(std::span<const std::byte> data);
std::vector<PowerEntry> read_power_table(std::span<const std::byte> data);
CivilizationFile read_civilization(std::span<const std::byte> data);
} // namespace formats
