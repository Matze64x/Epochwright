#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace app
{
// Which of the places, in cells, each player gets, so that those of a team are close to each other and other teams further away. There have to be enough places. The same on every machine; the seed
// decides between ways that are equally good.
std::vector<std::size_t> find_team_places(std::span<const std::array<int64_t, 2>> places, std::span<const uint32_t> teams, uint32_t seed);
// otherwise nobody has to be close to anybody
bool has_allies(std::span<const uint32_t> teams);
} // namespace app
