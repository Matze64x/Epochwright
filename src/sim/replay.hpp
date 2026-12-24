#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "sim/command.hpp"
#include "sim/world.hpp"

namespace sim
{
// Raise it whenever the rules or the format change: replays and saved games only work with the same one, and updates that would lose
// saved games ask first (scripts/make_release.ps1 reads it here).
inline constexpr uint64_t replay_version = 16;

// A game as the commands that were given in it. Together with the setup it started from, it can be played again.
struct Replay
{
	struct Tick
	{
		// how many ticks came before it
		uint64_t index = 0;
		std::vector<Command> commands;

		bool operator==(const Tick&) const = default;
	};
	// the state after this many ticks
	struct Checkpoint
	{
		uint64_t tick_count = 0;
		uint64_t hash = 0;

		bool operator==(const Checkpoint&) const = default;
	};

	// tells which setup it belongs to
	std::string map_name;
	// only those with commands, in ascending order
	std::vector<Tick> ticks;
	// in ascending order; the last one is the end of the game
	std::vector<Checkpoint> checkpoints;

	bool operator==(const Replay&) const = default;
};

// Runs a world and keeps its replay.
class Recorder
{
public:
	Recorder(const Setup& setup, std::string map_name);

	void tick(std::vector<Command> commands);
	const World& get_world() const { return world; }
	// of the world; free after the ticks of checkpoints, which have it already
	uint64_t get_hash() const;
	// up to now
	Replay get_replay() const;

private:
	World world;
	Replay replay;
};

// Plays it again. Returns the first checkpoint at which the state differs, or none if all of them match.
std::optional<Replay::Checkpoint> find_difference(const Setup& setup, const Replay& replay);

// only the commands, to send them somewhere
std::vector<std::byte> write_commands(std::span<const Command> commands);
// throws a std::runtime_error if the data is something else
std::vector<Command> read_commands(std::span<const std::byte> data);

std::vector<std::byte> write_replay(const Replay& replay);
// throws a std::runtime_error if the data is not a replay
Replay read_replay(std::span<const std::byte> data);
} // namespace sim
