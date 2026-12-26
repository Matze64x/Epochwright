#include <algorithm>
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
		if (world.is_available(player, i, barracks)) available.push_back(i);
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
			tech.kept_until = 5;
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
		// nothing comes after it
		run(world, {sim::TrainCommand{.player = 1, .building = building, .tech = advance}}, 3);
		REQUIRE(world.get_players()[1].epoch == 6);
		CHECK(find_available(world, 1) == std::vector<uint32_t>{advance});
	}
}

TEST_CASE("buildings catch up if a later upgrade is done first")
{
	sim::Setup setup = make_advanced_game();
	sim::EntityType tower{.size = 1, .is_obstacle = true, .hit_points = 100, .is_building = true};
	const uint32_t first = uint32_t(setup.rules.types.size());
	for (uint32_t i = 0; i < 5; i++)
	{
		tower.hit_points += 100;
		setup.rules.types.push_back(tower);
	}
	const uint32_t first_tech = uint32_t(setup.rules.techs.size());
	const auto add_tech = [&](std::optional<uint32_t> type, const std::vector<sim::Upgrade>& upgrades) { setup.rules.techs.push_back({.type = type, .costs = {}, .ticks = 1, .first_epoch = upgrades.empty() ? 0u : 1u, .last_epoch = 9, .producers = {barracks}, .upgrades = upgrades}); };
	// three towers, and walls that only exist from the second upgrade on
	for (uint32_t i = 0; i < 5; i++) add_tech(first + i, {});
	add_tech(std::nullopt, {{.old_type = first, .new_type = first + 1}});
	add_tech(std::nullopt, {{.old_type = first + 3, .new_type = first + 4}, {.old_type = first + 1, .new_type = first + 2}});
	const EntityId building = add_entity(setup, barracks, at(10, 10), 1);
	const EntityId old_tower = add_entity(setup, first, at(5, 5), 1);
	const EntityId wall = add_entity(setup, first + 3, at(7, 5), 1);
	World world(setup);
	run(world, {sim::TrainCommand{.player = 1, .building = building, .tech = advance}}, 3);
	run(world, {sim::TrainCommand{.player = 1, .building = building, .tech = first_tech + 6}}, 3);
	CHECK(world.get_entities()[old_tower].type == first + 2);
	CHECK(world.get_entities()[old_tower].hit_points == 400);
	CHECK(world.get_entities()[wall].type == first + 4);
	const std::vector<uint32_t> available = find_available(world, 1);
	CHECK_FALSE(std::ranges::find(available, first_tech + 5) != available.end());
	CHECK(std::ranges::find(available, first_tech + 2) != available.end());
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

TEST_CASE("automatic upgrades come with the epoch, for nothing")
{
	sim::Setup setup = make_advanced_game();
	setup.rules.techs[upgrade_to_maceman].is_automatic = true;
	const EntityId building = add_entity(setup, barracks, at(10, 10), 1);
	const EntityId own = add_entity(setup, clubman, at(5, 5), 1);
	const EntityId enemy = add_entity(setup, clubman, at(25, 25), 2);
	World world(setup);
	CHECK(!world.is_available(1, upgrade_to_maceman, barracks));
	run(world, {sim::TrainCommand{.player = 1, .building = building, .tech = advance}}, 3);
	REQUIRE(world.get_players()[1].epoch == 1);
	CHECK(world.get_entities()[own].type == maceman);
	CHECK(world.get_entities()[own].hit_points == 200);
	CHECK(world.get_entities()[enemy].type == clubman);
	CHECK(world.get_players()[1].resources[0] == 1000);
	CHECK(find_available(world, 1) == std::vector<uint32_t>{train_maceman, advance});
}

TEST_CASE("research can make something cheaper and faster to train")
{
	sim::Setup setup = make_game(0);
	setup.rules.research.push_back({.types = {{clubman, {.cost_reduction = 20, .time_reduction = 50}}}});
	setup.rules.techs.push_back({.type = std::nullopt, .costs = {}, .ticks = 1, .first_epoch = 0, .last_epoch = 9, .producers = {barracks}, .research = 0});
	const uint32_t research = uint32_t(setup.rules.techs.size() - 1);
	// whoever starts in this epoch would know it already
	setup.rules.techs[research].first_epoch = 1;
	setup.players[1].allowed_techs.insert(research);
	const EntityId building = add_entity(setup, barracks, at(10, 10), 1);
	add_entity(setup, clubman, at(25, 25), 2);
	World world(setup);
	const sim::Tech& training = world.get_rules().techs[train_clubman];
	CHECK(world.get_costs(1, training)[0] == 10);
	run(world, {sim::TrainCommand{.player = 1, .building = building, .tech = research}}, 3);
	CHECK(world.get_costs(1, training)[0] == 8);
	CHECK(world.get_ticks(1, training) == 10);
	CHECK(world.get_costs(2, training)[0] == 10);
	CHECK(world.get_ticks(2, training) == 20);
}

TEST_CASE("faster training only counts from when it is known")
{
	sim::Setup setup = make_game(0);
	setup.rules.research.push_back({.types = {{clubman, {.time_reduction = 50}}}});
	setup.rules.techs.push_back({.type = std::nullopt, .costs = {}, .ticks = 1, .first_epoch = 1, .last_epoch = 9, .producers = {barracks}, .research = 0});
	const uint32_t research = uint32_t(setup.rules.techs.size() - 1);
	setup.rules.techs[train_clubman].ticks = 200;
	setup.players[1].allowed_techs.insert(research);
	const EntityId training = add_entity(setup, barracks, at(10, 10), 1);
	const EntityId researching = add_entity(setup, barracks, at(20, 10), 1);
	World world(setup);
	const auto get_part = [&] { return 100 * world.get_entities()[training].queue_ticks / world.get_entities()[training].total_queue_ticks; };
	run(world, {sim::TrainCommand{.player = 1, .building = training, .tech = train_clubman}}, 100);
	const uint32_t before = get_part();
	CHECK(before >= 49);
	CHECK(before <= 50);
	run(world, {sim::TrainCommand{.player = 1, .building = researching, .tech = research}}, 3);
	REQUIRE(world.get_entities()[training].total_queue_ticks == 100);
	CHECK(get_part() >= before);
	CHECK(get_part() <= before + 4);
	// the other half takes half as long
	run(world, {}, 40);
	CHECK(world.get_entities()[training].queue.size() == 1);
	run(world, {}, 15);
	CHECK(world.get_entities()[training].queue.empty());
}

TEST_CASE("players can have to do the research of the epoch that they start in")
{
	for (const bool has_to : {false, true})
	{
		sim::Setup setup = make_game(1);
		setup.rules.has_research_of_first_epoch = has_to;
		for (const uint32_t epoch : {0u, 1u})
		{
			setup.rules.research.emplace_back();
			setup.rules.techs.push_back({.type = std::nullopt, .costs = {}, .ticks = 1, .first_epoch = epoch, .last_epoch = 9, .producers = {barracks}, .research = epoch});
		}
		const World world(setup);
		CHECK(world.get_players()[1].research == (has_to ? std::set<uint32_t>{0} : std::set<uint32_t>{0, 1}));
	}
}
