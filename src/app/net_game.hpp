#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "app/match.hpp"
#include "net/client.hpp"
#include "net/host.hpp"

namespace app
{
// A game with other people, from when they meet until it ends, for whoever hosts it and for those who join.
class NetGame
{
public:
	struct ChatLine
	{
		std::string text;
		// 0 for what the game says
		sim::PlayerId player = 0;
		std::chrono::steady_clock::time_point time;
	};
	// of the simulation: how often the machines compare their worlds, and how far the others can be behind until the host waits for them
	static constexpr uint64_t ticks_between_hashes = 10 * sim::ticks_per_second;
	static constexpr uint64_t ticks_between_reports = sim::ticks_per_second;
	static constexpr uint64_t max_lag = 5 * sim::ticks_per_second;

	// Hosts one, where whoever isn't a computer has to join; only_here is for trying it out on one machine. Throws a std::runtime_error if the
	// port can't be used.
	NetGame(const std::string& name, SkirmishSettings settings, bool only_here);
	// joins one
	NetGame(const std::string& name, const std::string& address);

	// has to be called in every frame
	void update();
	bool is_host() const { return host.has_value(); }
	bool is_connecting() const { return client && client->get_state() == net::Client::State::Connecting; }
	// that it is over for this machine, and why
	bool is_closed() const { return client && client->get_state() == net::Client::State::Closed; }
	const std::string& get_error() const { return client ? client->get_error() : no_error; }
	// whoever is at this machine
	sim::PlayerId get_player() const { return host ? sim::PlayerId(1) : client->get_lobby().player; }
	// by player - 1; empty for the computer
	std::array<std::string, net::max_player_count> get_names() const { return host ? host->get_names() : client->get_lobby().names; }
	// where others can connect to
	const std::vector<std::string>& get_addresses() const { return addresses; }

	// before the game
	const SkirmishSettings& get_settings() const { return settings; }
	// Only for the host. Which places are for people is decided by it, who has them by who is there.
	void set_settings(const SkirmishSettings& new_settings);
	// what a client wants for itself; the host has to agree
	void wish(const PlayerSettings& wanted);
	// that nobody is missing and somebody can win
	bool can_start() const;
	void start();
	// once, when the game starts
	bool take_start() { return std::exchange(is_starting, false); }

	void send_chat(const std::string& text);
	// only the last ones
	const std::vector<ChatLine>& get_chat() const { return chat; }
	// with those that aren't kept anymore
	uint64_t get_chat_count() const { return chat_count; }

	// during the game
	void set_loaded(uint64_t hash);
	// whom everybody waits for; empty if the game can go on
	std::string get_waiting_text() const;
	// how many ticks the slowest one is behind
	uint64_t get_lag() const { return host ? host->get_lag().ticks : 0; }
	bool is_paused() const { return paused; }
	void toggle_pause();
	int get_speed() const { return speed; }
	void set_speed(int new_speed);
	// for clients: how many ticks have arrived, and the next one
	std::size_t get_waiting_tick_count() const { return client ? client->get_waiting_tick_count() : 0; }
	std::optional<std::vector<sim::Command>> take_tick() { return client ? client->take_tick() : std::nullopt; }
	void send_commands(std::vector<sim::Command> commands);
	// for the host: what the others want, and what everybody does then
	std::vector<sim::Command> take_commands() { return host ? host->take_commands() : std::vector<sim::Command>(); }
	void send_tick(const std::vector<sim::Command>& commands)
	{
		if (host) host->send_tick(commands);
	}
	// after each tick; only gets the hash if it is needed
	template<class GetHash>
	void report(uint64_t tick_count, const GetHash& get_hash)
	{
		const bool has_hash = tick_count % ticks_between_hashes == 0;
		if (host && has_hash) host->add_hash(tick_count, get_hash());
		if (client && tick_count % ticks_between_reports == 0) client->send_progress(tick_count, has_hash ? std::optional<uint64_t>(get_hash()) : std::nullopt);
	}
	// for the host: who has left since the last time and has to be replaced
	std::vector<sim::PlayerId> take_leavers() { return std::exchange(leavers, {}); }
	// whether somebody's world was another one, since the last time
	bool take_difference() { return std::exchange(has_difference, false); }

private:
	std::optional<net::Host> host;
	std::optional<net::Client> client;
	std::string no_error;
	std::vector<std::string> addresses;
	SkirmishSettings settings;
	std::vector<ChatLine> chat;
	uint64_t chat_count = 0;
	std::vector<sim::PlayerId> leavers;
	bool is_starting = false;
	bool has_started = false;
	bool has_difference = false;
	bool paused = false;
	int speed = 1;
	// of the own world before the first tick
	std::optional<uint64_t> loaded_hash;
	bool are_all_loaded = false;

	std::string get_name(sim::PlayerId player) const;
	void add_line(std::string text, sim::PlayerId player = 0);
	void handle(const net::Host::Event& event);
	void grant(sim::PlayerId player, const net::Wish& wish);
	void send_settings();
};
} // namespace app
