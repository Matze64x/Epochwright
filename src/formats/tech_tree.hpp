#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "formats/game_version.hpp"

namespace formats
{
struct ResourceCosts
{
	uint32_t food;
	uint32_t wood;
	uint32_t stone;
	uint32_t gold;
	uint32_t iron;
};

// Something that a player can build, train or research, from db/dbtechtree.dat (see docs/formats/dat.md). It has only the
// columns whose meaning is confirmed.
struct TechEntry
{
	// empty for unused entries
	std::string name;
	// ObjectEntry::tech_id refers to it
	uint32_t id;
	// it is available from the first to the last of these epochs
	uint32_t first_epoch;
	uint32_t last_epoch;
	ResourceCosts costs;
	// how long it takes to build, train or research
	uint32_t duration_ms;
	// the ObjectEntry::id of what it creates; none for research
	std::optional<uint32_t> object_id;
	// the position in the event table of what happens when it is done; none for most of what creates something
	std::optional<uint32_t> event_index;
	// TechEntry::id of what has to be researched before
	std::optional<uint32_t> required_id;
	// a string resource of Language.dll; 0 for none
	uint32_t description_string_id;
	// its entry in the button table
	uint32_t button_id;
	// The CalamityEntry::number of something that a unit does with its energy. Then the producers are the units that can do it.
	std::optional<uint32_t> power;
	// only there for scenarios; the original doesn't tell
	bool is_for_scenarios = false;
	// the ObjectEntry::id of those that offer it, such as the barracks for its soldiers
	std::vector<uint32_t> producer_ids;
};

struct TechEpoch
{
	// advancing to the epoch
	TechEntry advance;
	// what first becomes available in it
	std::vector<TechEntry> techs;
};

std::vector<TechEpoch> read_tech_tree(std::span<const std::byte> data, GameVersion version = GameVersion::Original);
} // namespace formats
