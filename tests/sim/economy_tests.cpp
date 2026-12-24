#include <algorithm>
#include <optional>
#include <set>
#include <utility>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "sim/test_map.hpp"
#include "sim/world.hpp"

using sim::Command;
using sim::EntityId;
using sim::Fixed;
using sim::Resource;
using sim::Tech;
using sim::World;

namespace
{
constexpr uint32_t worker = 4;
constexpr uint32_t center = 5;
constexpr uint32_t tree = 6;
constexpr uint32_t house = 7;
constexpr uint32_t farm = 8;
constexpr uint32_t dock = 9;

constexpr uint32_t train_worker = 0;
constexpr uint32_t build_house = 1;
constexpr uint32_t advance = 2;
constexpr uint32_t build_farm = 3;
constexpr uint32_t build_dock = 4;

sim::EntityType make_building(uint32_t size)
{
	return {.size = size, .is_obstacle = true, .hit_points = 100, .is_building = true};
}

// player 1 has a center at (10, 10)
sim::Setup make_town(sim::Setup setup = make_empty_setup(30))
{
	sim::EntityType worker_type = walker_type;
	worker_type.is_worker = true;
	worker_type.hit_points = 20;
	worker_type.population = 1;
	sim::EntityType center_type = make_building(2);
	center_type.accepts = {true, true, true, true, true};
	sim::EntityType farm_type = make_building(2);
	farm_type.is_obstacle = false;
	farm_type.resource = Resource::Food;
	sim::EntityType dock_type = make_building(2);
	dock_type.medium = sim::Medium::Water;
	const sim::EntityType tree_type{.radius = Fixed::from_ratio(1, 2), .size = 1, .is_obstacle = true, .resource = Resource::Wood, .resource_amount = 15};
	for (const sim::EntityType& type : {worker_type, center_type, tree_type, make_building(1), farm_type, dock_type}) setup.rules.types.push_back(type);
	setup.rules.techs = {
		Tech{.type = worker, .costs = {50, 0, 0, 0, 0}, .ticks = 20, .first_epoch = 0, .last_epoch = 9, .producers = {center}},
		Tech{.type = house, .costs = {0, 30, 0, 0, 0}, .ticks = 40, .first_epoch = 1, .last_epoch = 9, .producers = {worker}},
		Tech{.type = std::nullopt, .costs = {100, 0, 0, 0, 0}, .ticks = 30, .first_epoch = 0, .last_epoch = 0, .producers = {center}},
		Tech{.type = farm, .costs = {0, 10, 0, 0, 0}, .ticks = 40, .first_epoch = 0, .last_epoch = 9, .producers = {worker}},
		Tech{.type = dock, .costs = {0, 10, 0, 0, 0}, .ticks = 40, .first_epoch = 0, .last_epoch = 9, .producers = {worker}}
	};
	setup.players = {{}, {.team = 1, .epoch = 0, .resources = {200, 60, 0, 0, 0}}};
	add_entity(setup, center, {Fixed::from_int(10), Fixed::from_int(10)});
	return setup;
}

void run(World& world, const std::vector<Command>& commands, uint32_t tick_count)
{
	world.tick(commands);
	for (uint32_t i = 1; i < tick_count; i++) world.tick({});
}

uint32_t get_amount(const World& world, Resource resource)
{
	return world.get_players()[1].resources[std::size_t(resource)];
}
} // namespace

TEST_CASE("workers bring resources to a storage until there is nothing left")
{
	sim::Setup setup = make_town();
	const EntityId tree_id = add_entity(setup, tree, at(16, 10), 0);
	const EntityId other_tree_id = add_entity(setup, tree, at(17, 14), 0);
	const EntityId far_tree_id = add_entity(setup, tree, at(28, 29), 0);
	const EntityId worker_id = add_entity(setup, worker, at(14, 10));
	World world(setup);
	run(world, {sim::InteractCommand{.player = 1, .entities = {worker_id}, .target = tree_id}}, 300);
	CHECK(get_amount(world, Resource::Wood) == 70);
	run(world, {}, 1700);
	CHECK(!world.get_entities()[tree_id].is_alive);
	CHECK(!world.get_entities()[other_tree_id].is_alive);
	CHECK(world.get_entities()[far_tree_id].resource_left == 15);
	CHECK(world.get_grid().is_free(16, 10, sim::Terrain::Land));
	CHECK(get_amount(world, Resource::Wood) == 90);
	CHECK(world.get_entities()[worker_id].order == sim::Order::Idle);
}

TEST_CASE("buildings train units in the order they were asked for")
{
	const sim::Setup setup = make_town();
	World world(setup);
	const Command train = sim::TrainCommand{.player = 1, .building = 0, .tech = train_worker};
	run(world, {train, train, sim::RallyCommand{.player = 1, .building = 0, .target = at(20, 10)}}, 1);
	CHECK(get_amount(world, Resource::Food) == 100);
	CHECK(world.get_entities()[0].queue.size() == 2);
	run(world, {}, 20);
	REQUIRE(world.get_entities().size() == 2);
	CHECK(world.get_entities()[1].type == worker);
	run(world, {sim::CancelCommand{.player = 1, .building = 0}}, 200);
	CHECK(get_amount(world, Resource::Food) == 150);
	CHECK(world.get_entities().size() == 2);
	CHECK(world.get_entities()[1].position == at(20, 10));
	CHECK(world.get_players()[1].population == 1);
	// neither the wrong player nor the wrong building, nor without enough resources
	run(world, {sim::TrainCommand{.player = 0, .building = 0, .tech = train_worker}, sim::TrainCommand{.player = 1, .building = 0, .tech = build_house}, sim::TrainCommand{.player = 1, .building = 9, .tech = 0}, train, train, train, train}, 1);
	CHECK(get_amount(world, Resource::Food) == 0);
	CHECK(world.get_entities()[0].queue.size() == 3);
}

TEST_CASE("the population limit holds up training")
{
	sim::Setup setup = make_town();
	setup.rules.max_population = 1;
	add_entity(setup, worker, at(2, 2));
	World world(setup);
	run(world, {sim::TrainCommand{.player = 1, .building = 0, .tech = train_worker}}, 100);
	CHECK(world.get_players()[1].population == 1);
	CHECK(world.get_entities()[0].queue.size() == 1);
}

TEST_CASE("the next epoch allows more")
{
	sim::Setup setup = make_town();
	const EntityId worker_id = add_entity(setup, worker, at(14, 10));
	World world(setup);
	const Command build = sim::BuildCommand{.player = 1, .entities = {worker_id}, .tech = build_house, .position = at(18, 10)};
	const Command research = sim::TrainCommand{.player = 1, .building = 0, .tech = advance};
	run(world, {build, research, research}, 31);
	CHECK(world.get_entities().size() == 2);
	CHECK(get_amount(world, Resource::Food) == 100);
	CHECK(world.get_players()[1].epoch == 1);
	run(world, {build}, 1);
	REQUIRE(world.get_entities().size() == 3);
	CHECK(get_amount(world, Resource::Wood) == 30);
	CHECK(world.get_entities()[2].hit_points == 1);
	CHECK(!world.get_grid().is_free(18, 10, sim::Terrain::Land));
	run(world, {}, 120);
	CHECK(world.get_entities()[2].ticks_to_build == 0);
	CHECK(world.get_entities()[2].hit_points == 100);
	CHECK(world.get_entities()[worker_id].order == sim::Order::Idle);
	// something is there already
	run(world, {build}, 1);
	CHECK(world.get_entities().size() == 3);
}

TEST_CASE("workers go on with a new farm")
{
	sim::Setup setup = make_town();
	const EntityId worker_id = add_entity(setup, worker, at(14, 10));
	World world(setup);
	run(world, {sim::BuildCommand{.player = 1, .entities = {worker_id}, .tech = build_farm, .position = at(15, 10)}}, 1000);
	CHECK(world.get_entities()[worker_id].order == sim::Order::Gather);
	CHECK(get_amount(world, Resource::Food) >= 220);
	CHECK(world.get_grid().is_free(15, 10, sim::Terrain::Land));
	// it stands on the farm while it works
	const sim::Entity& entity = world.get_entities()[worker_id];
	for (int i = 0; i < 400 && (entity.is_returning || entity.is_moving || entity.work_ticks == 0); i++) run(world, {}, 1);
	CHECK(world.get_distance(entity, world.get_entities()[entity.target]) == Fixed());
}

TEST_CASE("workers go right up to what they work on and spread around it")
{
	sim::Setup setup = make_town();
	std::vector<EntityId> workers;
	for (int64_t i = 0; i < 4; i++) workers.push_back(add_entity(setup, worker, at(14, 10 + i)));
	const EntityId target = add_entity(setup, tree, at(18, 12), 0);
	World world(setup);
	run(world, {sim::InteractCommand{.player = 1, .entities = workers, .target = target}}, 100);
	std::vector<std::pair<int64_t, int64_t>> cells;
	for (const EntityId id : workers)
	{
		const sim::Entity& entity = world.get_entities()[id];
		CHECK(entity.order == sim::Order::Gather);
		CHECK(!entity.is_moving);
		CHECK(world.get_distance(entity, world.get_entities()[target]) <= world.get_type(entity).radius + Fixed::from_ratio(2, 5));
		const std::pair<int64_t, int64_t> cell(entity.position.x.floor(), entity.position.y.floor());
		if (!std::ranges::contains(cells, cell)) cells.push_back(cell);
	}
	CHECK(cells.size() >= 3);
}

TEST_CASE("docks are built on the coast")
{
	sim::Setup setup = make_empty_setup(30);
	for (uint32_t i = 0; i < 900; i++)
	{
		if (i % 30 >= 20) setup.terrain[i] = sim::Terrain::Water;
	}
	setup = make_town(setup);
	const EntityId worker_id = add_entity(setup, worker, at(14, 10));
	World world(setup);
	const auto build = [&](int64_t x) { return sim::BuildCommand{.player = 1, .entities = {worker_id}, .tech = build_dock, .position = {Fixed::from_int(x), Fixed::from_int(10)}}; };
	run(world, {build(20), build(25), build(16)}, 1);
	CHECK(world.get_entities().size() == 2);
	run(world, {build(21)}, 200);
	REQUIRE(world.get_entities().size() == 3);
	CHECK(world.get_entities()[2].ticks_to_build == 0);
}

TEST_CASE("something unique can't be trained again while it is queued or alive")
{
	sim::Setup setup = make_town();
	setup.rules.types[worker].is_unique = true;
	World world(std::move(setup));
	const sim::TrainCommand train{.player = 1, .building = 0, .tech = train_worker};
	run(world, {train, train}, 1);
	CHECK(world.get_entities()[0].queue.size() == 1);
	CHECK(get_amount(world, Resource::Food) == 150);
	run(world, {}, 30);
	REQUIRE(world.get_entities().size() == 2);
	run(world, {train}, 1);
	CHECK(world.get_entities()[0].queue.empty());
}

TEST_CASE("whoever stands where something is built gets out of it")
{
	sim::Setup setup = make_town();
	setup.players[1].epoch = 1;
	const EntityId builder = add_entity(setup, worker, at(14, 10));
	const EntityId bystander = add_entity(setup, worker, at(18, 10));
	World world(setup);
	run(world, {sim::BuildCommand{.player = 1, .entities = {builder}, .tech = build_house, .position = at(18, 10)}}, 10);
	REQUIRE(!world.get_grid().is_free(18, 10, sim::Terrain::Land));
	run(world, {sim::MoveCommand{.player = 1, .entities = {bystander}, .target = at(24, 10)}}, 200);
	CHECK(world.get_entities()[bystander].position == at(24, 10));
	// but not in again
	run(world, {sim::MoveCommand{.player = 1, .entities = {bystander}, .target = at(12, 10)}}, 60);
	CHECK(world.get_grid().is_free(*world.get_grid().find_cell(world.get_entities()[bystander].position)));
}

TEST_CASE("a worker brings what it carries to a building even if it has done something else meanwhile")
{
	sim::Setup setup = make_town();
	const EntityId worker_id = add_entity(setup, worker, at(14, 10));
	const EntityId target = add_entity(setup, tree, at(16, 10), 0);
	World world(setup);
	run(world, {sim::InteractCommand{.player = 1, .entities = {worker_id}, .target = target}}, 1);
	while (world.get_entities()[worker_id].carried_amount < 3) run(world, {}, 1);
	run(world, {sim::MoveCommand{.player = 1, .entities = {worker_id}, .target = at(15, 20)}}, 40);
	run(world, {sim::InteractCommand{.player = 1, .entities = {worker_id}, .target = 0}}, 400);
	CHECK(get_amount(world, Resource::Wood) == 63);
	CHECK(world.get_entities()[worker_id].order == sim::Order::Idle);
}

TEST_CASE("a foundation can be cancelled, but isn't placed where nobody gets to")
{
	sim::Setup setup = make_empty_setup(30);
	for (uint32_t i = 0; i < 900; i++)
	{
		if (i % 30 >= 20 && i % 30 < 23) setup.terrain[i] = sim::Terrain::Water;
	}
	setup = make_town(setup);
	const EntityId worker_id = add_entity(setup, worker, at(14, 10));
	World world(setup);
	run(world, {sim::BuildCommand{.player = 1, .entities = {worker_id}, .tech = build_farm, .position = at(26, 10)}}, 1);
	CHECK(world.get_entities().size() == 2);
	run(world, {sim::BuildCommand{.player = 1, .entities = {worker_id}, .tech = build_farm, .position = at(16, 20)}}, 1);
	REQUIRE(world.get_entities().size() == 3);
	CHECK(get_amount(world, Resource::Wood) == 50);
	run(world, {sim::CancelCommand{.player = 1, .building = 2}}, 2);
	CHECK(!world.get_entities()[2].is_alive);
	CHECK(get_amount(world, Resource::Wood) == 60);
	CHECK(world.get_entities()[worker_id].order == sim::Order::Idle);
}

TEST_CASE("the next epoch doesn't wait for room for a unit")
{
	sim::Setup setup = make_town();
	setup.rules.max_population = 1;
	add_entity(setup, worker, at(14, 10));
	World world(setup);
	run(world, {sim::TrainCommand{.player = 1, .building = 0, .tech = train_worker}, sim::TrainCommand{.player = 1, .building = 0, .tech = advance}}, 200);
	CHECK(world.get_players()[1].epoch == 1);
	CHECK(world.get_entities().size() == 2);
}

TEST_CASE("cheats do what the rules don't allow")
{
	sim::Setup setup = make_town();
	const EntityId worker_id = add_entity(setup, worker, at(14, 10));
	World world(setup);
	const auto cheat = [](sim::Cheat kind, uint32_t value = 0, sim::Vec2 position = {}, sim::PlayerId target = 1) { return sim::CheatCommand{.player = 1, .cheat = kind, .target = target, .value = value, .position = position}; };
	const uint32_t food = get_amount(world, Resource::Food);
	// the queued epoch doesn't come on top
	run(world, {sim::TrainCommand{.player = 1, .building = 0, .tech = advance}, cheat(sim::Cheat::NextEpoch), cheat(sim::Cheat::Resources, 1000)}, 40);
	CHECK(world.get_players()[1].epoch == 1);
	CHECK(get_amount(world, Resource::Food) == food - 100 + 1000);
	// there is none after it
	run(world, {cheat(sim::Cheat::NextEpoch)}, 1);
	CHECK(world.get_players()[1].epoch == 1);

	run(world, {cheat(sim::Cheat::FastWork, 1), sim::TrainCommand{.player = 1, .building = 0, .tech = train_worker}, sim::BuildCommand{.player = 1, .entities = {worker_id}, .tech = build_house, .position = at(15, 10)}}, 2);
	REQUIRE(world.get_entities().size() == 4);
	run(world, {}, 60);
	CHECK(std::ranges::all_of(world.get_entities(), [](const sim::Entity& entity) { return entity.ticks_to_build == 0; }));

	run(world, {cheat(sim::Cheat::Create, house, at(20, 20)), cheat(sim::Cheat::Create, worker, at(22, 20))}, 1);
	REQUIRE(world.get_entities().size() == 6);
	CHECK(world.get_entities()[5].position == at(22, 20));
	// not on another building, and neither what nor whom there isn't
	run(world, {cheat(sim::Cheat::Create, house, at(20, 20)), cheat(sim::Cheat::Create, 999, at(5, 5)), cheat(sim::Cheat::Create, worker, at(5, 5), 9), cheat(sim::Cheat::Defeat, 0, {}, 0), cheat(sim::Cheat(77))}, 1);
	CHECK(world.get_entities().size() == 6);

	run(world, {cheat(sim::Cheat::Defeat)}, 60);
	CHECK(world.get_players()[1].is_defeated);
	CHECK(world.get_players()[1].population == 0);
}

TEST_CASE("only some can work on a farm, the others look for another one")
{
	sim::Setup setup = make_town();
	setup.rules.types[farm].max_workers = 2;
	const EntityId farm_id = add_entity(setup, farm, {Fixed::from_int(16), Fixed::from_int(10)});
	std::vector<EntityId> workers;
	for (int i = 0; i < 3; i++) workers.push_back(add_entity(setup, worker, at(14, 9 + i)));
	SECTION("there is none")
	{
		World world(setup);
		run(world, {sim::InteractCommand{.player = 1, .entities = workers, .target = farm_id}}, 100);
		CHECK(world.count_workers(farm_id) == 2);
		CHECK(world.get_entities()[workers[2]].order == sim::Order::Idle);
		CHECK(!world.has_room_for_worker(farm_id, workers[2]));
		CHECK(world.has_room_for_worker(farm_id, workers[0]));
		// somebody else can take the place of whoever leaves
		run(world, {sim::StopCommand{.player = 1, .entities = {workers[0]}}}, 1);
		run(world, {sim::InteractCommand{.player = 1, .entities = {workers[2]}, .target = farm_id}}, 100);
		CHECK(world.get_entities()[workers[2]].target == farm_id);
		CHECK(world.count_workers(farm_id) == 2);
	}
	SECTION("there is one")
	{
		const EntityId other_id = add_entity(setup, farm, {Fixed::from_int(20), Fixed::from_int(10)});
		World world(setup);
		run(world, {sim::InteractCommand{.player = 1, .entities = workers, .target = farm_id}}, 100);
		CHECK(world.count_workers(farm_id) == 2);
		CHECK(world.count_workers(other_id) == 1);
	}
}

TEST_CASE("nothing is built on a runway")
{
	sim::Setup setup = make_town();
	add_entity(setup, tree, at(20, 26), 0);
	sim::EntityType airport_type = make_building(2);
	airport_type.runway_length = 4;
	setup.rules.types.push_back(airport_type);
	const uint32_t airport = uint32_t(setup.rules.types.size()) - 1;
	add_entity(setup, airport, {Fixed::from_int(16), Fixed::from_int(16)});
	const World world(setup);
	const sim::EntityType& house_type = setup.rules.types[house];
	CHECK(!world.can_build_at(house_type, at(15, 17)));
	CHECK(!world.can_build_at(house_type, at(16, 20)));
	CHECK(world.can_build_at(house_type, at(16, 21)));
	CHECK(world.can_build_at(house_type, at(17, 20)));
	CHECK(world.can_build_at(house_type, at(16, 14)));
	// units can walk over it
	CHECK(world.get_grid().is_free(16, 18, sim::Terrain::Land));
	// the tree would be on it, then the map would end
	const auto can_build = [&](int64_t x, int64_t y) { return world.can_build_at(airport_type, {Fixed::from_int(x), Fixed::from_int(y)}); };
	CHECK(!can_build(21, 22));
	CHECK(can_build(21, 20));
	CHECK(can_build(25, 25));
	CHECK(!can_build(25, 26));
}

TEST_CASE("players can destroy what is theirs")
{
	sim::Setup setup = make_town();
	const EntityId worker_id = add_entity(setup, worker, at(14, 10));
	const EntityId other = add_entity(setup, worker, at(20, 10), 2);
	World world(setup);
	run(world, {sim::BuildCommand{.player = 1, .entities = {worker_id}, .tech = build_farm, .position = at(16, 20)}}, 1);
	const EntityId foundation = EntityId(world.get_entities().size() - 1);
	REQUIRE(foundation > other);
	CHECK(get_amount(world, Resource::Wood) == 50);
	run(world, {sim::DestroyCommand{.player = 1, .entities = {other, foundation, worker_id, 1000}}}, 2);
	CHECK(world.get_entities()[other].is_alive);
	CHECK(!world.get_entities()[foundation].is_alive);
	CHECK(!world.get_entities()[worker_id].is_alive);
	// it wasn't built yet
	CHECK(get_amount(world, Resource::Wood) == 60);
}

TEST_CASE("animals are killed before they are taken apart")
{
	sim::Setup setup = make_town();
	setup.rules.types[worker].damage = 5;
	setup.rules.types[worker].hit_points = 60;
	setup.rules.types[worker].attack_range = Fixed::from_int(2);
	setup.rules.types[worker].ticks_between_attacks = 20;
	for (auto& row : setup.rules.weapon_percentages) row.fill(100);
	sim::EntityType tiger_type = walker_type;
	tiger_type.is_animal = true;
	tiger_type.hit_points = 12;
	tiger_type.damage = 4;
	tiger_type.attack_range = Fixed::from_ratio(1, 2);
	tiger_type.ticks_between_attacks = 20;
	tiger_type.sight_range = Fixed::from_int(6);
	tiger_type.resource = Resource::Food;
	tiger_type.resource_amount = 20;
	const uint32_t tiger = uint32_t(setup.rules.types.size());
	setup.rules.types.push_back(tiger_type);
	const EntityId hunter = add_entity(setup, worker, at(14, 10));
	const EntityId animal = add_entity(setup, tiger, at(20, 10), 0);
	World world(setup);
	// it doesn't start
	run(world, {}, 100);
	CHECK(world.get_entities()[hunter].hit_points == 60);
	CHECK(world.get_entities()[animal].order == sim::Order::Idle);

	run(world, {sim::InteractCommand{.player = 1, .entities = {hunter}, .target = animal}}, 65);
	CHECK(!world.get_entities()[animal].is_carcass);
	CHECK(world.get_entities()[hunter].carried_amount == 0);
	run(world, {}, 60);
	CHECK(world.get_entities()[animal].is_carcass);
	// but it defended itself
	CHECK(world.get_entities()[hunter].hit_points < 60);
	const uint32_t food = get_amount(world, Resource::Food);
	run(world, {}, 1500);
	CHECK(!world.get_entities()[animal].is_alive);
	CHECK(get_amount(world, Resource::Food) == food + 20);
}

TEST_CASE("research is done once, in its order, and changes what a player has")
{
	sim::Setup setup = make_town();
	setup.players[1].resources = {1000, 1000, 0, 0, 0};
	sim::Research tools;
	tools.gathering_time_reduction[std::size_t(sim::Work::Woodcutting)] = 50;
	sim::Research medicine;
	medicine.types[worker] = {.hit_points = 50, .speed = Fixed::from_ratio(1, 20)};
	medicine.population = 5;
	medicine.requirement = 0;
	setup.rules.research = {tools, medicine};
	const uint32_t first = uint32_t(setup.rules.techs.size());
	setup.rules.techs.push_back({.costs = {100, 0, 0, 0, 0}, .ticks = 20, .first_epoch = 1, .last_epoch = 9, .producers = {center}, .research = 0});
	setup.rules.techs.push_back({.costs = {100, 0, 0, 0, 0}, .ticks = 20, .first_epoch = 1, .last_epoch = 9, .producers = {center}, .research = 1});
	// what belongs to the first epoch would be done already
	setup.rules.techs.push_back({.costs = {}, .ticks = 1, .first_epoch = 0, .last_epoch = 0, .producers = {center}});
	add_entity(setup, tree, at(15, 10), 0);
	const EntityId unit = add_entity(setup, worker, at(14, 10));
	World world(setup);
	World usual_world(setup);
	const auto research = [&](uint32_t tech) { return Command(sim::TrainCommand{.player = 1, .building = 0, .tech = tech}); };
	run(world, {research(first + 2)}, 3);
	CHECK(world.get_players()[1].research.empty());
	// the second one needs the first one, which can't be done twice
	run(world, {research(first + 1), research(first), research(first)}, 60);
	CHECK(get_amount(world, Resource::Food) == 900);
	CHECK(world.get_players()[1].research == std::set<uint32_t>{0});
	CHECK(world.get_players()[1].epoch == 1);
	const uint32_t population = world.get_max_population(1);
	const Fixed speed = world.get_type(world.get_entities()[unit]).speed;
	run(world, {research(first), research(first + 1)}, 30);
	CHECK(get_amount(world, Resource::Food) == 800);
	CHECK(world.get_entities()[unit].hit_points == 30);
	CHECK(world.get_type(world.get_entities()[unit]).speed == speed + Fixed::from_ratio(1, 20));
	CHECK(world.get_max_population(1) == population + 5);
	// twice as fast
	const std::vector<Command> chop{sim::InteractCommand{.player = 1, .entities = {unit}, .target = 1}};
	// before its hands are full
	run(world, chop, 70);
	run(usual_world, chop, 70);
	CHECK(world.get_entities()[unit].carried_amount >= 2 * usual_world.get_entities()[unit].carried_amount);
	CHECK(usual_world.get_entities()[unit].carried_amount > 0);
}

TEST_CASE("who starts in a later epoch has done the research up to that one")
{
	sim::Setup setup = make_town();
	sim::Research research;
	research.types[worker] = {.hit_points = 50};
	setup.rules.research = {research, research, research};
	setup.rules.techs.push_back({.first_epoch = 0, .last_epoch = 9, .producers = {center}, .research = 0});
	setup.rules.techs.push_back({.first_epoch = 1, .last_epoch = 9, .producers = {center}, .research = 1});
	setup.rules.techs.push_back({.first_epoch = 2, .last_epoch = 9, .producers = {center}, .research = 2});
	setup.players[1].epoch = 1;
	const EntityId unit = add_entity(setup, worker, at(14, 10));
	const World world(setup);
	CHECK(world.get_players()[1].research == std::set<uint32_t>{0, 1});
	CHECK(world.get_entities()[unit].hit_points == 40);
}

TEST_CASE("special resources are only needed in the epochs of what costs them")
{
	sim::Rules rules;
	rules.techs.push_back({.type = 0, .costs = {0, 0, 0, 0, 0, 10}, .first_epoch = 2, .last_epoch = 4});
	constexpr std::size_t tin = std::size_t(sim::Resource::Tin);
	CHECK(rules.is_needed(std::size_t(sim::Resource::Iron), 0));
	CHECK(!rules.is_needed(tin, 3));
	rules.resource_count = sim::resource_count;
	CHECK(rules.is_needed(std::size_t(sim::Resource::Gold), 0));
	CHECK(!rules.is_needed(std::size_t(sim::Resource::Iron), 3));
	CHECK(!rules.is_needed(tin, 1));
	CHECK(rules.is_needed(tin, 2));
	CHECK(rules.is_needed(tin, 4));
	CHECK(!rules.is_needed(tin, 5));
}
