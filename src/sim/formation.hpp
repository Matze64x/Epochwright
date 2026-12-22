#pragma once

#include <cstdint>
#include <vector>

#include "sim/nav_grid.hpp"

namespace sim
{
struct FormationSettings
{
	// where its front is
	Vec2 goal;
	// the direction it faces, of length 1
	Vec2 forward;
	uint32_t count = 0;
	// between neighbors
	Fixed spacing;
	// of the largest member
	Fixed radius;
	Terrain kind = Terrain::Land;
};

// Places for the members of a group: rows from the front to the back, each from right to left. They can be reached in a straight
// line from the goal, so there are fewer than asked for if there is not enough room.
std::vector<std::vector<Vec2>> make_formation(const NavGrid& grid, const FormationSettings& settings);
} // namespace sim
