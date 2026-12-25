#pragma once

#include <chrono>
#include <cstddef>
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
// Plays in the game of a Host. It only does what the host tells, tick by tick. If the connection is lost during the game, it tries to get it
// back, and nothing is missing then.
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

	// the key is Hello::key
	Client(std::string_view address, uint32_t rules_version, std::string name, uint64_t key = 0);
	~Client();
	Client(const Client&) = delete;
	Client& operator=(const Client&) = delete;

	// has to be called often, also while nothing happens
	void update();
	State get_state() const { return state; }
	// for good
	void close(std::string reason);
	// why it is closed
	const std::string& get_error() const { return error; }
	// how long the connection has been lost while it still tries to get it back
	std::optional<float> get_lost_seconds() const { return lost_seconds; }
	// as if the network had failed, for tests
	void lose_connection();

	const Lobby& get_lobby() const { return lobby; }
	void send_wish(const Wish& wish) { send(wish); }
	void send_chat(const std::string& text) { send(Chat{.text = clean_text(text, max_chat_size)}); }
	std::vector<Chat> take_chats() { return std::exchange(chats, {}); }

	// once, with the settings of the game
	std::optional<std::string> take_start() { return std::exchange(start, std::nullopt); }
	void send_loaded(uint64_t hash);
	void send_commands(std::vector<sim::Command> commands);
	void send_progress(uint64_t tick_count, std::optional<uint64_t> hash);
	void send_pause(bool wants_pause) { send(Pause{.is_paused = wants_pause}); }
	// those that have arrived but haven't been taken
	std::size_t get_waiting_tick_count() const { return ticks.size(); }
	std::optional<std::vector<sim::Command>> take_tick();
	bool is_paused() const { return paused; }
	uint32_t get_speed() const { return speed; }

private:
	using Clock = std::chrono::steady_clock;

	std::string address;
	// while it connects
	std::optional<Connector> connector;
	std::optional<Connection> connection;
	uint32_t rules_version;
	std::string name;
	uint64_t key;
	State state = State::Connecting;
	std::string error;
	Lobby lobby;
	std::vector<Chat> chats;
	std::optional<std::string> start;
	uint64_t token = 0;
	std::optional<uint64_t> loaded_hash;
	std::deque<std::vector<sim::Command>> ticks;
	uint64_t received_ticks = 0;
	// the last one
	Progress progress;
	// messages with commands that the host may not have got, and how many came before them
	std::deque<std::vector<std::byte>> sent_commands;
	uint64_t confirmed_commands = 0;
	bool paused = false;
	uint32_t speed = 1;
	std::optional<float> lost_seconds;
	float seconds_until_attempt = 0.0f;
	Clock::time_point last_update = Clock::now();
	float seconds_until_ping = 0.0f;
	float silence = 0.0f;

	void send(const Message& message);
	// returns whether there is a connection
	bool connect(float seconds);
	void handle(Message message);
	void confirm_commands(uint64_t count);
};
} // namespace net
