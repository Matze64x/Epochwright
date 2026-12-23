#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "app/game_data.hpp"
#include "app/game_setup.hpp"
#include "sim/world.hpp"

namespace app
{
// by sim::Stat, then the armor against each weapon
extern const std::array<const char*, sim::stat_count> stat_names;

// such as "26" or "1.5"
std::string format_stat(const sim::EntityType& type, std::size_t stat);
// what is worth knowing about a type, line by line; with an old one, how it differs from that
std::string describe_stats(const sim::EntityType& type, const sim::EntityType* old_type);

struct Matchups
{
	// kinds of units and buildings, the best ones first
	std::vector<std::string> strong_against;
	std::vector<std::string> weak_against;
};
// among what there is in the epoch
Matchups find_matchups(const GameData& data, const GameRules& rules, uint32_t type, uint32_t epoch);
// as lines
std::string describe_matchups(const Matchups& matchups);
} // namespace app
