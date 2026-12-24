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
	Second,
	// and Empire Earth III, whose tables are like those of the second one
	Third
};

// whether it isn't the first game or its expansion
constexpr bool is_sequel(GameVersion version)
{
	return version == GameVersion::Second || version == GameVersion::Third;
}
} // namespace formats
