#pragma once

#include <vector>

#include "sim/command.hpp"
#include "sim/nav_grid.hpp"

namespace sim
{
struct FormationSettings
{
	// where its front is
	Vec2 goal;
	// the direction it faces, of length 1
	Vec2 forward;
	Formation formation;
	Terrain kind = Terrain::Land;
};

// Places for the members of a group, given their sizes from the first to the last one: rows from the front to the back, each from right to
// left. Those next to each other are as far apart as the largest one in their row needs. If there is a grid, all places can be reached in a
// straight line from the goal, so there are fewer than members if there is not enough room.
std::vector<std::vector<Vec2>> make_formation(const NavGrid* grid, const FormationSettings& settings, const std::vector<Fixed>& radii);
} // namespace sim
