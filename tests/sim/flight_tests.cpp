#include <algorithm>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "sim/test_map.hpp"
#include "sim/world.hpp"

using sim::Command;
using sim::Entity;
using sim::EntityId;
using sim::Fixed;
using sim::FlightPhase;
using sim::Order;
using sim::World;

namespace
{
constexpr uint32_t fighter = 4;
constexpr uint32_t bomber = 5;
constexpr uint32_t airport = 6;
constexpr uint32_t house = 7;
constexpr uint32_t carrier = 8;

constexpr uint32_t train_fighter = 0;

sim::Setup make_airfield(sim::Setup setup = make_empty_setup(60))
{
	sim::EntityType fighter_type = plane_type;
	fighter_type.speed = Fixed::from_ratio(1, 20);
	fighter_type.turn_rate = Fixed::from_ratio(44, 1000);
	fighter_type.hit_points = 100;
	fighter_type.damage = 10;
	fighter_type.attack_range = Fixed::from_int(6);
	fighter_type.ticks_between_attacks = 10;
	fighter_type.sight_range = Fixed::from_int(7);
	fighter_type.population = 1;
	fighter_type.is_plane = true;
	fighter_type.flight_ticks = 115 * 20;
	sim::EntityType bomber_type = fighter_type;
	bomber_type.turn_rate = Fixed::from_ratio(17, 1000);
	bomber_type.damage = 40;
	bomber_type.ammunition = 4;
	bomber_type.ticks_to_rearm = 20;
	bomber_type.splash_radius = Fixed::from_int(1);
	const sim::EntityType airport_type{.size = 2, .is_obstacle = true, .runway_length = 6, .hit_points = 500, .hangar_capacity = 2, .is_building = true};
	const sim::EntityType house_type{.size = 2, .is_obstacle = true, .hit_points = 600, .is_building = true};
	sim::EntityType carrier_type = ship_type;
	carrier_type.hit_points = 500;
	carrier_type.hangar_capacity = 2;
	for (const sim::EntityType& type : {fighter_type, bomber_type, airport_type, house_type, carrier_type}) setup.rules.types.push_back(type);
	for (auto& row : setup.rules.weapon_percentages) row.fill(100);
	setup.rules.techs = {{.type = fighter, .costs = {}, .ticks = 5, .first_epoch = 0, .last_epoch = 9, .producers = {airport, carrier}}};
	setup.players = {{}, {.team = 1}, {.team = 2}};
	return setup;
}

void run(World& world, const std::vector<Command>& commands, int ticks)
{
	world.tick(commands);
	for (int i = 1; i < ticks; i++) world.tick({});
}

// whether it happens within that many ticks
bool wait_for(World& world, int max_ticks, const auto& condition)
{
	for (int i = 0; i < max_ticks; i++)
	{
		if (condition()) return true;
		world.tick({});
	}
	return condition();
}

const Entity& get(const World& world, EntityId id)
{
	return world.get_entities()[id];
}
} // namespace

TEST_CASE("a new plane is in the hangar and leaves along the runway")
{
	sim::Setup setup = make_airfield();
	const EntityId base = add_entity(setup, airport, {Fixed::from_int(30), Fixed::from_int(20)});
	World world(setup);
	run(world, {sim::TrainCommand{.player = 1, .building = base, .tech = train_fighter}}, 6);
	const EntityId aircraft = base + 1;
	REQUIRE(world.get_entities().size() == 2);
	CHECK(world.is_in_hangar(get(world, aircraft)));
	CHECK(get(world, base).passengers == std::vector<EntityId>{aircraft});
	CHECK(world.get_players()[1].population == 1);
	run(world, {}, 100);
	CHECK(world.is_in_hangar(get(world, aircraft)));

	run(world, {sim::MoveCommand{.player = 1, .entities = {aircraft}, .target = at(10, 40)}}, 5);
	CHECK(!world.is_in_hangar(get(world, aircraft)));
	CHECK(get(world, aircraft).flight_phase == FlightPhase::TakingOff);
	// it rolls first
	run(world, {}, 60);
	CHECK(get(world, aircraft).altitude == Fixed());
	CHECK(get(world, aircraft).position.x == Fixed::from_int(30));
	CHECK(get(world, aircraft).position.y > Fixed::from_int(21));
	REQUIRE(wait_for(world, 300, [&] { return get(world, aircraft).flight_phase == FlightPhase::Flying; }));
	CHECK(get(world, aircraft).altitude == Fixed::from_int(1));
	// not longer than the runway
	CHECK(get(world, aircraft).position.y <= Fixed::from_int(28));
}

TEST_CASE("planes never stop, and come home when their fuel runs out")
{
	sim::Setup setup = make_airfield();
	const EntityId base = add_entity(setup, airport, {Fixed::from_int(30), Fixed::from_int(20)});
	World world(setup);
	run(world, {sim::TrainCommand{.player = 1, .building = base, .tech = train_fighter}}, 6);
	const EntityId aircraft = base + 1;
	run(world, {sim::MoveCommand{.player = 1, .entities = {aircraft}, .target = at(20, 40)}}, 700);
	// around its destination
	Fixed longest;
	for (int i = 0; i < 600; i++)
	{
		const sim::Vec2 before = get(world, aircraft).position;
		world.tick({});
		CHECK(sim::get_length(get(world, aircraft).position - before) > Fixed::from_ratio(1, 25));
		longest = std::max(longest, sim::get_length(get(world, aircraft).position - at(20, 40)));
	}
	CHECK(longest < Fixed::from_int(7));
	REQUIRE(wait_for(world, 2500, [&] { return world.is_in_hangar(get(world, aircraft)); }));
	CHECK(get(world, aircraft).altitude == Fixed());
	// and stays there
	run(world, {}, 400);
	CHECK(world.is_in_hangar(get(world, aircraft)));
	CHECK(get(world, aircraft).order == Order::Idle);
	CHECK(get(world, aircraft).flight_ticks_left == 115 * 20);
}

TEST_CASE("a plane that is stopped lands")
{
	sim::Setup setup = make_airfield();
	const EntityId base = add_entity(setup, airport, {Fixed::from_int(30), Fixed::from_int(20)});
	const EntityId aircraft = add_entity(setup, bomber, at(50, 10));
	add_entity(setup, house, {Fixed::from_int(5), Fixed::from_int(5)}, 2);
	World world(setup);
	REQUIRE(wait_for(world, 1500, [&] { return get(world, aircraft).flight_phase == FlightPhase::Landing; }));
	// from the end of the runway
	CHECK(get(world, aircraft).position.y > Fixed::from_int(28));
	REQUIRE(wait_for(world, 600, [&] { return world.is_in_hangar(get(world, aircraft)); }));
	CHECK(get(world, base).passengers == std::vector<EntityId>{aircraft});
}

TEST_CASE("bombers fly over their target, and get new bombs until it is gone")
{
	sim::Setup setup = make_airfield();
	add_entity(setup, airport, {Fixed::from_int(30), Fixed::from_int(20)});
	const EntityId aircraft = add_entity(setup, bomber, at(30, 30));
	const EntityId target = add_entity(setup, house, {Fixed::from_int(30), Fixed::from_int(45)}, 2);
	World world(setup);
	run(world, {sim::InteractCommand{.player = 1, .entities = {aircraft}, .target = target}}, 1);
	REQUIRE(wait_for(world, 2000, [&] { return get(world, aircraft).attacks_left == 0; }));
	// the last ones are still falling
	CHECK(get(world, target).hit_points > 600 - 4 * 40);
	run(world, {}, 20);
	CHECK(get(world, target).hit_points == 600 - 4 * 40);
	REQUIRE(wait_for(world, 2000, [&] { return world.is_in_hangar(get(world, aircraft)); }));
	CHECK(get(world, aircraft).order == Order::Attack);
	REQUIRE(wait_for(world, 12000, [&] { return !get(world, target).is_alive; }));
	REQUIRE(wait_for(world, 3000, [&] { return world.is_in_hangar(get(world, aircraft)); }));
	run(world, {}, 200);
	CHECK(get(world, aircraft).attacks_left == 4);
	CHECK(world.is_in_hangar(get(world, aircraft)));
}

TEST_CASE("bombs fall in a line over the target")
{
	sim::Setup setup = make_airfield();
	const EntityId aircraft = add_entity(setup, bomber, at(10, 30));
	const EntityId target = add_entity(setup, house, {Fixed::from_int(30), Fixed::from_int(30)}, 2);
	World world(setup);
	run(world, {sim::InteractCommand{.player = 1, .entities = {aircraft}, .target = target}}, 1);
	std::vector<sim::Vec2> places;
	for (int i = 0; i < 2000 && places.size() < 4; i++)
	{
		world.tick({});
		for (const sim::Shot& shot : world.get_shots())
		{
			if (shot.ticks_left != shot.total_ticks) continue;
			REQUIRE(shot.start);
			// ahead of the plane, which flies on while it falls
			CHECK(sim::get_length(shot.target_position - *shot.start) < Fixed::from_int(1));
			CHECK(sim::get_length(shot.target_position - get(world, target).position) <= Fixed::from_ratio(11, 10));
			places.push_back(shot.target_position);
		}
	}
	REQUIRE(places.size() == 4);
	for (std::size_t i = 1; i < places.size(); i++)
	{
		CHECK(places[i].x > places[i - 1].x);
		CHECK(sim::get_length(places[i] - places[i - 1]) < Fixed::from_int(1));
	}
}

TEST_CASE("planes use the runway of an airport that was turned")
{
	for (uint32_t direction = 0; direction < World::building_direction_count; direction++)
	{
		sim::Setup setup = make_airfield();
		const EntityId base = add_entity(setup, airport, {Fixed::from_int(30), Fixed::from_int(30)});
		const sim::Vec2 runway = World::get_building_facing(direction);
		setup.entities[base].facing = runway;
		World world(setup);
		// nothing else can be on it, whichever way it goes
		const sim::Vec2 middle = get(world, base).position + runway * Fixed::from_int(4);
		CHECK(!world.can_build_at(setup.rules.types[house], middle));
		CHECK(world.can_build_at(setup.rules.types[house], get(world, base).position - runway * Fixed::from_int(4)));
		run(world, {sim::TrainCommand{.player = 1, .building = base, .tech = train_fighter}}, 6);
		const EntityId aircraft = base + 1;
		run(world, {sim::MoveCommand{.player = 1, .entities = {aircraft}, .target = at(10, 40)}}, 60);
		CHECK(sim::dot(get(world, aircraft).facing, runway) == Fixed::from_int(1));
		CHECK(sim::dot(get(world, aircraft).position - get(world, base).position, runway) > Fixed());
		REQUIRE(wait_for(world, 300, [&] { return get(world, aircraft).flight_phase == FlightPhase::Flying; }));
		world.tick(std::vector<Command>{sim::StopCommand{.player = 1, .entities = {aircraft}}});
		REQUIRE(wait_for(world, 3000, [&] { return get(world, aircraft).flight_phase == FlightPhase::Landing; }));
		CHECK(sim::dot(get(world, aircraft).position - get(world, base).position, runway) > Fixed::from_int(7));
		REQUIRE(wait_for(world, 800, [&] { return world.is_in_hangar(get(world, aircraft)); }));
	}
}

TEST_CASE("the flight path of a plane is what it really flies")
{
	sim::Setup setup = make_airfield();
	const EntityId aircraft = add_entity(setup, bomber, at(30, 30));
	const EntityId target = add_entity(setup, house, {Fixed::from_int(28), Fixed::from_int(26)}, 2);
	World world(setup);
	CHECK(world.get_flight_path(get(world, aircraft)).empty());
	// it is close and not ahead, so the plane has to fly a curve
	run(world, {sim::InteractCommand{.player = 1, .entities = {aircraft}, .target = target}}, 1);
	const std::vector<sim::Vec2> path = world.get_flight_path(get(world, aircraft));
	REQUIRE(path.size() > 20);
	CHECK(path.back() == get(world, target).position);
	world.tick({});
	for (std::size_t i = 0; i + 2 < path.size(); i++)
	{
		REQUIRE(get(world, aircraft).position == path[i]);
		for (int j = 0; j < 4; j++) world.tick({});
	}
}

TEST_CASE("fighters shoot down what comes close to where they are sent")
{
	sim::Setup setup = make_airfield();
	const EntityId aircraft = add_entity(setup, fighter, at(10, 10));
	const EntityId enemy = add_entity(setup, bomber, at(30, 30), 2);
	// nothing keeps it from bombing planes here
	setup.rules.types[bomber].damage = 0;
	World world(setup);
	run(world, {sim::MoveCommand{.player = 1, .entities = {aircraft}, .target = at(30, 28)}}, 1);
	CHECK(wait_for(world, 2500, [&] { return !get(world, enemy).is_alive; }));
	CHECK(get(world, aircraft).hit_points == 100);
}

TEST_CASE("a full hangar trains no more planes, and those inside go down with it")
{
	sim::Setup setup = make_airfield();
	const EntityId base = add_entity(setup, airport, {Fixed::from_int(30), Fixed::from_int(20)});
	World world(setup);
	const sim::TrainCommand train{.player = 1, .building = base, .tech = train_fighter};
	run(world, {train, train, train}, 60);
	CHECK(get(world, base).passengers.size() == 2);
	CHECK(get(world, base).queue.size() == 1);
	// one leaves, so there is room
	run(world, {sim::MoveCommand{.player = 1, .entities = {base + 1}, .target = at(10, 40)}}, 60);
	CHECK(get(world, base).passengers.size() == 2);
	CHECK(get(world, base).queue.empty());
	run(world, {sim::CheatCommand{.player = 1, .cheat = sim::Cheat::Defeat, .target = 1}}, 2);
	CHECK(std::ranges::none_of(world.get_entities(), &Entity::is_alive));
}

TEST_CASE("destroyed planes leave their places in the hangar to others")
{
	sim::Setup setup = make_airfield();
	const EntityId base = add_entity(setup, airport, {Fixed::from_int(30), Fixed::from_int(20)});
	World world(setup);
	const sim::TrainCommand train{.player = 1, .building = base, .tech = train_fighter};
	run(world, {train, train}, 60);
	REQUIRE(get(world, base).passengers.size() == 2);
	run(world, {sim::DestroyCommand{.player = 1, .entities = get(world, base).passengers}}, 2);
	CHECK(get(world, base).passengers.empty());
	run(world, {train}, 60);
	CHECK(get(world, base).passengers.size() == 1);
}

TEST_CASE("aircraft carriers have a hangar as well")
{
	sim::Setup setup = make_airfield(make_setup(std::vector<std::string_view>(40, "~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~")));
	const EntityId base = add_entity(setup, carrier, at(10, 10));
	World world(setup);
	run(world, {sim::TrainCommand{.player = 1, .building = base, .tech = train_fighter}}, 10);
	const EntityId aircraft = base + 1;
	REQUIRE(world.get_entities().size() == 2);
	CHECK(world.is_in_hangar(get(world, aircraft)));
	run(world, {sim::MoveCommand{.player = 1, .entities = {aircraft}, .target = at(25, 25)}, sim::MoveCommand{.player = 1, .entities = {base}, .target = at(20, 10)}}, 400);
	CHECK(!world.is_in_hangar(get(world, aircraft)));
	run(world, {sim::InteractCommand{.player = 1, .entities = {aircraft}, .target = base}}, 1);
	REQUIRE(wait_for(world, 1500, [&] { return world.is_in_hangar(get(world, aircraft)); }));
	// it goes with the ship
	run(world, {sim::MoveCommand{.player = 1, .entities = {base}, .target = at(30, 30)}}, 400);
	CHECK(get(world, aircraft).position == get(world, base).position);
}

TEST_CASE("a plane uses all of its fuel, and crashes without a hangar")
{
	sim::Setup setup = make_airfield();
	setup.rules.types[fighter].flight_ticks = 300;
	const EntityId aircraft = add_entity(setup, fighter, at(50, 50));
	const std::vector<Command> move{sim::MoveCommand{.player = 1, .entities = {aircraft}, .target = at(50, 40)}};
	SECTION("it has one")
	{
		add_entity(setup, airport, {Fixed::from_int(5), Fixed::from_int(5)});
		World world(setup);
		run(world, move, 295);
		CHECK(!get(world, aircraft).is_going_home);
		// much farther than its fuel lasts
		REQUIRE(wait_for(world, 3000, [&] { return world.is_in_hangar(get(world, aircraft)); }));
	}
	SECTION("it has none")
	{
		World world(setup);
		run(world, move, 295);
		CHECK(get(world, aircraft).is_alive);
		run(world, {}, 20);
		CHECK(!get(world, aircraft).is_alive);
	}
}

TEST_CASE("aircraft don't push each other away in flight")
{
	sim::Setup setup = make_empty_setup(60);
	const uint32_t helicopter = uint32_t(setup.rules.types.size());
	setup.rules.types.push_back({.medium = sim::Medium::Air, .speed = sim::Fixed::from_ratio(1, 5), .turn_rate = sim::Fixed::from_int(4), .radius = sim::Fixed::from_int(1), .hit_points = 100});
	const EntityId first = add_entity(setup, helicopter, at(10, 30));
	const EntityId second = add_entity(setup, helicopter, at(50, 30));
	World world(setup);
	world.tick({{sim::MoveCommand{.player = 1, .entities = {first}, .target = at(50, 30)}, sim::MoveCommand{.player = 1, .entities = {second}, .target = at(10, 30)}}});
	bool is_straight = true;
	for (int i = 0; i < 150; i++)
	{
		world.tick({});
		is_straight = is_straight && world.get_entities()[first].position.y == at(0, 30).y && world.get_entities()[second].position.y == at(0, 30).y;
	}
	CHECK(is_straight);
	// they have passed each other
	CHECK(world.get_entities()[first].position.x > world.get_entities()[second].position.x);
}

TEST_CASE("the shown path of a plane in its hangar is the one that it flies")
{
	sim::Setup setup = make_airfield();
	const EntityId base = add_entity(setup, airport, {Fixed::from_int(30), Fixed::from_int(20)});
	World world(setup);
	run(world, {sim::TrainCommand{.player = 1, .building = base, .tech = train_fighter}}, 6);
	const EntityId aircraft = base + 1;
	CHECK(world.get_flight_path(get(world, aircraft)).empty());
	world.tick({{sim::MoveCommand{.player = 1, .entities = {aircraft}, .target = at(10, 40)}}});
	// it is still inside, as the building was updated already or has to wait
	sim::Entity waiting = get(world, aircraft);
	waiting.carrier = base;
	const std::vector<sim::Vec2> path = world.get_flight_path(waiting);
	REQUIRE(path.size() > 10);
	CHECK(path.back() == at(10, 40));
	Fixed largest;
	for (int i = 0; i < 2000 && sim::get_length(get(world, aircraft).position - at(10, 40)) > Fixed::from_int(2); i++)
	{
		world.tick({});
		Fixed closest = Fixed::from_int(100);
		for (const sim::Vec2 point : path) closest = std::min(closest, sim::get_length(point - get(world, aircraft).position));
		largest = std::max(largest, closest);
	}
	CHECK(largest < Fixed::from_int(1));
}
