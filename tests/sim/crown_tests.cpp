#include <array>
#include <cstdint>
#include <set>
#include <stdexcept>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "sim/test_map.hpp"
#include "sim/world.hpp"

using sim::Command;
using sim::TrainCommand;
using sim::World;

namespace
{
constexpr uint32_t school = 4;
constexpr uint32_t gift = 4;

// two players with a school each; two things to research in the first epoch, and one in each of the next ones
sim::Setup make_setup()
{
	sim::Setup setup = make_empty_setup(30);
	setup.rules.types.push_back({.size = 2, .is_obstacle = true, .hit_points = 100, .is_building = true});
	setup.rules.has_research_of_first_epoch = true;
	setup.rules.max_population = 10;
	setup.rules.research.resize(gift + 1);
	setup.rules.research[gift].population = 5;
	setup.rules.research[gift].types[school].hit_points = 50;
	constexpr std::array<uint32_t, gift> epochs{0, 0, 1, 2};
	for (uint32_t i = 0; i < gift; i++) setup.rules.techs.push_back({.ticks = 5, .first_epoch = epochs[i], .last_epoch = 9, .producers = {school}, .research = i});
	setup.rules.techs.push_back({.ticks = 5, .first_epoch = 0, .last_epoch = 0, .producers = {school}});
	setup.rules.crowns = {{.research_by_epoch = {{0, {0, 1}}, {1, {2}}, {2, {3}}}, .gift = gift}};
	setup.players = {{}, {.team = 1}, {.team = 2}};
	add_entity(setup, school, at(8, 8));
	add_entity(setup, school, at(20, 20), 2);
	return setup;
}

void train(World& world, sim::PlayerId player, uint32_t tech)
{
	world.tick(std::vector<Command>{TrainCommand{.player = player, .building = player - 1u, .tech = tech}});
	for (int i = 0; i < 40; i++) world.tick({});
}
} // namespace

TEST_CASE("a crown goes to the first one who does all research of an epoch")
{
	const sim::Setup setup = make_setup();
	World world(setup);
	CHECK(world.get_crowns()[0].holder == 0);
	train(world, 1, 0);
	CHECK(world.get_crowns()[0].holder == 0);
	train(world, 1, 1);
	CHECK(world.get_crowns()[0].holder == 1);
	CHECK(world.get_max_population(1) == 15);
	CHECK(world.get_entities()[0].hit_points == 150);

	// it is too late for that epoch, but not for the next one
	train(world, 2, 0);
	train(world, 2, 1);
	CHECK(world.get_crowns()[0].holder == 1);
	train(world, 2, 4);
	train(world, 2, 2);
	CHECK(world.get_crowns()[0].holder == 2);
	CHECK(world.get_max_population(1) == 10);
	CHECK(world.get_max_population(2) == 15);
	CHECK(world.get_entities()[0].hit_points == 100);
	CHECK(world.get_entities()[1].hit_points == 150);
}

TEST_CASE("nobody starts with a crown")
{
	sim::Setup setup = make_setup();
	setup.players[1].epoch = 1;
	setup.players[2].epoch = 1;
	World world(setup);
	for (int i = 0; i < 50; i++) world.tick({});
	CHECK(world.get_crowns()[0].holder == 0);
	CHECK(world.get_crowns()[0].level == 1);
	train(world, 2, 2);
	CHECK(world.get_crowns()[0].holder == 2);

	setup.rules.crowns[0].gift = 9;
	CHECK_THROWS_AS(World(setup), std::invalid_argument);
}
