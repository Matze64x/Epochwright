#pragma once

#include <cstdint>

namespace formats
{
// Whose tables they are. Those of the expansion, The Art of Conquest, have more columns at the end of some records.
enum class GameVersion : uint8_t
{
	Original,
	Expansion,
	// Empire Earth II, whose tables are completely different ones
	Second
};
} // namespace formats
