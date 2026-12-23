#include "net/client.hpp"

#include <algorithm>
#include <stdexcept>

namespace net
{
namespace
{
constexpr float ping_interval = 1.0f;
// the host also loads the game
constexpr float max_silence = 120.0f;
constexpr float max_update_seconds = 0.25f;
} // namespace

Client::Client(std::string_view address, uint32_t rules_version, std::string new_name) : connector(address), rules_version(rules_version), name(clean_text(std::move(new_name), max_name_size)) {}

Client::~Client()
{
	if (connection) connection->close();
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
	if (connection) connection->close();
}

void Client::update()
{
	const Clock::time_point now = Clock::now();
	const float seconds = std::min(std::chrono::duration<float>(now - last_update).count(), max_update_seconds);
	last_update = now;
	if (state == State::Closed) return;
	if (!connection)
	{
		if (!connector.is_done()) return;
		connection = connector.take();
		if (!connection)
		{
			close(connector.get_error());
			return;
		}
		send(Hello{.rules_version = rules_version, .name = name});
	}
	seconds_until_ping -= seconds;
	if (seconds_until_ping <= 0.0f)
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
	if (!connection->is_open()) close("The host is gone");
	else if (silence > max_silence) close("The host doesn't answer anymore");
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
		state = State::Game;
	}
	else if (Commands* const tick = std::get_if<Commands>(&message))
	{
		if (state != State::Game) throw std::runtime_error("The game hasn't started");
		ticks.push_back(std::move(tick->commands));
	}
	else if (const Pause* const pause = std::get_if<Pause>(&message)) paused = pause->is_paused;
	else if (const Speed* const new_speed = std::get_if<Speed>(&message)) speed = new_speed->speed;
	else if (!std::holds_alternative<Ping>(message)) throw std::runtime_error("This is not for a client");
}

std::optional<std::vector<sim::Command>> Client::take_tick()
{
	if (ticks.empty()) return std::nullopt;
	std::vector<sim::Command> tick = std::move(ticks.front());
	ticks.pop_front();
	return tick;
}
} // namespace net
