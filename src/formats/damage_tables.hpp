#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace formats
{
enum class WeaponType : uint32_t
{
	Shock,
	Arrow,
	Pierce,
	Gun,
	Laser,
	Missile
};

constexpr std::size_t weapon_type_count = 6;

// How much of its damage an attack does to the units of a family, from db/dbfamily.dat (see docs/formats/dat.md).
struct FamilyEntry
{
	static constexpr std::size_t attack_class_count = 68;

	std::string name;
	// by the attacker's ObjectEntry::attack_class; 0 means that it can't attack them
	std::array<uint32_t, attack_class_count> damage_percentages;
};

// The same for the defender's type of weapon, from db/dbweapontohit.dat.
struct WeaponTypeEntry
{
	std::string name;
	// by the attacker's WeaponType
	std::array<uint32_t, weapon_type_count> damage_percentages;
};

// in the order that ObjectEntry::family_index refers to
std::vector<FamilyEntry> read_family_table(std::span<const std::byte> data);
// in the order of WeaponType
std::vector<WeaponTypeEntry> read_weapon_type_table(std::span<const std::byte> data);
} // namespace formats
