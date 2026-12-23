#include <algorithm>
#include <optional>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "sim/test_map.hpp"
#include "sim/world.hpp"

using sim::Command;
using sim::EntityId;
using sim::Fixed;
using sim::Order;
using sim::Resource;
using sim::Vec2;
using sim::World;

namespace
{
constexpr uint32_t soldier = 4;
constexpr uint32_t archer = 5;
constexpr uint32_t worker = 6;
constexpr uint32_t center = 7;
constexpr uint32_t tree = 8;
constexpr uint32_t farm = 9;
constexpr uint32_t bush = 10;
constexpr uint32_t rider = 11;
constexpr uint32_t barracks = 12;

constexpr uint32_t train_worker = 0;
constexpr uint32_t build_farm = 1;
constexpr uint32_t train_soldier = 2;
constexpr uint32_t advance = 3;
constexpr uint32_t build_barracks = 4;

// player 1 has a center at (10, 10)
sim::Setup make_game(sim::Setup setup = make_empty_setup(40))
{
	sim::EntityType soldier_type = walker_type;
	soldier_type.hit_points = 100;
	soldier_type.damage = 20;
	soldier_type.attack_range = Fixed::from_ratio(1, 2);
	soldier_type.ticks_between_attacks = 10;
	soldier_type.sight_range = Fixed::from_int(6);
	sim::EntityType archer_type = soldier_type;
	archer_type.attack_range = Fixed::from_int(5);
	sim::EntityType rider_type = soldier_type;
	rider_type.speed = soldier_type.speed * Fixed::from_int(3);
	sim::EntityType worker_type = walker_type;
	worker_type.is_worker = true;
	worker_type.hit_points = 20;
	sim::EntityType center_type{.size = 2, .is_obstacle = true, .hit_points = 100, .is_building = true, .accepts = {true, true, true, true, true}, .improvement = 0};
	sim::EntityType farm_type{.size = 2, .hit_points = 100, .is_building = true, .resource = Resource::Food, .max_workers = 1};
	sim::EntityType barracks_type{.size = 2, .is_obstacle = true, .hit_points = 100, .is_building = true, .priced_type = farm, .improvement = 0};
	const sim::EntityType tree_type{.radius = Fixed::from_ratio(1, 2), .size = 1, .is_obstacle = true, .resource = Resource::Wood, .resource_amount = 1000};
	sim::EntityType bush_type = tree_type;
	bush_type.resource = Resource::Food;
	for (const sim::EntityType& type : {soldier_type, archer_type, worker_type, center_type, tree_type, farm_type, bush_type, rider_type, barracks_type}) setup.rules.types.push_back(type);
	setup.rules.techs = {
		sim::Tech{.type = worker, .costs = {50, 0, 0, 0, 0}, .ticks = 20, .first_epoch = 0, .last_epoch = 9, .producers = {center}},
		sim::Tech{.type = farm, .costs = {0, 10, 0, 0, 0}, .ticks = 20, .first_epoch = 0, .last_epoch = 9, .producers = {worker}},
		sim::Tech{.type = soldier, .costs = {70, 0, 0, 0, 0}, .ticks = 20, .first_epoch = 0, .last_epoch = 9, .producers = {center}},
		sim::Tech{.type = std::nullopt, .costs = {}, .ticks = 10, .first_epoch = 0, .last_epoch = 9, .producers = {center}},
		sim::Tech{.type = barracks, .costs = {}, .ticks = 20, .first_epoch = 9, .last_epoch = 9, .producers = {worker}}
	};
	sim::Improvement improvement;
	improvement.gains[std::size_t(sim::Stat::Training)] = 10;
	improvement.costs[std::size_t(sim::Stat::Training)] = 50;
	setup.rules.improvements = {improvement};
	setup.rules.family_percentages = {{100}};
	for (auto& row : setup.rules.weapon_percentages) row.fill(100);
	setup.players = {{}, {.team = 1, .epoch = 0, .resources = {1000, 1000, 0, 0, 0}}, {.team = 2}};
	add_entity(setup, center, {Fixed::from_int(10), Fixed::from_int(10)});
	return setup;
}

void run(World& world, const std::vector<Command>& commands, uint32_t tick_count)
{
	world.tick(commands);
	for (uint32_t i = 1; i < tick_count; i++) world.tick({});
}

bool is_at(const World& world, EntityId id, Vec2 position, Fixed distance = Fixed::from_ratio(1, 2))
{
	return sim::get_length(world.get_entities()[id].position - position) <= distance;
}

// how many ticks it takes until it is there, or none
std::optional<uint32_t> wait_until_at(World& world, EntityId id, Vec2 position, uint32_t max_ticks = 1000)
{
	for (uint32_t i = 0; i < max_ticks; i++)
	{
		if (is_at(world, id, position)) return i;
		world.tick({});
	}
	return std::nullopt;
}
} // namespace

TEST_CASE("queued orders are carried out one after another")
{
	sim::Setup setup = make_game();
	const EntityId unit = add_entity(setup, soldier, at(5, 20));
	const EntityId enemy = add_entity(setup, worker, at(20, 30), 2);
	World world(setup);
	const std::vector<EntityId> units{unit};
	run(world, {
		sim::MoveCommand{.player = 1, .entities = units, .target = at(10, 20), .is_queued = true},
		sim::MoveCommand{.player = 1, .entities = units, .target = at(10, 25), .is_queued = true},
		sim::InteractCommand{.player = 1, .entities = units, .target = enemy, .is_queued = true},
		sim::MoveCommand{.player = 1, .entities = units, .target = at(5, 30), .is_queued = true}
	}, 1);
	CHECK(world.get_entities()[unit].get_pending_orders().size() == 3);
	CHECK(wait_until_at(world, unit, at(10, 20)));
	CHECK(wait_until_at(world, unit, at(10, 25)));
	CHECK(world.get_entities()[enemy].is_alive);
	CHECK(wait_until_at(world, unit, at(5, 30)));
	CHECK(!world.get_entities()[enemy].is_alive);
	run(world, {}, 20);
	CHECK(world.get_entities()[unit].order == Order::Idle);
	CHECK(world.get_entities()[unit].orders.empty());

	SECTION("until there is another one that isn't queued")
	{
		run(world, {sim::MoveCommand{.player = 1, .entities = units, .target = at(5, 5)}, sim::MoveCommand{.player = 1, .entities = units, .target = at(30, 5), .is_queued = true}}, 20);
		run(world, {sim::MoveCommand{.player = 1, .entities = units, .target = at(5, 35)}}, 200);
		CHECK(is_at(world, unit, at(5, 35)));
		run(world, {sim::MoveCommand{.player = 1, .entities = units, .target = at(5, 5)}, sim::MoveCommand{.player = 1, .entities = units, .target = at(30, 5), .is_queued = true}}, 20);
		run(world, {sim::StopCommand{.player = 1, .entities = units}}, 100);
		CHECK(world.get_entities()[unit].order == Order::Idle);
	}
	SECTION("and there can't be too many")
	{
		for (int i = 0; i < 100; i++) world.tick(std::vector<Command>{sim::MoveCommand{.player = 1, .entities = units, .target = at(5 + i % 30, 5), .is_queued = true}});
		CHECK(world.get_entities()[unit].orders.size() <= sim::max_order_count);
	}
}

TEST_CASE("workers build one thing after another and gather then")
{
	sim::Setup setup = make_game();
	const EntityId unit = add_entity(setup, worker, at(15, 15));
	const EntityId tree_id = add_entity(setup, tree, at(25, 15), 0);
	add_entity(setup, bush, at(20, 22), 0);
	World world(setup);
	run(world, {
		sim::BuildCommand{.player = 1, .entities = {unit}, .tech = build_farm, .position = at(18, 15), .is_queued = true},
		sim::BuildCommand{.player = 1, .entities = {unit}, .tech = build_farm, .position = at(18, 20), .is_queued = true},
		sim::InteractCommand{.player = 1, .entities = {unit}, .target = tree_id, .is_queued = true}
	}, 600);
	CHECK(std::ranges::count_if(world.get_entities(), [](const sim::Entity& entity) { return entity.type == farm && entity.ticks_to_build == 0; }) == 2);
	CHECK(world.get_entities()[unit].order == Order::Gather);
	CHECK(world.get_entities()[unit].target == tree_id);
	CHECK(world.count_gatherers(1) == std::array<uint32_t, 5>{0, 1, 0, 0, 0});
	// it doesn't go away with full hands
	run(world, {sim::MoveCommand{.player = 1, .entities = {unit}, .target = at(35, 35), .is_queued = true}}, 1500);
	CHECK(is_at(world, unit, at(35, 35)));
	CHECK(world.get_entities()[unit].carried_amount == 0);
	CHECK(world.get_players()[1].statistics.gathered[std::size_t(Resource::Wood)] > 0);
	CHECK(world.get_players()[1].statistics.buildings_built == 2);
}

TEST_CASE("patrols go back and forth")
{
	sim::Setup setup = make_game();
	const EntityId unit = add_entity(setup, soldier, at(20, 5));
	World world(setup);
	run(world, {sim::MoveCommand{.player = 1, .entities = {unit}, .target = at(30, 5), .patrols = true}}, 1);
	SECTION("between two places")
	{
		for (int round = 0; round < 3; round++)
		{
			CHECK(wait_until_at(world, unit, at(30, 5)));
			CHECK(wait_until_at(world, unit, at(20, 5)));
		}
	}
	SECTION("or more, in the order in which they were added")
	{
		run(world, {sim::MoveCommand{.player = 1, .entities = {unit}, .target = at(30, 15), .patrols = true, .is_queued = true}, sim::MoveCommand{.player = 1, .entities = {unit}, .target = at(20, 15), .patrols = true, .is_queued = true}}, 1);
		for (int round = 0; round < 3; round++)
		{
			for (const Vec2 place : {at(30, 5), at(30, 15), at(20, 15), at(20, 5)})
			{
				const std::optional<uint32_t> ticks = wait_until_at(world, unit, place);
				REQUIRE(ticks);
				CHECK(*ticks < 130);
			}
		}
	}
	SECTION("and go on after a fight")
	{
		const EntityId enemy = EntityId(world.get_entities().size());
		run(world, {sim::CheatCommand{.player = 1, .cheat = sim::Cheat::Create, .target = 2, .value = worker, .position = at(26, 8)}}, 400);
		CHECK(!world.get_entities()[enemy].is_alive);
		CHECK(world.get_players()[1].statistics.units_killed == 1);
		CHECK(world.get_players()[2].statistics.units_lost == 1);
		CHECK(wait_until_at(world, unit, at(20, 5)));
		CHECK(wait_until_at(world, unit, at(30, 5)));
	}
}

TEST_CASE("guards follow whom they guard and attack who comes close")
{
	sim::Setup setup = make_game();
	const EntityId guard = add_entity(setup, soldier, at(20, 5));
	const EntityId guarded = add_entity(setup, worker, at(22, 5));
	World world(setup);
	run(world, {sim::GuardCommand{.player = 1, .entities = {guard, guarded}, .target = guarded}, sim::MoveCommand{.player = 1, .entities = {guarded}, .target = at(35, 35)}}, 500);
	CHECK(is_at(world, guard, at(35, 35), Fixed::from_int(5)));
	CHECK(world.get_entities()[guard].order == Order::Guard);
	const EntityId enemy = EntityId(world.get_entities().size());
	run(world, {sim::CheatCommand{.player = 1, .cheat = sim::Cheat::Create, .target = 2, .value = worker, .position = at(31, 33)}}, 200);
	CHECK(!world.get_entities()[enemy].is_alive);
	CHECK(world.get_entities()[guard].order == Order::Guard);
	run(world, {sim::DestroyCommand{.player = 1, .entities = {guarded}}}, 5);
	CHECK(world.get_entities()[guard].order == Order::Idle);
	// those of others aren't guarded
	run(world, {sim::GuardCommand{.player = 2, .entities = {guard}, .target = 0}}, 2);
	CHECK(world.get_entities()[guard].order == Order::Idle);
}

TEST_CASE("scouts go everywhere and stop then")
{
	sim::Setup setup = make_game();
	const EntityId first = add_entity(setup, rider, at(20, 5));
	const EntityId second = add_entity(setup, rider, at(20, 6));
	World world(setup);
	run(world, {sim::ScoutCommand{.player = 1, .entities = {first, second}}}, 1);
	std::vector<bool> is_seen(4);
	uint32_t ticks = 0;
	for (; ticks < 3000 && world.get_entities()[first].order == Order::Scout; ticks++)
	{
		world.tick({});
		for (const EntityId id : {first, second})
		{
			for (std::size_t i = 0; i < 4; i++) is_seen[i] = is_seen[i] || is_at(world, id, at(i % 2 == 0 ? 3 : 36, i < 2 ? 3 : 36), Fixed::from_int(8));
		}
	}
	CHECK(ticks < 3000);
	CHECK(std::ranges::count(is_seen, true) == 4);
	run(world, {}, 100);
	CHECK(world.get_entities()[second].order == Order::Idle);
}

TEST_CASE("units start to work where their building sends them")
{
	sim::Setup setup = make_game();
	const EntityId tree_id = add_entity(setup, tree, at(18, 10), 0);
	const EntityId farm_id = add_entity(setup, farm, {Fixed::from_int(10), Fixed::from_int(18)});
	World world(setup);
	const Command train = sim::TrainCommand{.player = 1, .building = 0, .tech = train_worker};
	run(world, {sim::RallyCommand{.player = 1, .building = 0, .target = at(18, 10), .target_entity = tree_id}, train}, 40);
	REQUIRE(world.get_entities().size() == setup.entities.size() + 1);
	const EntityId first = EntityId(setup.entities.size());
	CHECK(world.get_entities()[first].order == Order::Gather);
	CHECK(world.get_entities()[first].target == tree_id);
	// only one of them has room on the farm, so the other one waits there
	run(world, {sim::RallyCommand{.player = 1, .building = 0, .target = at(10, 18), .target_entity = farm_id}, train, train, sim::TrainCommand{.player = 1, .building = 0, .tech = train_soldier}}, 200);
	CHECK(world.count_workers(farm_id) == 1);
	CHECK(world.get_players()[1].statistics.units_trained == 4);
	for (EntityId id = first + 1; id < world.get_entities().size(); id++) CHECK(is_at(world, id, at(10, 18), Fixed::from_int(3)));
	// something that never was there
	run(world, {sim::RallyCommand{.player = 1, .building = 0, .target = at(30, 18), .target_entity = 5000}, train}, 300);
	CHECK(is_at(world, EntityId(world.get_entities().size() - 1), at(30, 18)));
}

TEST_CASE("after a storage is built, its builders gather what is closest")
{
	for (const bool is_wood_closer : {false, true})
	{
		sim::Setup setup = make_game();
		setup.rules.techs[build_farm].type = center;
		const EntityId unit = add_entity(setup, worker, at(20, 20));
		const EntityId tree_id = add_entity(setup, tree, at(is_wood_closer ? 27 : 32, 20), 0);
		const EntityId bush_id = add_entity(setup, bush, at(is_wood_closer ? 18 : 27, 25), 0);
		World world(setup);
		run(world, {sim::BuildCommand{.player = 1, .entities = {unit}, .tech = build_farm, .position = at(25, 20)}}, 200);
		CHECK(world.get_entities()[unit].order == Order::Gather);
		CHECK(world.get_entities()[unit].target == (is_wood_closer ? tree_id : bush_id));
	}
}

TEST_CASE("anything can be taken out of a queue")
{
	World world(make_game());
	const auto train = [](uint32_t tech) { return sim::TrainCommand{.player = 1, .building = 0, .tech = tech}; };
	run(world, {train(train_worker), train(train_soldier), train(train_worker)}, 5);
	CHECK(world.get_players()[1].resources[0] == 830);
	run(world, {sim::CancelCommand{.player = 1, .building = 0, .index = 1, .tech = train_soldier}}, 1);
	CHECK(world.get_entities()[0].queue == std::vector<uint32_t>{train_worker, train_worker});
	CHECK(world.get_players()[1].resources[0] == 900);
	CHECK(world.get_entities()[0].queue_ticks > 3);
	// it isn't there anymore, and nothing else is taken instead
	run(world, {sim::CancelCommand{.player = 1, .building = 0, .index = 1, .tech = train_soldier}}, 1);
	CHECK(world.get_entities()[0].queue.size() == 2);
	run(world, {sim::CancelCommand{.player = 1, .building = 0, .index = 0, .tech = train_worker}}, 1);
	CHECK(world.get_entities()[0].queue.size() == 1);
	CHECK(world.get_entities()[0].queue_ticks <= 1);
}

TEST_CASE("a group stands as it is told to")
{
	sim::Setup setup = make_game();
	std::vector<EntityId> units;
	for (int i = 0; i < 6; i++) units.push_back(add_entity(setup, archer, at(20 + i, 5)));
	for (int i = 0; i < 6; i++) units.push_back(add_entity(setup, soldier, at(20 + i, 3)));
	const auto get_size = [&](const sim::Formation& formation)
	{
		World world(setup);
		run(world, {sim::MoveCommand{.player = 1, .entities = units, .target = at(23, 25), .formation = formation}}, 500);
		Vec2 least = at(39, 39);
		Vec2 most = at(0, 0);
		Fixed archers;
		Fixed soldiers;
		for (std::size_t i = 0; i < units.size(); i++)
		{
			const Vec2 position = world.get_entities()[units[i]].position;
			least = {std::min(least.x, position.x), std::min(least.y, position.y)};
			most = {std::max(most.x, position.x), std::max(most.y, position.y)};
			(i < 6 ? archers : soldiers) += position.y;
		}
		// who fights from close by has passed the others
		CAPTURE(int(formation.shape), int(formation.spacing), soldiers.get_raw(), archers.get_raw());
		// in one row or without much space, they may not get past each other
		if (formation.shape != sim::Formation::Shape::Line && formation.spacing != sim::Formation::Spacing::Tight) CHECK(soldiers >= archers);
		return most - least;
	};
	using Shape = sim::Formation::Shape;
	using Spacing = sim::Formation::Spacing;
	const Vec2 normal = get_size({});
	const Vec2 tight = get_size({.spacing = Spacing::Tight});
	const Vec2 loose = get_size({.spacing = Spacing::Loose});
	CHECK(tight.x < normal.x);
	CHECK(loose.x > normal.x * Fixed::from_int(2));
	const Vec2 line = get_size({.shape = Shape::Line});
	CHECK(line.x > normal.x);
	CHECK(line.y < normal.y);
	const Vec2 column = get_size({.shape = Shape::Column});
	CHECK(column.x < normal.x);
	CHECK(column.y > normal.y);
	CHECK(get_size({.shape = Shape::Wedge}).y > normal.y);
}

TEST_CASE("a group can stay together")
{
	sim::Setup setup = make_game();
	const EntityId slow = add_entity(setup, soldier, at(5, 5));
	const EntityId fast = add_entity(setup, rider, at(5, 6));
	World world(setup);
	run(world, {sim::MoveCommand{.player = 1, .entities = {slow, fast}, .target = at(35, 5), .formation = {.keeps_pace = true}}}, 150);
	CHECK(is_at(world, fast, world.get_entities()[slow].position, Fixed::from_int(2)));
	run(world, {sim::MoveCommand{.player = 1, .entities = {slow, fast}, .target = at(5, 5)}}, 50);
	CHECK(!is_at(world, fast, world.get_entities()[slow].position, Fixed::from_int(5)));
}

TEST_CASE("units notice what is built in their way")
{
	sim::Setup setup = make_game();
	setup.rules.types[farm].is_obstacle = true;
	const EntityId unit = add_entity(setup, soldier, at(5, 25));
	const EntityId builder = add_entity(setup, worker, at(30, 30));
	const EntityId standing = add_entity(setup, soldier, at(20, 30));
	World world(setup);
	SECTION("on their destination")
	{
		run(world, {sim::MoveCommand{.player = 1, .entities = {unit}, .target = at(30, 25)}}, 20);
		run(world, {sim::BuildCommand{.player = 1, .entities = {builder}, .tech = build_farm, .position = at(30, 25)}}, 500);
		CHECK(is_at(world, unit, at(30, 25), Fixed::from_int(3)));
	}
	SECTION("in their way")
	{
		run(world, {sim::MoveCommand{.player = 1, .entities = {unit}, .target = at(30, 25)}}, 20);
		for (int i = 0; i < 6; i++) run(world, {sim::BuildCommand{.player = 1, .entities = {builder}, .tech = build_farm, .position = at(12 + 3 * i, 25)}}, 5);
		CHECK(wait_until_at(world, unit, at(30, 25), 500));
	}
	SECTION("on top of them")
	{
		run(world, {sim::BuildCommand{.player = 1, .entities = {builder}, .tech = build_farm, .position = at(20, 30)}}, 60);
		CHECK(world.get_grid().is_free(*world.get_grid().find_cell(world.get_entities()[standing].position)));
	}
}

TEST_CASE("nobody gets beyond the last epoch")
{
	sim::Setup setup = make_game();
	setup.rules.last_epoch = 1;
	World world(setup);
	const Command command = sim::TrainCommand{.player = 1, .building = 0, .tech = advance};
	run(world, {command}, 20);
	CHECK(world.get_players()[1].epoch == 1);
	CHECK(world.get_players()[1].statistics.epoch_ticks.contains(1));
	CHECK(!world.is_available(1, advance, center));
	run(world, {command, sim::CheatCommand{.player = 1, .cheat = sim::Cheat::NextEpoch, .target = 1}}, 20);
	CHECK(world.get_players()[1].epoch == 1);
}

TEST_CASE("what can't be built has the price of something else for its improvements")
{
	sim::Setup setup = make_game();
	setup.rules.techs.pop_back();
	World world(setup);
	CHECK(world.get_improvement_costs(1, barracks, std::size_t(sim::Stat::Training)) == sim::Resources{0, 5, 0, 0, 0});
	setup.rules.types[barracks].priced_type.reset();
	CHECK(!World(setup).get_improvement_costs(1, barracks, std::size_t(sim::Stat::Training)));
}

TEST_CASE("what happened is counted over time")
{
	sim::Setup setup = make_game();
	add_entity(setup, soldier, at(20, 20));
	World world(setup);
	run(world, {}, uint32_t(2 * sim::Statistics::ticks_between_samples));
	const sim::Statistics& statistics = world.get_players()[1].statistics;
	REQUIRE(statistics.samples.size() == 2);
	CHECK(statistics.samples[1].soldiers == 1);
	CHECK(statistics.largest_army == 1);
}
