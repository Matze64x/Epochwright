#pragma once

#include <cstdint>
#include <variant>
#include <vector>

#include "sim/fixed.hpp"

namespace sim
{
// counts from 0 in the order in which the entities were added, and is never used again
using EntityId = uint32_t;
// 0 is nature
using PlayerId = uint8_t;

// Everything that players do, humans or not, is a command. Those that a player isn't allowed to give are ignored.
// how a group stands where it is sent
struct Formation
{
	enum class Spacing : uint32_t
	{
		Tight,
		Normal,
		// so that a single shot doesn't hit many of them
		Loose
	};
	enum class Shape : uint32_t
	{
		// twice as wide as deep
		Box,
		// few rows
		Line,
		// few next to each other
		Column,
		// the first ones at its tip
		Wedge
	};
	static constexpr uint32_t spacing_count = 3;
	static constexpr uint32_t shape_count = 4;

	Spacing spacing = Spacing::Normal;
	Shape shape = Shape::Box;
	// everybody goes as fast as the slowest one
	bool keeps_pace = false;

	bool operator==(const Formation&) const = default;
};

// Commands that are queued are for when the units are done with everything that they have to do.

struct MoveCommand
{
	PlayerId player = 0;
	std::vector<EntityId> entities;
	Vec2 target;
	// attacks enemies on the way
	bool attacks = false;
	// the same, but goes back and forth between there and where it was, and other such places that are queued
	bool patrols = false;
	bool is_queued = false;
	Formation formation{};

	bool operator==(const MoveCommand&) const = default;
};

struct StopCommand
{
	PlayerId player = 0;
	std::vector<EntityId> entities;

	bool operator==(const StopCommand&) const = default;
};

// Whatever makes sense with the target: attack an enemy, board an own transport, gather a resource, or build or repair an own building.
struct InteractCommand
{
	PlayerId player = 0;
	std::vector<EntityId> entities;
	EntityId target = 0;
	bool is_queued = false;

	bool operator==(const InteractCommand&) const = default;
};

// starts a building, which is paid for at once
struct BuildCommand
{
	PlayerId player = 0;
	std::vector<EntityId> entities;
	// in Rules::techs
	uint32_t tech = 0;
	// of a gate, that of its first cell
	Vec2 position;
	// where a gate goes from there, see World::get_gate_cells; of others how it is turned, see World::get_building_facing
	uint32_t direction = 0;
	bool is_queued = false;

	bool operator==(const BuildCommand&) const = default;
};

// adds something to the queue of a building
struct TrainCommand
{
	PlayerId player = 0;
	EntityId building = 0;
	uint32_t tech = 0;

	bool operator==(const TrainCommand&) const = default;
};

// Takes something out of the queue again. If it isn't at the index anymore, that is the last one before it that is the same.
struct CancelCommand
{
	PlayerId player = 0;
	EntityId building = 0;
	uint32_t index = 0;
	uint32_t tech = 0;

	bool operator==(const CancelCommand&) const = default;
};

constexpr EntityId no_entity = UINT32_MAX;

// where the units of a building go
struct RallyCommand
{
	PlayerId player = 0;
	EntityId building = 0;
	Vec2 target;
	// what they do something with there, as with an InteractCommand
	EntityId target_entity = no_entity;

	bool operator==(const RallyCommand&) const = default;
};

// improves all units of a type, those that exist and those to come
struct ImproveCommand
{
	PlayerId player = 0;
	uint32_t type = 0;
	// Stat, or beyond it for the armor against the other weapons
	uint32_t stat = 0;

	bool operator==(const ImproveCommand&) const = default;
};

// takes the passengers of transports as close to the target as possible, from where they go on to it
struct UnloadCommand
{
	PlayerId player = 0;
	std::vector<EntityId> entities;
	Vec2 target;
	bool is_queued = false;

	bool operator==(const UnloadCommand&) const = default;
};

// what units do about enemies without an order
enum class Stance : uint32_t
{
	// goes after whoever it sees
	Aggressive,
	// the same, but not far, and comes back
	Guard,
	// only attacks from where it stands
	Hold,
	// never attacks on its own
	Peaceful
};
constexpr uint32_t stance_count = 4;

struct StanceCommand
{
	PlayerId player = 0;
	std::vector<EntityId> entities;
	Stance stance = Stance::Guard;

	bool operator==(const StanceCommand&) const = default;
};

// whether gates stay closed for everybody
struct LockCommand
{
	PlayerId player = 0;
	std::vector<EntityId> entities;
	bool is_locked = false;

	bool operator==(const LockCommand&) const = default;
};

// own units and buildings, for good
struct DestroyCommand
{
	PlayerId player = 0;
	std::vector<EntityId> entities;

	bool operator==(const DestroyCommand&) const = default;
};

// at a market: sells an amount of the resource for gold, or buys it
struct ExchangeCommand
{
	PlayerId player = 0;
	EntityId market = 0;
	// in Resources
	uint32_t resource = 0;
	bool is_sale = true;

	bool operator==(const ExchangeCommand&) const = default;
};

// what each of them can do according to its Skills
struct AbilityCommand
{
	PlayerId player = 0;
	std::vector<EntityId> entities;
	// only for some
	Vec2 target;

	bool operator==(const AbilityCommand&) const = default;
};

// one of EntityType::powers, by the one among them that is closest to the target and can do it
struct PowerCommand
{
	PlayerId player = 0;
	std::vector<EntityId> entities;
	// in Rules::powers
	uint32_t power = 0;
	// only for some
	Vec2 target;

	bool operator==(const PowerCommand&) const = default;
};

enum class Cheat : uint32_t
{
	// adds the value to every resource
	Resources,
	NextEpoch,
	// builds and trains at once, unless the value is 0
	FastWork,
	// a unit or building of the type that the value tells
	Create,
	// takes everything from the player
	Defeat
};

// Does what the rules don't allow. As a command, it is a part of replays and saved games.
struct CheatCommand
{
	PlayerId player = 0;
	Cheat cheat = Cheat::Resources;
	// whom it is about
	PlayerId target = 0;
	uint32_t value = 0;
	Vec2 position;

	bool operator==(const CheatCommand&) const = default;
};

// gives resources to another player
struct TributeCommand
{
	PlayerId player = 0;
	PlayerId receiver = 0;
	// in Resources
	uint32_t resource = 0;
	uint32_t amount = 0;

	bool operator==(const TributeCommand&) const = default;
};

// What a player has selected, for scripts that ask for it. It changes nothing else.
struct SelectCommand
{
	PlayerId player = 0;
	std::vector<EntityId> entities;

	bool operator==(const SelectCommand&) const = default;
};

// stays close to something of the own team, and attacks who comes close to it
struct GuardCommand
{
	PlayerId player = 0;
	std::vector<EntityId> entities;
	EntityId target = 0;
	bool is_queued = false;

	bool operator==(const GuardCommand&) const = default;
};

// goes to all places where nobody of the player has been
struct ScoutCommand
{
	PlayerId player = 0;
	std::vector<EntityId> entities;
	bool is_queued = false;

	bool operator==(const ScoutCommand&) const = default;
};

// replays store the position in this list
using Command = std::variant<MoveCommand, StopCommand, InteractCommand, BuildCommand, TrainCommand, CancelCommand, RallyCommand, ImproveCommand, UnloadCommand, CheatCommand, DestroyCommand, StanceCommand, LockCommand, ExchangeCommand, AbilityCommand, TributeCommand, SelectCommand, PowerCommand, GuardCommand, ScoutCommand>;
} // namespace sim
