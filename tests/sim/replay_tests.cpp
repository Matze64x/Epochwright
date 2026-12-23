#include <random>
#include <stdexcept>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "sim/replay.hpp"
#include "sim/test_map.hpp"

using sim::Command;
using sim::EntityId;

namespace
{
constexpr uint32_t map_size = 48;

sim::Setup make_battlefield()
{
	std::mt19937 random(7);
	sim::Setup setup = make_empty_setup(map_size);
	for (uint32_t i = 0; i < map_size * map_size; i++)
	{
		if (i % map_size > 38) setup.terrain[i] = sim::Terrain::Water;
	}
	for (int i = 0; i < 300; i++) add_entity(setup, obstacle, at(random() % 38, random() % map_size), 0);
	for (int i = 0; i < 60; i++) add_entity(setup, walker, at(random() % 38, random() % map_size), sim::PlayerId(1 + i % 2));
	for (int i = 0; i < 8; i++) add_entity(setup, ship, at(40 + random() % 8, random() % map_size), sim::PlayerId(1 + i % 2));
	for (int i = 0; i < 4; i++) add_entity(setup, plane, at(random() % map_size, random() % map_size), sim::PlayerId(1 + i % 2));
	return setup;
}

sim::Replay play(const sim::Setup& setup)
{
	std::mt19937 random(3);
	sim::Recorder recorder(setup, "a map");
	for (int tick = 0; tick < 1000; tick++)
	{
		std::vector<Command> commands;
		if (tick % 50 == 10)
		{
			for (sim::PlayerId player = 1; player <= 2; player++)
			{
				std::vector<EntityId> entities;
				for (EntityId id = 0; id < setup.entities.size(); id++)
				{
					if (random() % 3 == 0) entities.push_back(id);
				}
				if (random() % 8 == 0) commands.push_back(sim::StopCommand{.player = player, .entities = std::move(entities)});
				else commands.push_back(sim::MoveCommand{.player = player, .entities = std::move(entities), .target = at(random() % map_size, random() % map_size)});
			}
		}
		recorder.tick(std::move(commands));
	}
	return recorder.get_replay();
}
} // namespace

TEST_CASE("a replay leads to the same game")
{
	const sim::Setup setup = make_battlefield();
	const sim::Replay replay = play(setup);
	CHECK(replay.ticks.size() == 20);
	REQUIRE(replay.checkpoints.size() == 6);
	CHECK(!sim::find_difference(setup, replay));

	// The same on every machine and with every compiler. This has to be updated whenever the rules of the simulation change.
	CHECK(replay.checkpoints[0].hash == 0xf6bcda132945d7ca);
	CHECK(replay.checkpoints[5].hash == 0x3efa3bd61f873e4b);
}

TEST_CASE("a replay notices a different game")
{
	const sim::Setup setup = make_battlefield();
	sim::Replay replay = play(setup);
	sim::Setup other_setup = setup;
	other_setup.rules.types[walker].speed = sim::Fixed::from_ratio(1, 9);
	CHECK(sim::find_difference(other_setup, replay) == replay.checkpoints[0]);
	std::get<sim::MoveCommand>(replay.ticks[10].commands.at(0)).target = at(1, 1);
	const std::optional<sim::Replay::Checkpoint> difference = sim::find_difference(setup, replay);
	REQUIRE(difference);
	// the command is from tick 510
	CHECK(difference->tick_count == 600);
}

TEST_CASE("a replay can be written and read")
{
	const sim::Replay replay = play(make_battlefield());
	const std::vector<std::byte> data = sim::write_replay(replay);
	CHECK(sim::read_replay(data) == replay);
}

TEST_CASE("a damaged replay is read or rejected, but nothing else happens")
{
	sim::Replay replay{.map_name = "map", .ticks = {}, .checkpoints = {{.tick_count = 0, .hash = 1}, {.tick_count = 300, .hash = UINT64_MAX}}};
	replay.ticks.push_back({.index = 3, .commands = {sim::MoveCommand{.player = 1, .entities = {1, 2, 300}, .target = at(-5, 7)}, sim::StopCommand{.player = 2, .entities = {5}}}});
	replay.ticks.push_back({.index = 200, .commands = {
		sim::InteractCommand{.player = 1, .entities = {7}, .target = 8}, sim::BuildCommand{.player = 1, .entities = {7, 9}, .tech = 3, .position = at(4, 4)},
		sim::TrainCommand{.player = 3, .building = 70000, .tech = 5}, sim::CancelCommand{.player = 3, .building = 2}, sim::RallyCommand{.player = 3, .building = 2, .target = at(1, 2)}, sim::UnloadCommand{.player = 1, .entities = {4}, .target = at(3, 1)},
		sim::ImproveCommand{.player = 1, .type = 4, .stat = 9}, sim::DestroyCommand{.player = 2, .entities = {3, 300}}, sim::LockCommand{.player = 1, .entities = {8}, .is_locked = true}, sim::StanceCommand{.player = 2, .entities = {3}, .stance = sim::Stance::Hold}, sim::ExchangeCommand{.player = 1, .market = 9, .resource = 2, .is_sale = false}, sim::AbilityCommand{.player = 2, .entities = {4, 5}, .target = at(3, 8)}, sim::PowerCommand{.player = 1, .entities = {4}, .power = 3, .target = at(5, 8)}, sim::CheatCommand{.player = 1, .cheat = sim::Cheat::Create, .target = 2, .value = 6, .position = at(2, 9)}
	}});
	const std::vector<std::byte> valid = sim::write_replay(replay);
	REQUIRE(sim::read_replay(valid) == replay);
	for (std::size_t size = 0; size < valid.size(); size++) CHECK_THROWS_AS(sim::read_replay(std::span(valid).first(size)), std::runtime_error);
	std::mt19937 random(1);
	const auto read_damaged = [&]
	{
		std::vector<std::byte> damaged = valid;
		damaged[random() % damaged.size()] = std::byte(random() & 0xff);
		try
		{
			sim::read_replay(damaged);
		}
		catch (const std::runtime_error&)
		{
		}
	};
	for (int i = 0; i < 5000; i++) CHECK_NOTHROW(read_damaged());
}
