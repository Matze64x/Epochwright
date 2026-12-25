#include "net/client.hpp"

#include <algorithm>
#include <stdexcept>

namespace net
{
namespace
{
constexpr float ping_interval = 1.0f;
// before the first tick, the host also loads the game
constexpr float max_loading_silence = 120.0f;
// The host tells every second that it is there.
constexpr float max_silence = 8.0f;
constexpr float max_update_seconds = 0.25f;
constexpr float seconds_between_attempts = 1.0f;
// a little longer than the host keeps the place
constexpr float max_lost_seconds = 65.0f;
} // namespace

Client::Client(std::string_view address, uint32_t rules_version, std::string new_name, uint64_t key) : address(address), connector(std::in_place, address), rules_version(rules_version), name(clean_text(std::move(new_name), max_name_size)), key(key) {}

Client::~Client()
{
	close("");
}

void Client::send(const Message& message)
{
	if (connection) connection->send(write_message(message));
}

void Client::close(std::string reason)
{
	if (state == State::Closed) return;
	state = State::Closed;
	error = std::move(reason);
	lost_seconds.reset();
	connector.reset();
	if (!connection) return;
	send(Leave());
	connection->finish();
	connection->wait_for_end(std::chrono::steady_clock::now() + max_goodbye);
}

void Client::lose_connection()
{
	connection.reset();
	if (state != State::Game)
	{
		close("The host is gone");
		return;
	}
	if (!lost_seconds) lost_seconds = 0.0f;
	seconds_until_attempt = 0.0f;
}

bool Client::connect(float seconds)
{
	if (connection) return true;
	if (lost_seconds)
	{
		*lost_seconds += seconds;
		if (*lost_seconds > max_lost_seconds)
		{
			close("The connection to the host is lost");
			return false;
		}
		seconds_until_attempt -= seconds;
		if (!connector && seconds_until_attempt <= 0.0f) connector.emplace(address);
	}
	if (!connector || !connector->is_done()) return false;
	connection = connector->take();
	const std::string problem = connector->get_error();
	connector.reset();
	silence = 0.0f;
	if (!connection)
	{
		if (lost_seconds) seconds_until_attempt = seconds_between_attempts;
		else close(problem);
		return false;
	}
	if (lost_seconds) send(Resume{.rules_version = rules_version, .token = token, .tick_count = received_ticks});
	else send(Hello{.rules_version = rules_version, .name = name, .key = key});
	return true;
}

void Client::update()
{
	const Clock::time_point now = Clock::now();
	const float seconds = std::min(std::chrono::duration<float>(now - last_update).count(), max_update_seconds);
	last_update = now;
	if (state == State::Closed || !connect(seconds)) return;
	if (lost_seconds) *lost_seconds += seconds;
	seconds_until_ping -= seconds;
	if (seconds_until_ping <= 0.0f && !lost_seconds)
	{
		seconds_until_ping = ping_interval;
		send(Ping());
	}
	connection->update();
	silence += seconds;
	while (state != State::Closed)
	{
		const std::optional<std::vector<std::byte>> data = connection->take_message();
		if (!data) break;
		silence = 0.0f;
		try
		{
			handle(read_message(*data));
		}
		catch (const std::runtime_error&)
		{
			close("The host has sent something unknown");
		}
	}
	if (state == State::Closed) return;
	const float limit = received_ticks == 0 ? max_loading_silence : max_silence;
	if (!connection->is_open() || silence > limit) lose_connection();
}

void Client::send_loaded(uint64_t hash)
{
	loaded_hash = hash;
	send(Loaded{.hash = hash});
}

void Client::send_commands(std::vector<sim::Command> commands)
{
	sent_commands.push_back(write_message(Commands{.commands = std::move(commands)}));
	// otherwise as soon as it is back
	if (connection && !lost_seconds) connection->send(sent_commands.back());
}

void Client::send_progress(uint64_t tick_count, std::optional<uint64_t> hash)
{
	progress = {.tick_count = tick_count, .hash = hash};
	if (!lost_seconds) send(progress);
}

void Client::confirm_commands(uint64_t count)
{
	for (; confirmed_commands < count && !sent_commands.empty(); confirmed_commands++) sent_commands.pop_front();
}

void Client::handle(Message message)
{
	if (const Refusal* const refusal = std::get_if<Refusal>(&message)) close(refusal->reason);
	else if (Lobby* const new_lobby = std::get_if<Lobby>(&message))
	{
		if (state == State::Game) return;
		lobby = std::move(*new_lobby);
		state = State::Lobby;
	}
	else if (Chat* const chat = std::get_if<Chat>(&message)) chats.push_back(std::move(*chat));
	else if (Start* const new_start = std::get_if<Start>(&message))
	{
		if (state != State::Lobby) throw std::runtime_error("The game has started twice");
		start = std::move(new_start->settings);
		token = new_start->token;
		state = State::Game;
	}
	else if (Commands* const tick = std::get_if<Commands>(&message))
	{
		if (state != State::Game) throw std::runtime_error("The game hasn't started");
		ticks.push_back(std::move(tick->commands));
		received_ticks++;
	}
	else if (const Pause* const pause = std::get_if<Pause>(&message)) paused = pause->is_paused;
	else if (const Speed* const new_speed = std::get_if<Speed>(&message)) speed = new_speed->speed;
	else if (const Ping* const ping = std::get_if<Ping>(&message)) confirm_commands(ping->command_count);
	else if (const Resumed* const resumed = std::get_if<Resumed>(&message))
	{
		if (!lost_seconds) throw std::runtime_error("Nothing was lost");
		lost_seconds.reset();
		confirm_commands(resumed->command_count);
		if (loaded_hash) send(Loaded{.hash = *loaded_hash});
		// the host may be waiting for the one that got lost
		send(progress);
		for (const std::vector<std::byte>& data : sent_commands) connection->send(data);
	}
	else throw std::runtime_error("This is not for a client");
}

std::optional<std::vector<sim::Command>> Client::take_tick()
{
	if (ticks.empty()) return std::nullopt;
	std::vector<sim::Command> tick = std::move(ticks.front());
	ticks.pop_front();
	return tick;
}
} // namespace net
