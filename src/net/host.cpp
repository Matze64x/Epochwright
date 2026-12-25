#include "net/host.hpp"

#include <algorithm>
#include <random>
#include <stdexcept>
#include <utility>

namespace net
{
namespace
{
constexpr float ping_interval = 1.0f;
// loading takes a while, during which nothing is sent
constexpr float max_loading_silence = 120.0f;
constexpr float max_silence = 20.0f;
// until the computer takes over
constexpr float max_away = 60.0f;
// for the last message, or until somebody says who it is
constexpr float max_visit = 5.0f;
constexpr std::size_t max_peer_count = 16;
// of one player; those of everybody together still fit into a message
constexpr std::size_t max_waiting_commands = 256;
constexpr std::size_t max_waiting_bytes = max_message_size / 16;
// if this machine itself did something else, it isn't the others' fault
constexpr float max_update_seconds = 0.25f;

sim::PlayerId get_player(const sim::Command& command)
{
	return std::visit([](const auto& c) { return c.player; }, command);
}
} // namespace

Host::Host(uint16_t port, uint32_t rules_version, std::string new_name, bool only_here) : listener(port, only_here), rules_version(rules_version), name(clean_text(std::move(new_name), max_name_size)) {}

Host::~Host()
{
	for (Peer& peer : peers)
	{
		if (peer.player != 0) send(peer, Refusal{.reason = "The host has left"});
		peer.connection.finish();
	}
	const Clock::time_point end = Clock::now() + max_goodbye;
	for (Peer& peer : peers) peer.connection.wait_for_end(end);
}

void Host::send(Peer& peer, const Message& message)
{
	peer.connection.send(write_message(message));
}

void Host::send_to_all(const Message& message)
{
	const std::vector<std::byte> data = write_message(message);
	for (Peer& peer : peers)
	{
		if (peer.player != 0 && !peer.is_leaving) peer.connection.send(data);
	}
}

void Host::update()
{
	const Clock::time_point now = Clock::now();
	const float seconds = std::min(std::chrono::duration<float>(now - last_update).count(), max_update_seconds);
	last_update = now;
	while (std::optional<Connection> connection = listener.accept())
	{
		if (peers.size() < max_peer_count) peers.push_back(Peer{.connection = std::move(*connection)});
	}
	for (std::size_t i = 0; i < peers.size(); i++)
	{
		Peer& peer = peers[i];
		peer.connection.update();
		peer.silence += seconds;
		while (!peer.is_leaving && !peer.is_gone)
		{
			const std::optional<std::vector<std::byte>> data = peer.connection.take_message();
			if (!data) break;
			peer.silence = 0.0f;
			try
			{
				handle(peer, read_message(*data), data->size());
			}
			catch (const std::runtime_error&)
			{
				// whoever sends something else isn't the game
				drop(peer);
			}
		}
		// nobody reads them anymore
		while (peer.is_leaving && peer.connection.take_message()) {}
		const float limit = peer.is_leaving || peer.player == 0 ? max_visit : is_started && !peer.is_loaded ? max_loading_silence : max_silence;
		if (peer.is_gone || (peer.connection.is_open() && peer.silence <= limit)) continue;
		if (is_started && peer.player != 0) wait_for(peer, seconds);
		else drop(peer);
	}
	std::erase_if(peers, [](const Peer& peer) { return peer.is_gone; });
	// after reading, as they may have left
	seconds_until_ping -= seconds;
	if (seconds_until_ping <= 0.0f)
	{
		seconds_until_ping = ping_interval;
		for (Peer& peer : peers)
		{
			if (peer.player != 0) send(peer, Ping{.command_count = peer.command_count});
		}
	}
}

void Host::wait_for(Peer& peer, float seconds)
{
	if (!peer.away_seconds)
	{
		peer.connection.close();
		peer.away_seconds = 0.0f;
		events.push_back(Lost{.player = peer.player});
	}
	*peer.away_seconds += seconds;
	if (*peer.away_seconds > max_away) drop(peer);
}

// It stays in the list until the end of the update.
void Host::drop(Peer& peer)
{
	peer.connection.close();
	peer.is_gone = true;
	const sim::PlayerId player = std::exchange(peer.player, sim::PlayerId(0));
	peer.is_leaving = true;
	if (player == 0) return;
	events.push_back(Left{.player = player, .name = peer.name});
	if (!is_started) send_lobby();
}

void Host::refuse(Peer& peer, const std::string& reason)
{
	send(peer, Refusal{.reason = reason});
	peer.connection.update();
	peer.is_leaving = true;
	peer.silence = 0.0f;
	const sim::PlayerId player = std::exchange(peer.player, sim::PlayerId(0));
	if (player == 0) return;
	events.push_back(Left{.player = player, .name = peer.name});
	if (!is_started) send_lobby();
}

std::vector<sim::Command> Host::take_commands()
{
	for (Peer& peer : peers)
	{
		peer.waiting_commands = 0;
		peer.waiting_bytes = 0;
	}
	return std::exchange(commands, {});
}

void Host::handle(Peer& peer, const Message& message, std::size_t size)
{
	if (const Hello* const hello = std::get_if<Hello>(&message))
	{
		if (peer.player != 0) throw std::runtime_error("Somebody said hello twice");
		welcome(peer, *hello);
		return;
	}
	if (const Resume* const wanted = std::get_if<Resume>(&message))
	{
		if (peer.player != 0) throw std::runtime_error("Somebody has come back twice");
		resume(peer, *wanted);
		return;
	}
	if (peer.player == 0) throw std::runtime_error("Somebody didn't say hello");
	if (std::holds_alternative<Leave>(message))
	{
		drop(peer);
		return;
	}
	if (const Wish* const wish = std::get_if<Wish>(&message))
	{
		if (!is_started) events.push_back(Wished{.player = peer.player, .wish = *wish});
	}
	else if (const Chat* const chat = std::get_if<Chat>(&message))
	{
		if (!chat->text.empty()) send_chat(peer.player, chat->text);
	}
	else if (const Loaded* const loaded = std::get_if<Loaded>(&message))
	{
		if (!is_started) throw std::runtime_error("Somebody has started too early");
		peer.is_loaded = true;
		peer.loaded_hash = loaded->hash;
	}
	else if (const Commands* const wanted = std::get_if<Commands>(&message))
	{
		if (!is_started) return;
		peer.command_count++;
		// the rest is ignored, as during a long pause
		if (peer.waiting_commands + wanted->commands.size() > max_waiting_commands || peer.waiting_bytes + size > max_waiting_bytes) return;
		peer.waiting_commands += wanted->commands.size();
		peer.waiting_bytes += size;
		for (const sim::Command& command : wanted->commands)
		{
			// nobody plays for others or cheats
			if (get_player(command) == peer.player && !std::holds_alternative<sim::CheatCommand>(command)) commands.push_back(command);
		}
	}
	else if (const Progress* const progress = std::get_if<Progress>(&message)) check(peer, *progress);
	else if (const Pause* const pause = std::get_if<Pause>(&message)) events.push_back(PauseWished{.player = peer.player, .is_paused = pause->is_paused});
	else if (!std::holds_alternative<Ping>(message)) throw std::runtime_error("This is not for the host");
}

void Host::welcome(Peer& peer, const Hello& hello)
{
	if (hello.protocol != protocol_version || hello.rules_version != rules_version)
	{
		refuse(peer, "The host has another version of the game. Both need the same one.");
		return;
	}
	if (is_started)
	{
		refuse(peer, "The game has already started");
		return;
	}
	for (std::size_t i = 1; i < max_player_count; i++)
	{
		if (!is_for_person[i] || is_person(sim::PlayerId(i + 1))) continue;
		peer.player = sim::PlayerId(i + 1);
		peer.name = hello.name.empty() ? "Player " + std::to_string(i + 1) : hello.name;
		events.push_back(Joined{.player = peer.player});
		send_lobby();
		return;
	}
	refuse(peer, "There is no room for another player");
}

void Host::resume(Peer& peer, const Resume& wanted)
{
	const auto seat = std::ranges::find_if(peers, [&](const Peer& other) { return other.player != 0 && other.token == wanted.token; });
	const bool is_same = wanted.protocol == protocol_version && wanted.rules_version == rules_version;
	if (!is_same || !is_started || seat == peers.end() || wanted.tick_count > sent_ticks || sent_ticks - wanted.tick_count > history.size())
	{
		refuse(peer, "The computer has already taken your place");
		return;
	}
	// the old one may only seem to work
	seat->connection = std::move(peer.connection);
	seat->silence = 0.0f;
	peer.is_gone = true;
	if (std::exchange(seat->away_seconds, std::nullopt)) events.push_back(Returned{.player = seat->player});
	send(*seat, Resumed{.command_count = seat->command_count});
	for (std::size_t i = history.size() - std::size_t(sent_ticks - wanted.tick_count); i < history.size(); i++) seat->connection.send(history[i]);
	send(*seat, Speed{.speed = speed});
	send(*seat, Pause{.is_paused = paused});
}

void Host::check(Peer& peer, const Progress& progress)
{
	if (progress.tick_count > sent_ticks || progress.tick_count < peer.tick_count) throw std::runtime_error("Somebody is somewhere else");
	peer.tick_count = progress.tick_count;
	if (!progress.hash) return;
	const auto own = hashes.find(progress.tick_count);
	if (own == hashes.end() || own->second == *progress.hash) return;
	events.push_back(Differed{.player = peer.player, .tick_count = progress.tick_count});
	refuse(peer, "Your game isn't the same as the host's anymore. This is a bug.");
}

void Host::send_lobby()
{
	Lobby lobby{.settings = settings, .names = get_names()};
	for (Peer& peer : peers)
	{
		if (peer.player == 0 || peer.is_leaving) continue;
		lobby.player = peer.player;
		send(peer, lobby);
	}
}

void Host::set_lobby(std::string new_settings, const std::array<bool, max_player_count>& new_is_for_person)
{
	if (is_started || (settings == new_settings && is_for_person == new_is_for_person)) return;
	settings = std::move(new_settings);
	is_for_person = new_is_for_person;
	for (Peer& peer : peers)
	{
		if (peer.player != 0 && !is_for_person[peer.player - 1u]) refuse(peer, "The host has given your place to somebody else");
	}
	send_lobby();
}

std::array<std::string, max_player_count> Host::get_names() const
{
	std::array<std::string, max_player_count> names;
	names[0] = name.empty() ? "Player 1" : name;
	for (const Peer& peer : peers)
	{
		if (peer.player != 0) names[peer.player - 1u] = peer.name;
	}
	return names;
}

bool Host::is_person(sim::PlayerId player) const
{
	return player == 1 || (player != 0 && std::ranges::contains(peers, player, &Peer::player));
}

void Host::remove(sim::PlayerId player, const std::string& reason)
{
	const auto peer = std::ranges::find(peers, player, &Peer::player);
	if (player != 0 && peer != peers.end()) refuse(*peer, reason);
}

void Host::start()
{
	if (is_started) return;
	is_started = true;
	std::random_device random;
	for (Peer& peer : peers)
	{
		if (peer.player == 0 || peer.is_leaving) continue;
		peer.token = uint64_t(random()) << 32 | random();
		send(peer, Start{.settings = settings, .token = peer.token});
	}
}

bool Host::are_all_loaded(uint64_t hash)
{
	for (Peer& peer : peers)
	{
		if (peer.player == 0 || !peer.is_loaded || peer.loaded_hash == hash) continue;
		// such as another edition of the game
		refuse(peer, "Your copy of Empire Earth has other data than the host's");
	}
	return std::ranges::all_of(peers, [](const Peer& peer) { return peer.player == 0 || peer.is_loaded; });
}

sim::PlayerId Host::get_loading_player() const
{
	const auto peer = std::ranges::find_if(peers, [](const Peer& other) { return other.player != 0 && !other.is_loaded; });
	return peer == peers.end() ? sim::PlayerId(0) : peer->player;
}

std::vector<std::string> Host::get_loading_names() const
{
	std::vector<std::string> names;
	for (const Peer& peer : peers)
	{
		if (peer.player != 0 && !peer.is_loaded) names.push_back(peer.name);
	}
	return names;
}

void Host::send_tick(const std::vector<sim::Command>& tick_commands)
{
	sent_ticks++;
	history.push_back(write_message(Commands{.commands = tick_commands}));
	uint64_t needed = 0;
	for (Peer& peer : peers)
	{
		if (peer.player == 0) continue;
		peer.connection.send(history.back());
		// whoever comes back has at least those that it has told about
		needed = std::max(needed, sent_ticks - peer.tick_count);
	}
	while (history.size() > needed) history.pop_front();
}

void Host::add_hash(uint64_t tick_count, uint64_t hash)
{
	hashes.emplace(tick_count, hash);
	// what everybody has passed isn't needed anymore
	uint64_t last = tick_count;
	for (const Peer& peer : peers)
	{
		if (peer.player != 0) last = std::min(last, peer.tick_count);
	}
	hashes.erase(hashes.begin(), hashes.lower_bound(last));
}

Host::Lag Host::get_lag() const
{
	Lag lag;
	for (const Peer& peer : peers)
	{
		if (peer.player != 0 && sent_ticks - peer.tick_count > lag.ticks) lag = {.ticks = sent_ticks - peer.tick_count, .player = peer.player, .name = peer.name, .is_away = peer.away_seconds.has_value()};
	}
	return lag;
}

void Host::set_paused(bool is_paused)
{
	paused = is_paused;
	send_to_all(Pause{.is_paused = is_paused});
}

void Host::set_speed(uint32_t new_speed)
{
	speed = new_speed;
	send_to_all(Speed{.speed = speed});
}

void Host::send_chat(sim::PlayerId player, const std::string& text)
{
	const Chat chat{.player = player, .text = clean_text(text, max_chat_size)};
	send_to_all(chat);
	events.push_back(chat);
}
} // namespace net
