#include <cstdint>
#include <optional>
#include <stdexcept>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "sim/test_map.hpp"
#include "sim/world.hpp"

using sim::Command;
using sim::EntityId;
using sim::Stat;
using sim::World;

namespace
{
constexpr uint32_t clubman = 4;
constexpr uint32_t maceman = 5;
constexpr uint32_t swordsman = 6;
constexpr uint32_t barracks = 7;

constexpr uint32_t train_clubman = 0;
constexpr uint32_t train_maceman = 1;
constexpr uint32_t train_swordsman = 2;
constexpr uint32_t upgrade_to_maceman = 3;
constexpr uint32_t upgrade_to_swordsman = 4;

sim::Setup make_game(uint32_t epoch)
{
	sim::Setup setup = make_empty_setup(30);
	sim::EntityType soldier = walker_type;
	soldier.population = 1;
	soldier.damage = 5;
	soldier.improvement = 0;
	for (const uint32_t hit_points : {100, 200, 300})
	{
		soldier.hit_points = hit_points;
		setup.rules.types.push_back(soldier);
	}
	setup.rules.types.push_back({.size = 2, .is_obstacle = true, .hit_points = 500, .is_building = true});
	for (auto& row : setup.rules.weapon_percentages) row.fill(100);
	const auto train = [](uint32_t type, uint32_t first_epoch) { return sim::Tech{.type = type, .costs = {10, 0, 0, 0, 0}, .ticks = 20, .first_epoch = first_epoch, .last_epoch = 9, .producers = {barracks}}; };
	const auto upgrade = [](uint32_t type, uint32_t first_epoch) { return sim::Tech{.type = std::nullopt, .costs = {100, 0, 0, 0, 0}, .ticks = 40, .first_epoch = first_epoch, .last_epoch = 9, .producers = {barracks}, .upgrades = {{.old_type = type - 1, .new_type = type}}}; };
	setup.rules.techs = {train(clubman, 0), train(maceman, 1), train(swordsman, 2), upgrade(maceman, 1), upgrade(swordsman, 2)};
	sim::Improvement improvement;
	improvement.gains.fill(10);
	improvement.costs.fill(100);
	setup.rules.improvements = {improvement};
	setup.players = {{}, {.team = 1, .epoch = epoch, .resources = {1000, 0, 0, 0, 0}}, {.team = 2, .epoch = epoch, .resources = {1000, 0, 0, 0, 0}}};
	return setup;
}

std::vector<uint32_t> find_available(const World& world, sim::PlayerId player)
{
	std::vector<uint32_t> available;
	for (uint32_t i = 0; i < world.get_rules().techs.size(); i++)
	{
		if (world.is_available(player, world.get_rules().techs[i], barracks)) available.push_back(i);
	}
	return available;
}

void run(World& world, const std::vector<Command>& commands, int ticks)
{
	world.tick(commands);
	for (int i = 1; i < ticks; i++) world.tick({});
}

// what the tests start with, as upgrades of the first epoch count as done
sim::Setup make_advanced_game()
{
	sim::Setup setup = make_game(0);
	setup.rules.techs.push_back({.type = std::nullopt, .costs = {}, .ticks = 1, .first_epoch = 0, .last_epoch = 1, .producers = {barracks}});
	return setup;
}
constexpr uint32_t advance = 5;
} // namespace

TEST_CASE("a new epoch only offers the upgrade, which then changes everything")
{
	sim::Setup setup = make_advanced_game();
	const EntityId building = add_entity(setup, barracks, at(10, 10), 1);
	const EntityId own = add_entity(setup, clubman, at(5, 5), 1);
	const EntityId enemy = add_entity(setup, clubman, at(25, 25), 2);
	World world(setup);
	CHECK(find_available(world, 1) == std::vector<uint32_t>{train_clubman, advance});
	run(world, {sim::TrainCommand{.player = 1, .building = building, .tech = advance}}, 3);
	REQUIRE(world.get_players()[1].epoch == 1);
	CHECK(find_available(world, 1) == std::vector<uint32_t>{train_clubman, upgrade_to_maceman, advance});
	CHECK(world.get_entities()[own].type == clubman);

	// one that is trained after the upgrade was ordered is a new one already
	run(world, {sim::TrainCommand{.player = 1, .building = building, .tech = upgrade_to_maceman}, sim::TrainCommand{.player = 1, .building = building, .tech = train_clubman}}, 39);
	CHECK(world.get_entities()[own].type == clubman);
	run(world, {}, 2);
	CHECK(world.get_entities()[own].type == maceman);
	CHECK(world.get_entities()[own].hit_points == 200);
	CHECK(world.get_entities()[enemy].type == clubman);
	CHECK(find_available(world, 1) == std::vector<uint32_t>{train_maceman, advance});
	run(world, {}, 21);
	CHECK(world.get_entities().back().type == maceman);
	CHECK(world.get_players()[1].population == 2);
	CHECK(world.get_players()[1].resources[0] == 890);
}

TEST_CASE("upgrades have to be done one after the other")
{
	sim::Setup setup = make_advanced_game();
	const EntityId building = add_entity(setup, barracks, at(10, 10), 1);
	World world(setup);
	run(world, {sim::TrainCommand{.player = 1, .building = building, .tech = advance}}, 3);
	run(world, {sim::TrainCommand{.player = 1, .building = building, .tech = advance}}, 3);
	REQUIRE(world.get_players()[1].epoch == 2);
	CHECK(find_available(world, 1) == std::vector<uint32_t>{train_clubman, upgrade_to_maceman});
	run(world, {sim::TrainCommand{.player = 1, .building = building, .tech = upgrade_to_swordsman}}, 1);
	CHECK(world.get_entities()[building].queue.empty());
	run(world, {sim::TrainCommand{.player = 1, .building = building, .tech = upgrade_to_maceman}}, 42);
	CHECK(find_available(world, 1) == std::vector<uint32_t>{train_maceman, upgrade_to_swordsman});
}

TEST_CASE("units stay at their level until they are upgraded, however late")
{
	for (const uint32_t first_epoch : {0u, 3u})
	{
		sim::Setup setup = make_game(first_epoch);
		setup.rules.techs.push_back({.type = std::nullopt, .costs = {}, .ticks = 1, .first_epoch = 0, .last_epoch = 8, .producers = {barracks}});
		for (sim::Tech& tech : setup.rules.techs)
		{
			if (tech.advances_epoch()) continue;
			// all of them are out of date from epoch 3 on
			tech.last_epoch = 2;
			tech.is_kept = true;
		}
		const EntityId building = add_entity(setup, barracks, at(10, 10), 1);
		World world(setup);
		while (world.get_players()[1].epoch < 5) run(world, {sim::TrainCommand{.player = 1, .building = building, .tech = advance}}, 3);
		if (first_epoch == 3)
		{
			// nobody had them in this game
			CHECK(find_available(world, 1) == std::vector<uint32_t>{advance});
			continue;
		}
		CHECK(find_available(world, 1) == std::vector<uint32_t>{train_clubman, upgrade_to_maceman, advance});
		run(world, {sim::TrainCommand{.player = 1, .building = building, .tech = upgrade_to_maceman}}, 42);
		run(world, {sim::TrainCommand{.player = 1, .building = building, .tech = upgrade_to_swordsman}}, 42);
		CHECK(find_available(world, 1) == std::vector<uint32_t>{train_swordsman, advance});
	}
}

TEST_CASE("upgraded units stay hurt and improved")
{
	sim::Setup setup = make_advanced_game();
	const EntityId building = add_entity(setup, barracks, at(10, 10), 1);
	const EntityId own = add_entity(setup, clubman, at(5, 5), 1);
	const EntityId enemy = add_entity(setup, clubman, at(6, 5), 2);
	World world(setup);
	run(world, {sim::ImproveCommand{.player = 1, .type = clubman, .stat = uint32_t(Stat::HitPoints)}, sim::TrainCommand{.player = 1, .building = building, .tech = advance}}, 3);
	CHECK(world.get_type(world.get_entities()[own]).hit_points == 110);
	run(world, {sim::TrainCommand{.player = 1, .building = building, .tech = upgrade_to_maceman}}, 41);
	const sim::Entity& unit = world.get_entities()[own];
	REQUIRE(unit.is_alive);
	REQUIRE(unit.type == maceman);
	CHECK(world.get_type(unit).hit_points == 220);
	CHECK(unit.hit_points > 0);
	CHECK(unit.hit_points <= 220);
	CHECK(world.get_type(world.get_entities()[enemy]).hit_points == 100);
}

TEST_CASE("whoever starts later has the upgrades")
{
	sim::Setup setup = make_game(2);
	add_entity(setup, barracks, at(10, 10), 1);
	const World world(setup);
	CHECK(find_available(world, 1) == std::vector<uint32_t>{train_swordsman});
	CHECK(world.get_current_type(1, clubman) == swordsman);
}

TEST_CASE("setups with impossible upgrades are rejected")
{
	sim::Setup setup = make_game(0);
	setup.rules.techs[3].upgrades = {{.old_type = clubman, .new_type = 99}};
	CHECK_THROWS_AS(World(setup), std::invalid_argument);
	setup.rules.techs[3].upgrades = {{.old_type = swordsman, .new_type = maceman}};
	CHECK_THROWS_AS(World(setup), std::invalid_argument);
	setup.rules.techs[3].upgrades = {{.old_type = clubman, .new_type = swordsman}};
	CHECK_THROWS_AS(World(setup), std::invalid_argument);
}
