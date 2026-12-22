#pragma once

#include <cstdint>
#include <variant>
#include <vector>

#include "sim/fixed.hpp"

namespace sim
{
// counts from 0 in the order in which the entities were added
using EntityId = uint32_t;
// 0 is nature
using PlayerId = uint8_t;

// Everything that players do, humans or not, is a command. Those for entities that the player doesn't own are ignored.
struct MoveCommand
{
	PlayerId player = 0;
	std::vector<EntityId> entities;
	Vec2 target;

	bool operator==(const MoveCommand&) const = default;
};

struct StopCommand
{
	PlayerId player = 0;
	std::vector<EntityId> entities;

	bool operator==(const StopCommand&) const = default;
};

using Command = std::variant<MoveCommand, StopCommand>;
} // namespace sim
