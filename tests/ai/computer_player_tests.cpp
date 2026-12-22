#include <algorithm>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "ai/computer_player.hpp"
#include "sim/world.hpp"

using sim::Fixed;
using sim::Tech;
using sim::World;

namespace
{
enum Type : uint32_t
{
	Worker,
	Soldier,
	Center,
	Barracks,
	Bush,
	Tree,
	GoldMine
};

constexpr uint32_t map_size = 60;

void add_entity(sim::Setup& setup, Type type, sim::PlayerId player, int64_t x, int64_t y)
{
	const Fixed offset = setup.rules.types[type].size == 2 ? Fixed() : Fixed::from_ratio(1, 2);
	setup.entities.push_back({.type = type, .player = player, .position = {Fixed::from_int(x) + offset, Fixed::from_int(y) + offset}, .facing = {Fixed::from_int(1), Fixed()}});
}

// two towns with everything that they need next to them
sim::Setup make_setup()
{
	sim::Setup setup{.map_size = map_size, .terrain = std::vector<sim::Terrain>(std::size_t(map_size) * map_size, sim::Terrain::Land), .rules = {}, .players = {}, .entities = {}};
	const sim::EntityType unit{.speed = Fixed::from_ratio(1, 10), .turn_rate = Fixed::from_ratio(1, 2), .radius = Fixed::from_ratio(1, 4), .hit_points = 50, .damage = 2, .attack_range = Fixed::from_ratio(1, 2), .ticks_between_attacks = 20, .sight_range = Fixed::from_int(8), .population = 1};
	sim::EntityType worker = unit;
	worker.is_worker = true;
	sim::EntityType soldier = unit;
	soldier.damage = 15;
	const sim::EntityType building{.size = 2, .is_obstacle = true, .hit_points = 300, .is_building = true};
	sim::EntityType center = building;
	center.accepts.fill(true);
	const auto make_resource = [](sim::Resource resource) { return sim::EntityType{.size = 1, .is_obstacle = true, .resource = resource, .resource_amount = 5000}; };
	setup.rules.types = {worker, soldier, center, building, make_resource(sim::Resource::Food), make_resource(sim::Resource::Wood), make_resource(sim::Resource::Gold)};
	setup.rules.family_percentages = {{100}};
	setup.rules.techs = {
		Tech{.type = Worker, .costs = {50, 0, 0, 0, 0}, .ticks = 200, .first_epoch = 0, .last_epoch = 9, .producers = {Center}},
		Tech{.type = Barracks, .costs = {0, 100, 0, 0, 0}, .ticks = 200, .first_epoch = 0, .last_epoch = 9, .producers = {Worker}},
		Tech{.type = Soldier, .costs = {30, 0, 0, 30, 0}, .ticks = 200, .first_epoch = 0, .last_epoch = 9, .producers = {Barracks}},
		Tech{.type = std::nullopt, .costs = {300, 0, 0, 0, 0}, .ticks = 200, .first_epoch = 0, .last_epoch = 0, .producers = {Center}}
	};
	setup.players = {{}, {.team = 1, .epoch = 0, .resources = {200, 200, 0, 100, 0}}, {.team = 2, .epoch = 0, .resources = {200, 200, 0, 100, 0}}};
	for (const sim::PlayerId player : {sim::PlayerId(1), sim::PlayerId(2)})
	{
		const int64_t town = player == 1 ? 14 : 46;
		add_entity(setup, Center, player, town, town);
		for (int64_t i = 0; i < 4; i++) add_entity(setup, Worker, player, town - 2 + i, town - 3);
		add_entity(setup, Bush, 0, town + 5, town);
		add_entity(setup, Tree, 0, town - 6, town);
		add_entity(setup, GoldMine, 0, town, town + 6);
	}
	return setup;
}

World play(std::vector<ai::ComputerPlayer> computers, uint32_t minutes)
{
	World world(make_setup());
	for (uint32_t i = 0; i < minutes * 60 * uint32_t(sim::ticks_per_second) && !world.get_winner(); i++)
	{
		std::vector<sim::Command> commands;
		for (ai::ComputerPlayer& computer : computers) std::ranges::copy(computer.play(world), std::back_inserter(commands));
		world.tick(commands);
	}
	return world;
}

int count(const World& world, sim::PlayerId player, Type type)
{
	return int(std::ranges::count_if(world.get_entities(), [&](const sim::Entity& entity) { return entity.is_alive && entity.player == player && entity.type == type; }));
}
} // namespace

TEST_CASE("the computer builds up a town with an army and gets to the next epoch")
{
	const World world = play({ai::ComputerPlayer(1, ai::Difficulty::Normal, 1)}, 6);
	CHECK(count(world, 1, Worker) >= 12);
	CHECK(count(world, 1, Soldier) >= 3);
	CHECK(count(world, 1, Barracks) >= 1);
	CHECK(world.get_players()[1].epoch == 1);
}

TEST_CASE("every difficulty defeats somebody who does nothing")
{
	for (const ai::Difficulty difficulty : {ai::Difficulty::Easy, ai::Difficulty::Normal, ai::Difficulty::Hard})
	{
		CAPTURE(int(difficulty));
		CHECK(play({ai::ComputerPlayer(1, difficulty, 5)}, 40).get_winner() == 1);
	}
}

TEST_CASE("the computer plays the same way for the same seed")
{
	const auto play_both = [](uint32_t seed) { return play({ai::ComputerPlayer(1, ai::Difficulty::Hard, seed), ai::ComputerPlayer(2, ai::Difficulty::Normal, seed + 1)}, 5).get_hash(); };
	CHECK(play_both(3) == play_both(3));
	CHECK(play_both(3) != play_both(4));
}
