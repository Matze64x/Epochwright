#include <algorithm>
#include <chrono>
#include <functional>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <variant>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "net/client.hpp"
#include "net/host.hpp"
#include "net/pacer.hpp"
#include "sim/world.hpp"

namespace
{
constexpr uint32_t rules_version = 7;
constexpr std::array<bool, net::max_player_count> three_people{true, true, true};

// a world where everybody has a few units that walk
sim::Setup make_setup()
{
	sim::Setup setup;
	setup.map_size = 40;
	setup.terrain.assign(1600, sim::Terrain::Land);
	setup.rules.types = {{.speed = sim::Fixed::from_ratio(1, 10), .turn_rate = sim::Fixed::from_int(1), .radius = sim::Fixed::from_ratio(1, 4), .hit_points = 100}};
	setup.players = {{}, {.team = 1}, {.team = 2}, {.team = 3}};
	for (uint32_t i = 0; i < 12; i++) setup.entities.push_back({.type = 0, .player = sim::PlayerId(1 + i % 3), .position = {sim::Fixed::from_int(5 + 2 * i), sim::Fixed::from_int(10)}, .facing = {sim::Fixed::from_int(1), sim::Fixed()}});
	return setup;
}

struct Session
{
	// Windows would ask whether others may connect to the tests
	net::Host host{0, rules_version, "Anna", true};
	std::vector<std::unique_ptr<net::Client>> clients;
	std::vector<net::Host::Event> events;

	Session() { host.set_lobby("settings", three_people); }

	void add_client(const std::string& name, uint32_t version = rules_version, uint64_t key = 0) { clients.push_back(std::make_unique<net::Client>("127.0.0.1:" + std::to_string(host.get_port()), version, name, key)); }
	void update()
	{
		host.update();
		for (net::Host::Event& event : host.take_events()) events.push_back(std::move(event));
		for (const std::unique_ptr<net::Client>& client : clients) client->update();
	}
	// returns whether it became true
	bool wait_for(const std::function<bool()>& condition)
	{
		const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
		while (std::chrono::steady_clock::now() < end)
		{
			update();
			if (condition()) return true;
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		return false;
	}
	bool are_in_lobby()
	{
		return wait_for([&] { return std::ranges::all_of(clients, [](const auto& client) { return client->get_state() == net::Client::State::Lobby; }); });
	}
	template<class Event>
	std::ptrdiff_t count() const { return std::ranges::count_if(events, [](const net::Host::Event& event) { return std::holds_alternative<Event>(event); }); }
};

sim::MoveCommand make_move(sim::PlayerId player, sim::EntityId entity, int64_t y)
{
	return {.player = player, .entities = {entity}, .target = {sim::Fixed::from_int(20), sim::Fixed::from_int(y)}};
}
} // namespace

TEST_CASE("messages can be read again, and damaged ones are rejected")
{
	const std::vector<net::Message> messages{
		net::Hello{.rules_version = 3, .name = "Anna", .key = 5}, net::Refusal{.reason = "full"}, net::Lobby{.settings = "skirmish:1,2", .names = {"Anna", "", "Ben"}, .player = 3}, net::Wish{.color = 1, .team = 2, .civilization = 3},
		net::Chat{.player = 2, .text = "hello"}, net::Start{.settings = "skirmish:1,2", .token = 0xfedcba9876543210}, net::Loaded{.hash = 0x123456789abcdef0}, net::Commands{.commands = {make_move(2, 1, 5), sim::StopCommand{.player = 1, .entities = {3}}}},
		net::Progress{.tick_count = 400, .hash = 77}, net::Progress{.tick_count = 400, .hash = std::nullopt}, net::Pause{.is_paused = true}, net::Speed{.speed = 4}, net::Ping{.command_count = 12}, net::Resume{.rules_version = 3, .token = 99, .tick_count = 1200}, net::Resumed{.command_count = 7}, net::Leave()
	};
	for (const net::Message& message : messages)
	{
		const std::vector<std::byte> data = net::write_message(message);
		CHECK(net::read_message(data) == message);
		for (std::size_t size = 0; size < data.size(); size++) CHECK_THROWS_AS(net::read_message(std::span(data).first(size)), std::runtime_error);
		std::vector<std::byte> longer = data;
		longer.push_back(std::byte(0));
		CHECK_THROWS_AS(net::read_message(longer), std::runtime_error);
		// anything may arrive, but nothing else may happen
		for (std::size_t i = 0; i < data.size(); i++)
		{
			std::vector<std::byte> damaged = data;
			damaged[i] ^= std::byte(0xff);
			try
			{
				net::read_message(damaged);
			}
			catch (const std::runtime_error&) {}
		}
	}
	CHECK_THROWS_AS(net::read_message(std::vector<std::byte>{std::byte(200)}), std::runtime_error);
}

TEST_CASE("texts from others are cleaned")
{
	CHECK(net::clean_text("a\nb\x7f\x01", 10) == "ab");
	CHECK(net::clean_text("abcdef", 3) == "abc");
	// not half a character
	CHECK(net::clean_text("ab\xc3\xa4", 3) == "ab");
}

TEST_CASE("addresses can have a port")
{
	const auto check = [](std::string_view text, std::string_view host, uint16_t port)
	{
		const std::optional<net::Address> address = net::parse_address(text);
		REQUIRE(address);
		CHECK(address->host == host);
		CHECK(address->port == port);
	};
	check(" 100.101.2.3 ", "100.101.2.3", net::default_port);
	check("anna-pc:1234", "anna-pc", 1234);
	check("fd7a::1", "fd7a::1", net::default_port);
	check("[fd7a::1]:99", "fd7a::1", 99);
	for (const std::string_view wrong : {"", "a b", "host:", "host:0", "host:70000", "host:12a", "[::1", "[::1]9", "[::1]:"}) CHECK_FALSE(net::parse_address(wrong));
	CHECK(net::is_tailscale_address("100.64.0.1"));
	CHECK(net::is_tailscale_address("100.127.3.4"));
	CHECK_FALSE(net::is_tailscale_address("100.63.0.1"));
	CHECK_FALSE(net::is_tailscale_address("192.168.1.2"));
}

TEST_CASE("people join, wish and chat before the game")
{
	Session session;
	session.add_client("Ben");
	REQUIRE(session.are_in_lobby());
	session.add_client("");
	REQUIRE(session.are_in_lobby());
	REQUIRE(session.wait_for([&] { return session.clients[0]->get_lobby().names[2] == "Player 3"; }));
	CHECK(session.clients[0]->get_lobby().player == 2);
	CHECK(session.clients[0]->get_lobby().settings == "settings");
	CHECK(session.clients[1]->get_lobby().player == 3);
	CHECK(session.clients[1]->get_lobby().names[0] == "Anna");
	CHECK(session.clients[1]->get_lobby().names[1] == "Ben");
	CHECK(session.count<net::Host::Joined>() == 2);

	session.clients[0]->send_wish({.color = 4, .team = 1, .civilization = 9});
	session.clients[1]->send_chat("hi");
	REQUIRE(session.wait_for([&] { return session.count<net::Host::Wished>() == 1 && session.count<net::Chat>() == 1; }));
	std::vector<net::Chat> chats;
	REQUIRE(session.wait_for([&]
	{
		for (net::Chat& chat : session.clients[0]->take_chats()) chats.push_back(std::move(chat));
		return !chats.empty();
	}));
	CHECK(chats[0] == net::Chat{.player = 3, .text = "hi"});

	SECTION("there is no room for more")
	{
		session.add_client("Carl");
		REQUIRE(session.wait_for([&] { return session.clients[2]->get_state() == net::Client::State::Closed; }));
		CHECK(session.clients[2]->get_error() == "There is no room for another player");
	}
	SECTION("the host gives a place to the computer")
	{
		session.host.set_lobby("other", {true, false, true});
		REQUIRE(session.wait_for([&] { return session.clients[0]->get_state() == net::Client::State::Closed; }));
		REQUIRE(session.wait_for([&] { return session.clients[1]->get_lobby().settings == "other"; }));
		CHECK(session.clients[1]->get_lobby().names[1].empty());
		CHECK(session.count<net::Host::Left>() == 1);
	}
	SECTION("somebody leaves")
	{
		session.clients.erase(session.clients.begin());
		REQUIRE(session.wait_for([&] { return session.count<net::Host::Left>() == 1; }));
		CHECK_FALSE(session.host.is_person(2));
		CHECK(session.host.is_person(3));
		// the place is free again
		session.add_client("Dora");
		REQUIRE(session.are_in_lobby());
		CHECK(session.clients[1]->get_lobby().player == 2);
	}
}

TEST_CASE("another version can't join, and neither can anybody once the game has started")
{
	Session session;
	session.add_client("Ben", rules_version + 1);
	REQUIRE(session.wait_for([&] { return session.clients[0]->get_state() == net::Client::State::Closed; }));
	CHECK(session.clients[0]->get_error().contains("another version"));
	session.host.start();
	session.add_client("Carl");
	REQUIRE(session.wait_for([&] { return session.clients[1]->get_state() == net::Client::State::Closed; }));
	CHECK(session.clients[1]->get_error().contains("already started"));
}

TEST_CASE("nobody answers where no game is")
{
	uint16_t port = 0;
	{
		const net::Listener listener(0, true);
		port = listener.get_port();
	}
	net::Client client("127.0.0.1:" + std::to_string(port), rules_version, "Ben");
	const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(15);
	while (client.get_state() == net::Client::State::Connecting && std::chrono::steady_clock::now() < end)
	{
		client.update();
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	CHECK(client.get_state() == net::Client::State::Closed);
	CHECK(client.get_error().contains("Nobody answers"));
}

TEST_CASE("everybody plays the same game")
{
	Session session;
	session.add_client("Ben");
	REQUIRE(session.are_in_lobby());
	session.add_client("Carl");
	REQUIRE(session.are_in_lobby());
	session.host.start();
	const sim::Setup setup = make_setup();
	sim::World host_world(setup);
	std::array<sim::World, 2> worlds{sim::World(setup), sim::World(setup)};
	for (std::size_t i = 0; i < 2; i++)
	{
		REQUIRE(session.wait_for([&] { return session.clients[i]->take_start() == "settings"; }));
		CHECK_FALSE(session.host.are_all_loaded(host_world.get_hash()));
		session.clients[i]->send_loaded(worlds[i].get_hash());
	}
	REQUIRE(session.wait_for([&] { return session.host.are_all_loaded(host_world.get_hash()); }));

	constexpr uint64_t tick_count = 200;
	const auto run_client = [&](std::size_t i, bool is_wrong)
	{
		while (const std::optional<std::vector<sim::Command>> tick = session.clients[i]->take_tick())
		{
			worlds[i].tick(*tick);
			const uint64_t count = worlds[i].get_tick_count();
			if (count % 20 == 0) session.clients[i]->send_progress(count, worlds[i].get_hash() + (is_wrong ? 1 : 0));
		}
	};
	const auto play = [&](uint64_t end, bool is_second_wrong)
	{
		while (host_world.get_tick_count() < end)
		{
			const uint64_t tick = host_world.get_tick_count();
			// in between, others try what they mustn't
			if (tick == 10) session.clients[0]->send_commands({make_move(2, 1, 30), make_move(3, 2, 35), sim::CheatCommand{.player = 2, .cheat = sim::Cheat::Resources, .target = 2, .value = 100}});
			if (tick == 20) session.clients[1]->send_commands({make_move(3, 2, 25)});
			std::vector<sim::Command> commands = session.host.take_commands();
			if (tick == 5) commands.push_back(make_move(1, 0, 20));
			session.host.send_tick(commands);
			host_world.tick(commands);
			if (host_world.get_tick_count() % 20 == 0) session.host.add_hash(host_world.get_tick_count(), host_world.get_hash());
			session.update();
			for (std::size_t i = 0; i < 2; i++) run_client(i, is_second_wrong && i == 1);
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
	};
	SECTION("the worlds stay the same")
	{
		play(tick_count, false);
		REQUIRE(session.wait_for([&]
		{
			for (std::size_t i = 0; i < 2; i++) run_client(i, false);
			return worlds[0].get_tick_count() == tick_count && worlds[1].get_tick_count() == tick_count && session.host.get_lag().ticks == 0;
		}));
		CHECK(worlds[0].get_hash() == host_world.get_hash());
		CHECK(worlds[1].get_hash() == host_world.get_hash());
		CHECK(session.count<net::Host::Differed>() == 0);
		CHECK(session.count<net::Host::Left>() == 0);
		// everybody has only moved their own
		CHECK(host_world.get_entities()[0].position.y > sim::Fixed::from_int(12));
		CHECK(host_world.get_entities()[1].position.y > sim::Fixed::from_int(12));
		CHECK(host_world.get_entities()[2].destination.y < sim::Fixed::from_int(30));
		CHECK(host_world.get_players()[2].resources == sim::Resources{});
	}
	SECTION("whose world is another one is out")
	{
		play(60, true);
		REQUIRE(session.wait_for([&] { return session.clients[1]->get_state() == net::Client::State::Closed; }));
		CHECK(session.count<net::Host::Differed>() == 1);
		CHECK(session.host.is_person(2));
		CHECK_FALSE(session.host.is_person(3));
	}
	SECTION("pauses and speeds reach everybody")
	{
		session.clients[0]->send_pause(true);
		REQUIRE(session.wait_for([&] { return session.count<net::Host::PauseWished>() == 1; }));
		session.host.set_paused(true);
		session.host.set_speed(4);
		REQUIRE(session.wait_for([&] { return session.clients[1]->is_paused() && session.clients[1]->get_speed() == 4; }));
	}
}

TEST_CASE("nobody can send so much that the others lose the game")
{
	Session session;
	session.add_client("Ben");
	REQUIRE(session.are_in_lobby());
	session.add_client("Carl");
	REQUIRE(session.are_in_lobby());
	session.host.start();
	const sim::PlayerId player = session.clients[0]->get_lobby().player;
	for (int i = 0; i < 3; i++) session.clients[0]->send_commands({sim::StopCommand{.player = player, .entities = std::vector<sim::EntityId>(500000)}});
	for (int i = 0; i < 3000; i++) session.clients[0]->send_commands({make_move(player, 1, 5)});
	const sim::PlayerId other = session.clients[1]->get_lobby().player;
	session.clients[1]->send_commands({make_move(other, 2, 5)});
	// as if the game was paused
	const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(300);
	while (std::chrono::steady_clock::now() < end) session.update();
	const std::vector<sim::Command> commands = session.host.take_commands();
	CHECK(std::ranges::contains(commands, sim::Command(make_move(other, 2, 5))));
	session.host.send_tick(commands);
	REQUIRE(session.wait_for([&] { return session.clients[0]->get_waiting_tick_count() == 1 && session.clients[1]->get_waiting_tick_count() == 1; }));
	CHECK(session.count<net::Host::Left>() == 0);
}

TEST_CASE("a port can be used again although somebody doesn't notice that the last game is over")
{
	std::optional<net::Listener> listener(std::in_place, uint16_t(0), true);
	const uint16_t port = listener->get_port();
	net::Connector connector("127.0.0.1:" + std::to_string(port));
	std::optional<net::Connection> accepted;
	const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10);
	while ((!connector.is_done() || !accepted) && std::chrono::steady_clock::now() < end)
	{
		if (!accepted) accepted = listener->accept();
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	const std::optional<net::Connection> guest = connector.take();
	REQUIRE(accepted);
	REQUIRE(guest);
	accepted->close();
	listener.reset();
	CHECK_NOTHROW(net::Listener(port, true));
}

TEST_CASE("whoever loses the connection comes back and misses nothing")
{
	Session session;
	session.add_client("Ben");
	REQUIRE(session.are_in_lobby());
	session.host.start();
	net::Client& client = *session.clients[0];
	REQUIRE(session.wait_for([&] { return client.take_start().has_value(); }));
	const sim::Setup setup = make_setup();
	sim::World host_world(setup);
	sim::World world(setup);
	client.send_loaded(world.get_hash());
	REQUIRE(session.wait_for([&] { return session.host.are_all_loaded(host_world.get_hash()); }));
	std::vector<sim::Command> arrived;
	const auto play = [&](int tick_count)
	{
		for (int i = 0; i < tick_count; i++)
		{
			const std::vector<sim::Command> commands = session.host.take_commands();
			arrived.insert(arrived.end(), commands.begin(), commands.end());
			session.host.send_tick(commands);
			host_world.tick(commands);
			if (host_world.get_tick_count() % 20 == 0) session.host.add_hash(host_world.get_tick_count(), host_world.get_hash());
			session.update();
			while (const std::optional<std::vector<sim::Command>> tick = client.take_tick())
			{
				world.tick(*tick);
				if (world.get_tick_count() % 20 == 0) client.send_progress(world.get_tick_count(), world.get_hash());
			}
			// some of it is on its way whenever the connection is lost
			if (i % 5 == 0) client.send_commands({make_move(2, sim::EntityId(1 + 3 * (arrived.size() % 4)), int64_t(5 + i % 30))});
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
	};
	std::size_t sent_count = 0;
	for (int round = 0; round < 5; round++)
	{
		play(53);
		sent_count += 11;
		client.lose_connection();
		CHECK(client.get_lost_seconds());
		play(40);
		sent_count += 8;
		REQUIRE(session.wait_for([&] { return !client.get_lost_seconds(); }));
	}
	REQUIRE(session.wait_for([&]
	{
		play(1);
		sent_count++;
		return world.get_tick_count() == host_world.get_tick_count() && arrived.size() + 1 >= sent_count;
	}));
	CHECK(world.get_hash() == host_world.get_hash());
	CHECK(arrived.size() <= sent_count);
	CHECK(session.count<net::Host::Lost>() == 5);
	CHECK(session.count<net::Host::Returned>() == 5);
	CHECK(session.count<net::Host::Left>() == 0);
	CHECK(session.count<net::Host::Differed>() == 0);

	SECTION("and the host learns how far they are, although nothing else happens")
	{
		client.lose_connection();
		client.send_progress(world.get_tick_count(), std::nullopt);
		REQUIRE(session.wait_for([&] { return !client.get_lost_seconds() && session.host.get_lag().ticks == 0; }));
	}
	SECTION("but not after leaving")
	{
		client.close("");
		REQUIRE(session.wait_for([&] { return session.count<net::Host::Left>() == 1; }));
		CHECK(session.count<net::Host::Lost>() == 5);
	}
	SECTION("and not if the host has removed them")
	{
		client.lose_connection();
		session.host.remove(2, "out");
		REQUIRE(session.wait_for([&] { return client.get_state() == net::Client::State::Closed; }));
		CHECK(client.get_error() == "The computer has already taken your place");
	}
}

TEST_CASE("the host knows that somebody has left although it was just sending something")
{
	Session session;
	session.add_client("Ben");
	REQUIRE(session.are_in_lobby());
	session.host.start();
	REQUIRE(session.wait_for([&] { return session.clients[0]->take_start().has_value(); }));
	const std::unique_ptr<net::Client> client = std::move(session.clients[0]);
	session.clients.clear();
	{
		// it waits for the host
		const std::jthread leaving([&] { client->close(""); });
		for (int i = 0; i < 3; i++)
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(10));
			session.host.send_tick({});
		}
		CHECK(session.wait_for([&] { return session.count<net::Host::Left>() == 1; }));
	}
	CHECK(session.count<net::Host::Lost>() == 0);
}

TEST_CASE("nobody else gets the place of somebody who is away")
{
	Session session;
	session.add_client("Ben");
	REQUIRE(session.are_in_lobby());
	session.host.start();
	REQUIRE(session.wait_for([&] { return session.clients[0]->take_start().has_value(); }));
	net::Connector connector("127.0.0.1:" + std::to_string(session.host.get_port()));
	REQUIRE(session.wait_for([&] { return connector.is_done(); }));
	std::optional<net::Connection> stranger = connector.take();
	REQUIRE(stranger);
	stranger->send(net::write_message(net::Resume{.rules_version = rules_version, .token = 0, .tick_count = 0}));
	std::optional<std::vector<std::byte>> answer;
	REQUIRE(session.wait_for([&]
	{
		stranger->update();
		if (!answer) answer = stranger->take_message();
		return answer.has_value();
	}));
	CHECK(std::holds_alternative<net::Refusal>(net::read_message(*answer)));
	CHECK(session.host.is_person(2));
	CHECK(session.clients[0]->get_state() == net::Client::State::Game);
}

TEST_CASE("whoever starts the program again gets the old place back")
{
	constexpr uint64_t bens_key = 77;
	Session session;
	session.add_client("Ben", rules_version, bens_key);
	REQUIRE(session.are_in_lobby());
	session.host.start();
	REQUIRE(session.wait_for([&] { return session.clients[0]->take_start().has_value(); }));
	const sim::Setup setup = make_setup();
	sim::World host_world(setup);
	session.clients[0]->send_loaded(host_world.get_hash());
	REQUIRE(session.wait_for([&] { return session.host.are_all_loaded(host_world.get_hash()); }));
	const auto play = [&](int tick_count)
	{
		for (int i = 0; i < tick_count; i++)
		{
			std::vector<sim::Command> commands = session.host.take_commands();
			if (i % 50 == 0) commands.push_back(make_move(1, 0, 5 + i % 30));
			session.host.send_tick(commands);
			host_world.tick(commands);
			if (host_world.get_tick_count() % 20 == 0) session.host.add_hash(host_world.get_tick_count(), host_world.get_hash());
		}
	};
	play(1000);
	SECTION("after leaving") { session.clients[0]->close(""); }
	SECTION("although the host hasn't noticed anything yet") {}
	session.clients.erase(session.clients.begin());
	play(500);

	// not somebody else
	session.add_client("Ben", rules_version, 78);
	REQUIRE(session.wait_for([&] { return session.clients[0]->get_state() == net::Client::State::Closed; }));
	session.clients.clear();

	session.add_client("Ben", rules_version, bens_key);
	net::Client& client = *session.clients[0];
	REQUIRE(session.wait_for([&] { return client.take_start() == "settings"; }));
	CHECK(client.get_lobby().player == 2);
	sim::World world(setup);
	client.send_loaded(world.get_hash());
	// nobody waits for it
	CHECK(session.host.get_lag().ticks == 0);
	client.send_commands({make_move(2, 1, 20)});
	REQUIRE(session.wait_for([&]
	{
		play(1);
		while (const std::optional<std::vector<sim::Command>> tick = client.take_tick())
		{
			world.tick(*tick);
			if (world.get_tick_count() % 5 == 0) client.send_progress(world.get_tick_count(), world.get_tick_count() % 20 == 0 ? std::optional(world.get_hash()) : std::nullopt);
		}
		return session.count<net::Host::Returned>() == 1;
	}));
	CHECK(session.count<net::Host::Returning>() == 1);
	CHECK(session.count<net::Host::Differed>() == 0);
	CHECK(session.host.is_person(2));
	// from now on it plays again
	CHECK(session.host.take_commands().empty());
	client.send_commands({make_move(2, 1, 21)});
	std::vector<sim::Command> commands;
	REQUIRE(session.wait_for([&] { commands = session.host.take_commands(); return !commands.empty(); }));
	CHECK(commands == std::vector<sim::Command>{make_move(2, 1, 21)});
}

TEST_CASE("ticks that arrive unevenly are run evenly")
{
	constexpr float tick_length = 0.05f;
	constexpr float frame = 1.0f / 60.0f;
	struct Network
	{
		float jitter;
		// how often something is late by a third of a second, as after a lost packet
		int ticks_between_gaps;
		uint32_t speed;
		int max_gaps;
		float max_delay;
	};
	for (const Network& network : {Network{0.005f, 0, 1, 1, 0.13f}, Network{0.06f, 0, 1, 6, 0.2f}, Network{0.03f, 400, 1, 20, 0.35f}, Network{0.03f, 0, 4, 6, 0.15f}})
	{
		CAPTURE(network.jitter, network.ticks_between_gaps, network.speed);
		std::mt19937 random(3);
		constexpr int minutes = 5;
		std::vector<float> arrivals;
		float last = 0.0f;
		for (int i = 0; i < minutes * 60 * 20 * int(network.speed); i++)
		{
			const float late = network.ticks_between_gaps > 0 && i % network.ticks_between_gaps == network.ticks_between_gaps - 1 ? 0.33f : 0.0f;
			// never before the one before it
			last = std::max(last, float(i) * tick_length / float(network.speed) + network.jitter * float(random() % 1000) / 1000.0f + late);
			arrivals.push_back(last);
		}
		net::Pacer pacer(tick_length);
		float tick_seconds = 0.0f;
		std::size_t arrived = 0;
		std::size_t run = 0;
		int gap_count = 0;
		double delay = 0.0;
		int delay_count = 0;
		for (int i = 0; float(i) * frame < float(minutes) * 60.0f - 1.0f; i++)
		{
			const float time = float(i) * frame;
			while (arrived < arrivals.size() && arrivals[arrived] <= time) arrived++;
			tick_seconds += pacer.advance(frame, tick_seconds, arrived - run, network.speed);
			for (; tick_seconds >= tick_length && !pacer.is_starved(); tick_seconds -= tick_length)
			{
				if (run == arrived)
				{
					tick_seconds = tick_length;
					pacer.starve();
					gap_count++;
					break;
				}
				run++;
			}
			// the first seconds are for getting to know the network
			if (time < 10.0f) gap_count = 0;
			delay += time - double(run) * tick_length / network.speed;
			delay_count++;
		}
		CHECK(gap_count <= network.max_gaps);
		CHECK(delay / delay_count < network.max_delay);
	}
}

TEST_CASE("another edition of the game is noticed")
{
	Session session;
	session.add_client("Ben");
	REQUIRE(session.are_in_lobby());
	session.host.start();
	REQUIRE(session.wait_for([&] { return session.clients[0]->take_start().has_value(); }));
	session.clients[0]->send_loaded(1);
	// goes on without that one
	REQUIRE(session.wait_for([&] { return session.host.are_all_loaded(2); }));
	REQUIRE(session.wait_for([&] { return session.clients[0]->get_state() == net::Client::State::Closed; }));
	CHECK(session.clients[0]->get_error().contains("other data"));
}

TEST_CASE("whatever somebody sends doesn't disturb the others")
{
	Session session;
	session.add_client("Ben");
	REQUIRE(session.are_in_lobby());
	net::Connector connector("127.0.0.1:" + std::to_string(session.host.get_port()));
	REQUIRE(session.wait_for([&] { return connector.is_done(); }));
	std::optional<net::Connection> stranger = connector.take();
	REQUIRE(stranger);
	SECTION("nonsense") { stranger->send(std::vector<std::byte>(50, std::byte(0x42))); }
	SECTION("no hello") { stranger->send(net::write_message(net::Commands{.commands = {make_move(1, 0, 3)}})); }
	SECTION("a message for clients")
	{
		stranger->send(net::write_message(net::Hello{.rules_version = rules_version, .name = "x"}));
		stranger->send(net::write_message(net::Start{.settings = "mine"}));
	}
	REQUIRE(session.wait_for([&]
	{
		stranger->update();
		return !stranger->is_open();
	}));
	CHECK(session.clients[0]->get_state() == net::Client::State::Lobby);
	CHECK_FALSE(session.host.is_person(3));
}
