#pragma once

#include <chrono>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "net/connection.hpp"
#include "net/message.hpp"

namespace net
{
// Plays in the game of a Host. It only does what the host tells, tick by tick.
class Client
{
public:
	enum class State : uint8_t
	{
		Connecting,
		// before the game
		Lobby,
		// from when the host has started it
		Game,
		Closed
	};

	Client(std::string_view address, uint32_t rules_version, std::string name);
	~Client();
	Client(const Client&) = delete;
	Client& operator=(const Client&) = delete;

	// has to be called often, also while nothing happens
	void update();
	State get_state() const { return state; }
	// why it is closed
	const std::string& get_error() const { return error; }

	const Lobby& get_lobby() const { return lobby; }
	void send_wish(const Wish& wish) { send(wish); }
	void send_chat(const std::string& text) { send(Chat{.text = clean_text(text, max_chat_size)}); }
	std::vector<Chat> take_chats() { return std::exchange(chats, {}); }

	// once, with the settings of the game
	std::optional<std::string> take_start() { return std::exchange(start, std::nullopt); }
	void send_loaded(uint64_t hash) { send(Loaded{.hash = hash}); }
	void send_commands(std::vector<sim::Command> commands) { send(Commands{.commands = std::move(commands)}); }
	void send_progress(uint64_t tick_count, std::optional<uint64_t> hash) { send(Progress{.tick_count = tick_count, .hash = hash}); }
	void send_pause(bool wants_pause) { send(Pause{.is_paused = wants_pause}); }
	// those that have arrived but haven't been taken
	std::size_t get_waiting_tick_count() const { return ticks.size(); }
	std::optional<std::vector<sim::Command>> take_tick();
	bool is_paused() const { return paused; }
	uint32_t get_speed() const { return speed; }

private:
	using Clock = std::chrono::steady_clock;

	Connector connector;
	std::optional<Connection> connection;
	uint32_t rules_version;
	std::string name;
	State state = State::Connecting;
	std::string error;
	Lobby lobby;
	std::vector<Chat> chats;
	std::optional<std::string> start;
	std::deque<std::vector<sim::Command>> ticks;
	bool paused = false;
	uint32_t speed = 1;
	Clock::time_point last_update = Clock::now();
	float seconds_until_ping = 0.0f;
	float silence = 0.0f;

	void send(const Message& message);
	void handle(Message message);
	void close(std::string reason);
};
} // namespace net
