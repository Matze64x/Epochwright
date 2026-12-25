#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "formats/scenario.hpp"

namespace app
{
enum class MapKind : uint32_t
{
	// land with lakes
	Continental,
	// land around a sea
	Mediterranean,
	// land and mountains
	Highlands,
	// flat land without water
	Plains,
	// one for every player, and some without any
	Islands,
	// the same with planets in space; only for the expansion and its last epoch
	Space,
	// two halves with water between them, and a single strip of land across it
	Bridge,
	// a river with several crossings between two halves
	River,
	// one for every team
	TeamIslands
};

constexpr std::array<const char*, 9> map_kind_names{"Continental", "Mediterranean", "Highlands", "Plains", "Islands", "Planets in space", "Bridge", "River", "Team islands"};

struct RandomMapSettings
{
	uint32_t seed = 1;
	MapKind kind = MapKind::Continental;
	// of the map's sides, see formats::TerrainMap
	uint32_t side_length = 60;
	uint32_t player_count = 2;
	// by player - 1; some maps place those of a team together. Without any, everybody is on their own.
	std::vector<uint32_t> teams{};
	// on all maps
	bool keeps_teams_together = false;

	bool operator==(const RandomMapSettings&) const = default;
};

// A map with the town of every player, who are 1 and up. All of them have the same resources close by. The same settings lead to
// the same map on every machine.
formats::Scenario make_random_map(const RandomMapSettings& settings);
} // namespace app
