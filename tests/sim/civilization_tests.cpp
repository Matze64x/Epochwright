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
using sim::Fixed;
using sim::Stat;
using sim::Work;
using sim::World;

namespace
{
constexpr uint32_t soldier = 4;
constexpr uint32_t barracks = 5;
constexpr uint32_t farm = 6;
constexpr uint32_t worker = 7;
constexpr uint32_t priest = 8;

constexpr uint32_t train_soldier = 0;
constexpr uint32_t build_barracks = 1;

// players 1 and 2, the first with this civilization
sim::Setup make_game(const sim::Civilization& civilization)
{
	sim::Setup setup = make_empty_setup(30);
	sim::EntityType soldier_type = walker_type;
	soldier_type.hit_points = 100;
	soldier_type.damage = 11;
	soldier_type.attack_range = Fixed::from_int(4);
	soldier_type.ticks_between_attacks = 20;
	soldier_type.population = 1;
	soldier_type.improvement = 0;
	const sim::EntityType barracks_type{.size = 2, .is_obstacle = true, .hit_points = 200, .is_building = true};
	sim::EntityType farm_type = barracks_type;
	farm_type.is_obstacle = false;
	farm_type.resource = sim::Resource::Food;
	sim::EntityType worker_type = walker_type;
	worker_type.is_worker = true;
	worker_type.hit_points = 20;
	sim::EntityType priest_type = walker_type;
	priest_type.converts = true;
	priest_type.hit_points = 20;
	priest_type.attack_range = Fixed::from_int(5);
	for (const sim::EntityType& type : {soldier_type, barracks_type, farm_type, worker_type, priest_type}) setup.rules.types.push_back(type);
	for (auto& row : setup.rules.weapon_percentages) row.fill(100);
	setup.rules.techs = {
		{.type = soldier, .costs = {50, 0, 0, 25, 0}, .ticks = 100, .first_epoch = 0, .last_epoch = 9, .producers = {barracks}},
		{.type = barracks, .costs = {0, 100, 0, 0, 0}, .ticks = 200, .first_epoch = 0, .last_epoch = 9, .producers = {worker}}
	};
	sim::Improvement improvement;
	improvement.gains.fill(10);
	improvement.costs.fill(100);
	setup.rules.improvements = {improvement};
	setup.rules.max_population = 10;
	const sim::Resources resources{1000, 1000, 1000, 1000, 1000};
	setup.players = {{}, {.team = 1, .resources = resources, .civilization = civilization}, {.team = 2, .resources = resources}};
	return setup;
}

void run(World& world, const std::vector<Command>& commands, int ticks)
{
	world.tick(commands);
	for (int i = 1; i < ticks; i++) world.tick({});
}
} // namespace

TEST_CASE("a civilization's units are better")
{
	sim::Bonus bonus;
	bonus.gains[std::size_t(Stat::Damage)] = 25;
	bonus.gains[std::size_t(Stat::HitPoints)] = 20;
	bonus.gains[std::size_t(Stat::Armor)] = 20;
	bonus.attack_rate = 25;
	sim::Setup setup = make_game({.types = {{soldier, bonus}}});
	const EntityId own = add_entity(setup, soldier, at(5, 5), 1);
	const EntityId other = add_entity(setup, soldier, at(25, 25), 2);
	World world(setup);
	const sim::EntityType& type = world.get_type(world.get_entities()[own]);
	// rounded, so that small numbers get something as well
	CHECK(type.damage == 14);
	CHECK(type.hit_points == 120);
	CHECK(type.armor[0] == 2);
	CHECK(type.armor[1] == 0);
	CHECK(type.ticks_between_attacks == 16);
	CHECK(world.get_entities()[own].hit_points == 120);
	CHECK(world.get_type(world.get_entities()[other]).damage == 11);
	CHECK(world.get_type(world.get_entities()[other]).hit_points == 100);

	// improvements come on top
	world.tick(std::vector<Command>{sim::ImproveCommand{.player = 1, .type = soldier, .stat = uint32_t(Stat::HitPoints)}});
	CHECK(world.get_type(world.get_entities()[own]).hit_points == 132);
	CHECK(world.get_entities()[own].hit_points == 132);
	CHECK(world.get_type(world.get_entities()[own]).damage == 14);
}

TEST_CASE("a civilization pays less and gets it sooner")
{
	sim::Setup setup = make_game({.types = {{soldier, {.cost_reduction = 20, .time_reduction = 30}}}});
	const EntityId own = add_entity(setup, barracks, at(5, 5), 1);
	const EntityId other = add_entity(setup, barracks, at(20, 20), 2);
	World world(setup);
	run(world, {sim::TrainCommand{.player = 1, .building = own, .tech = train_soldier}, sim::TrainCommand{.player = 2, .building = other, .tech = train_soldier}}, 1);
	CHECK(world.get_players()[1].resources == sim::Resources{960, 1000, 1000, 980, 1000});
	CHECK(world.get_players()[2].resources == sim::Resources{950, 1000, 1000, 975, 1000});
	run(world, {}, 70);
	CHECK(world.get_players()[1].population == 1);
	CHECK(world.get_players()[2].population == 0);
	run(world, {}, 30);
	CHECK(world.get_players()[2].population == 1);

	// no more comes back than was paid
	run(world, {sim::TrainCommand{.player = 1, .building = own, .tech = train_soldier}}, 1);
	run(world, {sim::CancelCommand{.player = 1, .building = own}}, 1);
	CHECK(world.get_players()[1].resources == sim::Resources{960, 1000, 1000, 980, 1000});
}

TEST_CASE("a power gives a civilization something else than the others have")
{
	constexpr uint32_t power = 3;
	constexpr uint32_t train_elite = 2;
	constexpr uint32_t upgrade_soldier = 3;
	sim::Civilization civilization;
	civilization.power = power;
	sim::Setup setup = make_game(civilization);
	const uint32_t elite = uint32_t(setup.rules.types.size());
	setup.rules.types.push_back(setup.rules.types[soldier]);
	sim::Tech elite_tech = setup.rules.techs[train_soldier];
	elite_tech.type = elite;
	elite_tech.power = power;
	setup.rules.techs[train_soldier].replacing_power = power;
	setup.rules.techs.push_back(elite_tech);
	const auto is_available = [](const World& world, sim::PlayerId player, uint32_t tech) { return world.is_available(player, tech, barracks); };
	SECTION("from the start")
	{
		const World world(setup);
		CHECK(is_available(world, 1, train_elite));
		CHECK_FALSE(is_available(world, 1, train_soldier));
		CHECK_FALSE(is_available(world, 2, train_elite));
		CHECK(is_available(world, 2, train_soldier));
	}
	SECTION("only its own upgrades are done for a later start")
	{
		sim::Tech upgrade{.costs = {1, 0, 0, 0, 0}, .ticks = 1, .first_epoch = 0, .last_epoch = 9, .producers = {barracks}, .upgrades = {{.old_type = worker, .new_type = elite}}};
		upgrade.power = power;
		setup.rules.techs.push_back(upgrade);
		const World world(setup);
		CHECK(world.get_players()[1].upgraded_types.contains(worker));
		CHECK_FALSE(world.get_players()[2].upgraded_types.contains(worker));
		CHECK_FALSE(is_available(world, 2, upgrade_soldier));
	}
}

TEST_CASE("a civilization can enslave workers, or get something back for its units")
{
	sim::Civilization civilization;
	civilization.enslaves_workers = true;
	civilization.refund = 10;
	sim::Setup setup = make_game(civilization);
	setup.rules.types[barracks].accepts.fill(true);
	setup.rules.types[worker].population = 1;
	setup.entities = {{.type = barracks, .player = 1, .position = at(6, 6)}, {.type = barracks, .player = 2, .position = at(24, 24)}};
	const auto count = [](const World& world, uint32_t type, sim::PlayerId player) { return std::ranges::count_if(world.get_entities(), [&](const sim::Entity& entity) { return entity.is_alive && entity.type == type && entity.player == player; }); };
	SECTION("a worker changes sides")
	{
		setup.entities.push_back({.type = soldier, .player = 1, .position = at(15, 15)});
		setup.entities.push_back({.type = worker, .player = 2, .position = at(17, 15)});
		SECTION("if there is room") {}
		SECTION("but not beyond the limit") setup.rules.max_population = 1;
		World world(setup);
		run(world, {sim::InteractCommand{.player = 1, .entities = {2}, .target = 3}}, 200);
		CHECK(count(world, worker, 2) == 0);
		CHECK(count(world, worker, 1) == (setup.rules.max_population > 1 ? 1 : 0));
		CHECK(world.get_players()[1].population == uint32_t(count(world, worker, 1)) + 1);
	}
	SECTION("a soldier is refunded")
	{
		setup.entities.push_back({.type = soldier, .player = 2, .position = at(15, 15)});
		setup.entities.push_back({.type = soldier, .player = 1, .position = at(17, 15)});
		setup.entities.push_back({.type = soldier, .player = 2, .position = at(16, 16)});
		World world(setup);
		run(world, {sim::InteractCommand{.player = 2, .entities = {2, 4}, .target = 3}}, 400);
		REQUIRE(count(world, soldier, 1) == 0);
		CHECK(world.get_players()[1].resources == sim::Resources{1005, 1000, 1000, 1002, 1000});
		CHECK(world.get_players()[2].resources == sim::Resources{1000, 1000, 1000, 1000, 1000});
	}
}

TEST_CASE("a civilization can pay with iron instead of gold")
{
	sim::Civilization civilization;
	civilization.swaps_gold_and_iron = true;
	sim::Setup setup = make_game(civilization);
	setup.entities = {{.type = barracks, .player = 1, .position = at(6, 6)}, {.type = barracks, .player = 2, .position = at(20, 20)}};
	for (std::size_t player : {1, 2}) setup.players[player].resources = {1000, 0, 0, 10, 20};
	World world(setup);
	const sim::Resources too_much{0, 0, 0, 31, 0};
	CHECK_FALSE(world.can_afford(1, too_much));
	run(world, {sim::TrainCommand{.player = 1, .building = 0, .tech = train_soldier}, sim::TrainCommand{.player = 2, .building = 1, .tech = train_soldier}}, 1);
	CHECK(world.get_players()[1].resources == sim::Resources{950, 0, 0, 0, 5});
	CHECK(world.get_players()[2].resources == sim::Resources{1000, 0, 0, 10, 20});
}

TEST_CASE("markets exchange resources for gold")
{
	sim::Setup setup = make_game({});
	setup.rules.types[barracks].is_market = true;
	setup.entities = {{.type = barracks, .player = 1, .position = at(6, 6)}, {.type = farm, .player = 1, .position = at(12, 12)}};
	setup.players[1].resources = {150, 0, 0, 100, 0};
	World world(setup);
	const auto exchange = [&](sim::PlayerId player, EntityId market, sim::Resource resource, bool is_sale) { run(world, {sim::ExchangeCommand{.player = player, .market = market, .resource = uint32_t(resource), .is_sale = is_sale}}, 1); };
	exchange(1, 1, sim::Resource::Food, true);
	exchange(2, 0, sim::Resource::Food, true);
	exchange(1, 0, sim::Resource::Gold, true);
	exchange(1, 0, sim::Resource::Wood, true);
	exchange(1, 0, sim::Resource::Wood, false);
	CHECK(world.get_players()[1].resources == sim::Resources{150, 0, 0, 100, 0});
	exchange(1, 0, sim::Resource::Food, true);
	CHECK(world.get_players()[1].resources == sim::Resources{50, 0, 0, 100 + sim::gold_per_sale, 0});
	exchange(1, 0, sim::Resource::Iron, false);
	CHECK(world.get_players()[1].resources == sim::Resources{50, 0, 0, 100 + sim::gold_per_sale - sim::gold_per_purchase, 100});
}

TEST_CASE("an unfinished building pays back what it cost the civilization")
{
	sim::Setup setup = make_game({.types = {{barracks, {.cost_reduction = 15}}}});
	const EntityId builder = add_entity(setup, worker, at(5, 5), 1);
	World world(setup);
	run(world, {sim::BuildCommand{.player = 1, .entities = {builder}, .tech = build_barracks, .position = at(20, 20)}}, 1);
	CHECK(world.get_players()[1].resources[1] == 915);
	run(world, {sim::CancelCommand{.player = 1, .building = builder + 1}}, 1);
	CHECK(world.get_players()[1].resources[1] == 1000);
}

TEST_CASE("a civilization can have more units")
{
	World world(make_game({.population = 15}));
	CHECK(world.get_max_population(1) == 11);
	CHECK(world.get_max_population(2) == 10);
}

TEST_CASE("a civilization gathers faster")
{
	const auto count_ticks = [](const sim::Civilization& civilization)
	{
		sim::Setup setup = make_game(civilization);
		const EntityId field = add_entity(setup, farm, at(5, 5), 1);
		const EntityId farmer = add_entity(setup, worker, at(5, 5), 1);
		World world(setup);
		int ticks = 0;
		world.tick(std::vector<Command>{sim::InteractCommand{.player = 1, .entities = {farmer}, .target = field}});
		while (world.get_entities()[farmer].carried_amount < 10 && ticks < 1000)
		{
			world.tick({});
			ticks++;
		}
		return ticks;
	};
	sim::Civilization farmers;
	farmers.gathering[std::size_t(Work::Farming)] = 25;
	sim::Civilization miners;
	miners.gathering[std::size_t(Work::GoldMining)] = 25;
	const int usual = count_ticks({});
	CHECK(usual < 1000);
	CHECK(count_ticks(miners) == usual);
	// ten times 16 ticks, or 12.8
	CHECK(usual - count_ticks(farmers) == 32);
}

TEST_CASE("units of some civilizations resist conversion for longer")
{
	const auto count_ticks = [](const sim::Civilization& civilization)
	{
		sim::Setup setup = make_game(civilization);
		const EntityId target = add_entity(setup, worker, at(10, 10), 1);
		const EntityId converter = add_entity(setup, priest, at(12, 10), 2);
		World world(setup);
		int ticks = 0;
		world.tick(std::vector<Command>{sim::InteractCommand{.player = 2, .entities = {converter}, .target = target}});
		while (world.get_entities()[target].player == 1 && ticks < 1000)
		{
			world.tick({});
			ticks++;
		}
		return ticks;
	};
	const int usual = count_ticks({});
	CHECK(usual < 1000);
	CHECK(count_ticks({.conversion_resistance = 50}) == usual + 60);
}

TEST_CASE("some civilizations fight better from above")
{
	const auto get_damage = [](int height, uint32_t high_ground)
	{
		sim::Setup setup = make_game({.high_ground = high_ground});
		setup.heights.assign(setup.terrain.size(), Fixed());
		setup.heights[5 * 30 + 5] = Fixed::from_int(height);
		const EntityId attacker = add_entity(setup, soldier, at(5, 5), 1);
		const EntityId target = add_entity(setup, barracks, at(8, 5), 2);
		World world(setup);
		run(world, {sim::InteractCommand{.player = 1, .entities = {attacker}, .target = target}}, 5);
		return 200 - world.get_entities()[target].hit_points;
	};
	CHECK(get_damage(2, 0) == 11);
	CHECK(get_damage(2, 20) == 13);
	CHECK(get_damage(0, 20) == 11);
	CHECK(get_damage(-2, 20) == 11);
}

TEST_CASE("setups with impossible civilizations are rejected")
{
	CHECK_THROWS_AS(World(make_game({.types = {{99, {}}}})), std::invalid_argument);
	CHECK_THROWS_AS(World(make_game({.types = {{soldier, {.cost_reduction = 101}}}})), std::invalid_argument);
	sim::Setup setup = make_game({});
	setup.heights.resize(3);
	CHECK_THROWS_AS(World(setup), std::invalid_argument);
}

TEST_CASE("a civilization can save some resources, and gets something for wonders, conversions and epochs")
{
	sim::Civilization civilization;
	civilization.resource_reduction[std::size_t(sim::Resource::Gold)] = 20;
	civilization.has_free_research = true;
	civilization.wonder_reward = 50;
	civilization.conversion_reward[std::size_t(sim::Resource::Food)] = 60;
	sim::Setup setup = make_game(civilization);
	sim::EntityType wonder_type = setup.rules.types[barracks];
	wonder_type.is_wonder = true;
	setup.rules.types.push_back(wonder_type);
	const uint32_t wonder = uint32_t(setup.rules.types.size()) - 1;
	setup.rules.types[priest].ticks_between_attacks = 20;
	sim::Research research;
	research.population = 5;
	setup.rules.research = {research, research};
	setup.rules.techs.push_back({.costs = {100, 0, 0, 100, 0}, .ticks = 10, .first_epoch = 0, .last_epoch = 0, .producers = {barracks}});
	setup.rules.techs.push_back({.costs = {1, 0, 0, 0, 0}, .ticks = 10, .first_epoch = 1, .last_epoch = 9, .producers = {barracks}, .research = 0});
	setup.rules.techs.push_back({.costs = {1, 0, 0, 0, 0}, .ticks = 10, .first_epoch = 2, .last_epoch = 9, .producers = {barracks}, .research = 1});
	setup.rules.techs.push_back({.type = wonder, .costs = {}, .ticks = 10, .first_epoch = 0, .last_epoch = 9, .producers = {worker}});
	add_entity(setup, barracks, at(10, 10));
	add_entity(setup, worker, at(14, 14));
	add_entity(setup, priest, at(20, 5));
	add_entity(setup, soldier, at(22, 5), 2);
	add_entity(setup, barracks, at(25, 25), 2);
	World world(setup);
	CHECK(world.get_costs(1, setup.rules.techs[train_soldier]) == sim::Resources{50, 0, 0, 20, 0});
	CHECK(world.get_costs(2, setup.rules.techs[train_soldier]) == sim::Resources{50, 0, 0, 25, 0});

	const auto get_food = [&](sim::PlayerId player) { return world.get_players()[player].resources[std::size_t(sim::Resource::Food)]; };
	run(world, {sim::BuildCommand{.player = 1, .entities = {1}, .tech = 5, .position = at(14, 18)}, sim::InteractCommand{.player = 1, .entities = {2}, .target = 3}}, 600);
	// half of the next epoch, and what it converted
	CHECK(world.get_entities()[3].player == 1);
	CHECK(get_food(1) == 1000 + 50 + 60);

	run(world, {sim::TrainCommand{.player = 1, .building = 0, .tech = 2}, sim::TrainCommand{.player = 2, .building = 4, .tech = 2}}, 50);
	CHECK(world.get_players()[1].epoch == 1);
	CHECK(world.get_players()[2].epoch == 1);
	CHECK(world.get_players()[1].research == std::set<uint32_t>{0});
	CHECK(world.get_players()[2].research.empty());
}
