#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "net/connection.hpp"
#include "net/message.hpp"

namespace net
{
// The one that the others connect to. It decides what happens in each tick: it collects the commands of everybody and sends them out in one order.
// Player 1 is whoever hosts.
class Host
{
public:
	struct Joined
	{
		sim::PlayerId player;
	};
	struct Left
	{
		sim::PlayerId player;
		std::string name;
	};
	struct Wished
	{
		sim::PlayerId player;
		Wish wish;
	};
	// somebody wants the game to stop or to go on
	struct PauseWished
	{
		sim::PlayerId player;
		bool is_paused;
	};
	// Somebody's game isn't the same anymore. That one is out.
	struct Differed
	{
		sim::PlayerId player;
		uint64_t tick_count;
	};
	using Event = std::variant<Joined, Left, Wished, PauseWished, Differed, Chat>;

	// see Listener
	Host(uint16_t port, uint32_t rules_version, std::string name, bool only_here = false);
	~Host();
	Host(const Host&) = delete;
	Host& operator=(const Host&) = delete;

	// has to be called often, also while nothing happens
	void update();
	std::vector<Event> take_events() { return std::exchange(events, {}); }
	uint16_t get_port() const { return listener.get_port(); }

	// What the game will be like, and which players are for people. Whoever has another one by now has to go.
	void set_lobby(std::string settings, const std::array<bool, max_player_count>& is_for_person);
	// of the people by player - 1
	std::array<std::string, max_player_count> get_names() const;
	bool is_person(sim::PlayerId player) const;
	void remove(sim::PlayerId player, const std::string& reason);
	// nobody can join anymore; what set_lobby() got is the game
	void start();
	bool has_started() const { return is_started; }
	// the hash is that of the own world before the first tick
	bool are_all_loaded(uint64_t hash);
	// who isn't yet
	std::vector<std::string> get_loading_names() const;

	// what the others want to do, only for their own players
	std::vector<sim::Command> take_commands();
	// what happens in the next tick, in all games
	void send_tick(const std::vector<sim::Command>& tick_commands);
	// of the own world, to compare it with those of the others
	void add_hash(uint64_t tick_count, uint64_t hash);
	// how many ticks the slowest one is behind, and who that is
	struct Lag
	{
		uint64_t ticks = 0;
		std::string name;
	};
	Lag get_lag() const;
	void set_paused(bool is_paused);
	void set_speed(uint32_t speed);
	// from player 1, or the game itself if it is 0; it is an event here as well
	void send_chat(sim::PlayerId player, const std::string& text);

private:
	using Clock = std::chrono::steady_clock;

	struct Peer
	{
		Connection connection;
		// 0 until it has said who it is
		sim::PlayerId player = 0;
		std::string name;
		bool is_loaded = false;
		uint64_t loaded_hash = 0;
		uint64_t tick_count = 0;
		// what of its commands waits for the next tick
		std::size_t waiting_commands = 0;
		std::size_t waiting_bytes = 0;
		// how long nothing came from it, in seconds
		float silence = 0.0f;
		// it only has to get the last message
		bool is_leaving = false;
	};

	Listener listener;
	uint32_t rules_version;
	std::string name;
	std::vector<Peer> peers;
	std::string settings;
	std::array<bool, max_player_count> is_for_person{};
	bool is_started = false;
	uint64_t sent_ticks = 0;
	// by the number of ticks, those that not everybody has confirmed yet
	std::map<uint64_t, uint64_t> hashes;
	std::vector<sim::Command> commands;
	std::vector<Event> events;
	Clock::time_point last_update = Clock::now();
	float seconds_until_ping = 0.0f;

	void send(Peer& peer, const Message& message);
	void send_to_all(const Message& message);
	void send_lobby();
	void refuse(Peer& peer, const std::string& reason);
	void drop(Peer& peer);
	void handle(Peer& peer, const Message& message, std::size_t size);
	void welcome(Peer& peer, const Hello& hello);
	void check(Peer& peer, const Progress& progress);
};
} // namespace net
