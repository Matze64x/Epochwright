#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace formats
{
enum class AreaEffectKind : uint32_t
{
	Healing = 1,
	// against calamities
	TempleProtection = 3,
	// against conversion
	UniversityProtection = 4,
	TownMorale = 5,
	Morale = 6
};

// What buildings and units do to those around them, from db/dbareaeffect.dat (see docs/formats/dat.md).
struct AreaEffectEntry
{
	std::string name;
	// what the object table refers to; unused entries don't have a unique one
	uint32_t number;
	// none for those whose meaning isn't known
	std::optional<AreaEffectKind> kind;
	// for healing, in hit points
	uint32_t healing;
	// in map tiles
	float range;
};

std::vector<AreaEffectEntry> read_area_effect_table(std::span<const std::byte> data);
} // namespace formats
