#include "app/net_game.hpp"

#include <algorithm>
#include <format>
#include <stdexcept>

#include "sim/replay.hpp"

namespace app
{
namespace
{
using Kind = PlayerSettings::Kind;

constexpr std::size_t max_chat_lines = 100;
constexpr uint32_t rules_version = uint32_t(sim::replay_version);
} // namespace

NetGame::NetGame(const std::string& name, SkirmishSettings new_settings, bool only_here) : settings(std::move(new_settings))
{
	host.emplace(net::default_port, rules_version, name, only_here);
	addresses = only_here ? std::vector<std::string>{"127.0.0.1"} : net::find_own_addresses();
	// whoever has it only wants to know this one
	std::ranges::stable_partition(addresses, net::is_tailscale_address);
	settings.is_demo = false;
	settings.players[0].kind = Kind::Person;
	for (PlayerSettings& player : std::span(settings.players).subspan(1))
	{
		if (player.kind == Kind::Person) player.kind = Kind::Open;
	}
	send_settings();
}

NetGame::NetGame(const std::string& name, const std::string& address, uint64_t key)
{
	client.emplace(address, rules_version, name, key);
}

std::string NetGame::get_name(sim::PlayerId player) const
{
	const std::array<std::string, net::max_player_count> names = get_names();
	return player == 0 || player > names.size() || names[player - 1u].empty() ? std::format("Player {}", player) : names[player - 1u];
}

void NetGame::add_line(std::string text, sim::PlayerId player)
{
	chat_count++;
	chat.push_back({.text = std::move(text), .player = player, .time = std::chrono::steady_clock::now()});
	if (chat.size() > max_chat_lines) chat.erase(chat.begin());
}

void NetGame::send_settings()
{
	std::array<bool, net::max_player_count> is_for_person{};
	for (std::size_t i = 0; i < settings.map.player_count; i++) is_for_person[i] = settings.players[i].kind != Kind::Computer;
	host->set_lobby(write_skirmish(settings), is_for_person);
}

void NetGame::update()
{
	if (host)
	{
		host->update();
		for (const net::Host::Event& event : host->take_events()) handle(event);
		if (loaded_hash && !are_all_loaded) are_all_loaded = host->are_all_loaded(*loaded_hash);
		return;
	}
	client->update();
	for (const net::Chat& line : client->take_chats()) add_line(line.player == 0 ? line.text : std::format("{}: {}", get_name(line.player), line.text), line.player);
	if (client->get_state() == net::Client::State::Lobby && !client->get_lobby().settings.empty())
	{
		try
		{
			settings = read_unfinished_skirmish(client->get_lobby().settings);
		}
		catch (const std::runtime_error&)
		{
			// the version is the same, so this doesn't happen; the last ones stay
		}
	}
	if (const std::optional<std::string> game = client->take_start())
	{
		has_started = true;
		try
		{
			settings = read_unfinished_skirmish(*game);
			if (get_player() > settings.map.player_count) throw std::runtime_error("There is no such player");
			is_starting = true;
		}
		catch (const std::runtime_error&)
		{
			client->close("The host has started a game that isn't possible");
		}
	}
	paused = client->is_paused();
	speed = int(client->get_speed());
}

void NetGame::handle(const net::Host::Event& event)
{
	if (const net::Host::Joined* const joined = std::get_if<net::Host::Joined>(&event))
	{
		settings.players[joined->player - 1u].kind = Kind::Person;
		send_settings();
		host->send_chat(0, get_name(joined->player) + " has joined");
	}
	else if (const net::Host::Left* const left = std::get_if<net::Host::Left>(&event))
	{
		if (has_started)
		{
			leavers.push_back(left->player);
			std::erase(returners, left->player);
			host->send_chat(0, left->name + " has left. The computer goes on.");
			return;
		}
		PlayerSettings& place = settings.players[left->player - 1u];
		if (place.kind == Kind::Person) place.kind = Kind::Open;
		send_settings();
		host->send_chat(0, left->name + " has left");
	}
	else if (const net::Host::Lost* const lost = std::get_if<net::Host::Lost>(&event)) host->send_chat(0, get_name(lost->player) + " has lost the connection");
	else if (const net::Host::Returning* const returning = std::get_if<net::Host::Returning>(&event)) host->send_chat(0, get_name(returning->player) + " is coming back");
	else if (const net::Host::Returned* const returned = std::get_if<net::Host::Returned>(&event))
	{
		returners.push_back(returned->player);
		// in case both have happened since the last time
		std::erase(leavers, returned->player);
		host->send_chat(0, get_name(returned->player) + " is back");
	}
	else if (const net::Host::Wished* const wished = std::get_if<net::Host::Wished>(&event)) grant(wished->player, wished->wish);
	else if (const net::Host::PauseWished* const wanted = std::get_if<net::Host::PauseWished>(&event))
	{
		if (!has_started || paused == wanted->is_paused) return;
		paused = wanted->is_paused;
		host->set_paused(paused);
		host->send_chat(0, std::format("{} has {} the game", get_name(wanted->player), paused ? "paused" : "resumed"));
	}
	else if (std::holds_alternative<net::Host::Differed>(event)) has_difference = true;
	else if (const net::Chat* const line = std::get_if<net::Chat>(&event)) add_line(line->player == 0 ? line->text : std::format("{}: {}", get_name(line->player), line->text), line->player);
}

void NetGame::grant(sim::PlayerId player, const net::Wish& wish)
{
	if (has_started || player == 0 || player > settings.map.player_count) return;
	PlayerSettings& place = settings.players[player - 1u];
	const std::span<const PlayerSettings> active = settings.get_active();
	const bool is_color_free = std::ranges::none_of(active, [&](const PlayerSettings& other) { return &other != &place && other.color == wish.color; });
	if (wish.color < player_color_count && is_color_free)
	{
		// of a place that isn't used, which would have it again later
		for (PlayerSettings& other : settings.players)
		{
			if (&other != &place && other.color == wish.color) other.color = place.color;
		}
		place.color = wish.color;
	}
	if (wish.team >= 1 && wish.team <= max_player_count) place.team = wish.team;
	// whether there is such a one is only known when the rules are
	if (wish.civilization >= random_civilization && wish.civilization < 1000) place.civilization = wish.civilization;
	send_settings();
}

void NetGame::set_settings(const SkirmishSettings& new_settings)
{
	if (!host || has_started || settings == new_settings) return;
	settings = new_settings;
	settings.is_demo = false;
	settings.players[0].kind = Kind::Person;
	for (std::size_t i = 1; i < settings.players.size(); i++)
	{
		Kind& kind = settings.players[i].kind;
		if (kind != Kind::Computer) kind = i < settings.map.player_count && host->is_person(sim::PlayerId(i + 1)) ? Kind::Person : Kind::Open;
	}
	send_settings();
}

void NetGame::wish(const PlayerSettings& wanted)
{
	if (client) client->send_wish({.color = wanted.color, .team = wanted.team, .civilization = wanted.civilization});
}

bool NetGame::can_start() const
{
	return host && !has_started && settings.has_opponents() && !std::ranges::contains(settings.get_active(), Kind::Open, &PlayerSettings::kind);
}

void NetGame::start()
{
	if (!can_start()) return;
	host->start();
	has_started = true;
	is_starting = true;
}

void NetGame::send_chat(const std::string& text)
{
	const std::string clean = net::clean_text(text, net::max_chat_size);
	if (clean.empty()) return;
	if (host) host->send_chat(1, clean);
	else client->send_chat(clean);
}

void NetGame::set_loaded(uint64_t hash)
{
	loaded_hash = hash;
	if (client) client->send_loaded(hash);
}

std::string NetGame::get_waiting_text() const
{
	if (!host)
	{
		if (client->get_lost_seconds()) return "The connection is lost. Trying to get it back...";
		return client->get_waiting_tick_count() == 0 && !paused ? "Waiting for the host" : "";
	}
	if (!are_all_loaded)
	{
		std::string names;
		for (const std::string& name : host->get_loading_names()) names += (names.empty() ? "" : ", ") + name;
		return "Waiting until everybody has loaded the map" + (names.empty() ? std::string() : ": " + names);
	}
	if (get_lag_seconds() <= told_lag_seconds) return "";
	const net::Host::Lag lag = host->get_lag();
	return "Waiting for " + lag.name + (lag.is_away ? ", who has lost the connection" : "");
}

float NetGame::get_lag_seconds() const
{
	return float(get_lag()) / float(sim::ticks_per_second * speed);
}

float NetGame::get_pace() const
{
	// what is usual with a slow connection
	constexpr float usual_lag_seconds = 1.5f;
	constexpr float min_pace = 0.1f;
	return std::clamp(1.0f - (get_lag_seconds() - usual_lag_seconds) / (max_lag_seconds - usual_lag_seconds), min_pace, 1.0f);
}

sim::PlayerId NetGame::get_awaited_player() const
{
	if (!host) return 0;
	if (!are_all_loaded) return host->get_loading_player();
	return get_lag_seconds() > told_lag_seconds ? host->get_lag().player : sim::PlayerId(0);
}

void NetGame::remove(sim::PlayerId player)
{
	if (host) host->remove(player, "The host has removed you from the game");
}

void NetGame::leave()
{
	if (client) client->close("");
}

void NetGame::toggle_pause()
{
	if (client)
	{
		client->send_pause(!paused);
		return;
	}
	paused = !paused;
	host->set_paused(paused);
	host->send_chat(0, std::format("{} has {} the game", get_name(1), paused ? "paused" : "resumed"));
}

void NetGame::set_speed(int new_speed)
{
	if (!host || new_speed == speed) return;
	speed = new_speed;
	host->set_speed(uint32_t(speed));
}

void NetGame::send_commands(std::vector<sim::Command> commands)
{
	if (client && !commands.empty()) client->send_commands(std::move(commands));
}
} // namespace app
