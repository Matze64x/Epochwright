#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

#include "sim/command.hpp"

namespace net
{
// raise it whenever the messages change, or what the settings of a game mean
constexpr uint32_t protocol_version = 5;
constexpr std::size_t max_player_count = 8;
constexpr std::size_t max_name_size = 24;
constexpr std::size_t max_chat_size = 200;

// What the messages are, in both directions. What comes from others is checked when it is read, but whether it makes sense in the
// game has to be checked by whoever uses it.

// the first one of a client
struct Hello
{
	uint32_t protocol = protocol_version;
	// has to be the same, as everybody runs the same simulation
	uint32_t rules_version = 0;
	std::string name;
	// Of the player's computer, always the same one. Who shows it gets the old place in a game that has already started; 0 for none.
	uint64_t key = 0;
	bool operator==(const Hello&) const = default;
};

// the client can't play; the connection ends
struct Refusal
{
	std::string reason;
	bool operator==(const Refusal&) const = default;
};

// the state before the game starts, whenever something changes
struct Lobby
{
	// what the game will be like, for the app
	std::string settings;
	// of the people by player - 1; empty where there is nobody
	std::array<std::string, max_player_count> names;
	// who gets this
	sim::PlayerId player = 0;
	bool operator==(const Lobby&) const = default;
};

// what a client would like to be; the app knows what the numbers are
struct Wish
{
	uint32_t color = 0;
	uint32_t team = 0;
	uint32_t civilization = 0;
	bool operator==(const Wish&) const = default;
};

struct Chat
{
	// 0 is the game itself; clients don't have to fill it in
	sim::PlayerId player = 0;
	std::string text;
	bool operator==(const Chat&) const = default;
};

struct Start
{
	std::string settings;
	// who comes back after losing the connection shows it
	uint64_t token = 0;
	bool operator==(const Start&) const = default;
};

// a client is ready to play; the hash is that of the world before the first tick
struct Loaded
{
	uint64_t hash = 0;
	bool operator==(const Loaded&) const = default;
};

// from clients what they want to do; from the host what everybody does in the next tick
struct Commands
{
	std::vector<sim::Command> commands;
	bool operator==(const Commands&) const = default;
};

// how far a client is, now and then
struct Progress
{
	uint64_t tick_count = 0;
	// of the world at that time
	std::optional<uint64_t> hash;
	bool operator==(const Progress&) const = default;
};

// from clients that they want it, from the host that it is so
struct Pause
{
	bool is_paused = false;
	bool operator==(const Pause&) const = default;
};

// how many times as fast as usual the game is
struct Speed
{
	uint32_t speed = 1;
	bool operator==(const Speed&) const = default;
};

// That the other side is still there. The host tells how many messages with commands it has got, which the client doesn't need to keep.
struct Ping
{
	uint64_t command_count = 0;
	bool operator==(const Ping&) const = default;
};

// the first one of a client that has lost the connection during the game
struct Resume
{
	uint32_t protocol = protocol_version;
	uint32_t rules_version = 0;
	uint64_t token = 0;
	// how many have arrived
	uint64_t tick_count = 0;
	bool operator==(const Resume&) const = default;
};

// the answer, before the missing ticks
struct Resumed
{
	// how many messages with commands the host has got
	uint64_t command_count = 0;
	bool operator==(const Resumed&) const = default;
};

// a client doesn't come back
struct Leave
{
	bool operator==(const Leave&) const = default;
};

using Message = std::variant<Hello, Refusal, Lobby, Wish, Chat, Start, Loaded, Commands, Progress, Pause, Speed, Ping, Resume, Resumed, Leave>;

std::vector<std::byte> write_message(const Message& message);
// throws a std::runtime_error if it isn't a message
Message read_message(std::span<const std::byte> data);

// without what can't be shown, and not too long
std::string clean_text(std::string text, std::size_t max_size);
} // namespace net
