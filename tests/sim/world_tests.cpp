#include <algorithm>
#include <random>
#include <stdexcept>

#include <catch2/catch_test_macros.hpp>

#include "sim/test_map.hpp"
#include "sim/world.hpp"

using sim::Command;
using sim::EntityId;
using sim::Fixed;
using sim::MoveCommand;
using sim::Vec2;
using sim::World;

namespace
{
bool is_anyone_moving(const World& world)
{
	return std::ranges::any_of(world.get_entities(), &sim::Entity::is_moving);
}

// until everyone has arrived, or the given number of ticks
void run(World& world, const std::vector<Command>& commands, uint32_t max_tick_count)
{
	world.tick(commands);
	for (uint32_t i = 1; i < max_tick_count && is_anyone_moving(world); i++) world.tick({});
}

Fixed get_distance(const World& world, EntityId id, Vec2 position)
{
	return sim::get_length(world.get_entities()[id].position - position);
}
} // namespace

TEST_CASE("a unit walks to its target")
{
	sim::Setup setup = make_empty_setup(20);
	const EntityId id = add_entity(setup, walker, at(2, 2));
	World world(setup);
	const Vec2 target{Fixed::from_ratio(61, 4), Fixed::from_int(9)};
	run(world, {MoveCommand{.player = 1, .entities = {id}, .target = target}}, 200);
	CHECK(world.get_entities()[id].position == target);
	CHECK(!world.get_entities()[id].is_moving);
	// about 14.4 cells at a tenth of a cell per tick
	CHECK(world.get_tick_count() >= 143);
	CHECK(world.get_tick_count() <= 150);
}

TEST_CASE("a unit walks around obstacles without entering them")
{
	sim::Setup setup = make_setup({
		"..........",
		".########.",
		"........#.",
		"........#.",
		"..####..#.",
		".....#..#.",
		".....#..#.",
		"######..#.",
		"........#.",
		".........."
	});
	const EntityId id = add_entity(setup, walker, at(3, 3));
	World world(setup);
	world.tick(std::vector<Command>{MoveCommand{.player = 1, .entities = {id}, .target = at(9, 5)}});
	for (int i = 0; i < 600 && is_anyone_moving(world); i++)
	{
		world.tick({});
		REQUIRE(world.get_grid().is_free(*world.get_grid().find_cell(world.get_entities()[id].position)));
	}
	CHECK(world.get_entities()[id].position == at(9, 5));
}

TEST_CASE("a target that can't be reached is approached")
{
	sim::Setup setup = make_setup({
		"...~~",
		"...~~",
		"...~~",
		"...~~",
		"...~."
	});
	const EntityId on_land = add_entity(setup, walker, at(0, 0));
	const EntityId on_water = add_entity(setup, ship, at(4, 4));
	const EntityId in_air = add_entity(setup, plane, at(0, 4));
	World world(setup);
	run(world, {
		MoveCommand{.player = 1, .entities = {on_land}, .target = at(4, 0)},
		MoveCommand{.player = 1, .entities = {on_water}, .target = at(0, 2)},
		MoveCommand{.player = 1, .entities = {in_air}, .target = at(4, 0)}
	}, 400);
	CHECK(!is_anyone_moving(world));
	CHECK(world.get_entities()[on_land].position == at(2, 0));
	CHECK(world.get_entities()[on_water].position == at(3, 2));
	CHECK(world.get_entities()[in_air].position == at(4, 0));
}

TEST_CASE("only the owner gives commands, and only to what can move")
{
	sim::Setup setup = make_empty_setup(10);
	const EntityId mine = add_entity(setup, walker, at(1, 1), 1);
	const EntityId other = add_entity(setup, walker, at(3, 1), 2);
	const EntityId tree = add_entity(setup, obstacle, at(5, 1), 1);
	World world(setup);
	world.tick(std::vector<Command>{MoveCommand{.player = 1, .entities = {mine, mine, other, tree, 1000}, .target = at(8, 8)}});
	CHECK(world.get_entities()[mine].is_moving);
	CHECK(!world.get_entities()[other].is_moving);
	CHECK(!world.get_entities()[tree].is_moving);
	world.tick(std::vector<Command>{sim::StopCommand{.player = 2, .entities = {mine}}});
	CHECK(world.get_entities()[mine].is_moving);
	world.tick(std::vector<Command>{sim::StopCommand{.player = 1, .entities = {mine}}});
	CHECK(!world.get_entities()[mine].is_moving);
}

TEST_CASE("a group arrives in formation")
{
	sim::Setup setup = make_empty_setup(60);
	std::vector<EntityId> group;
	for (int i = 0; i < 40; i++) group.push_back(add_entity(setup, walker, at(3 + i % 5, 3 + i / 5)));
	World world(setup);
	run(world, {MoveCommand{.player = 1, .entities = group, .target = at(45, 40)}}, 1500);
	CHECK(!is_anyone_moving(world));
	const Fixed diameter = Fixed::from_ratio(1, 2);
	for (const EntityId id : group)
	{
		CHECK(get_distance(world, id, at(45, 40)) < Fixed::from_int(6));
		for (const EntityId other : group)
		{
			if (other != id) CHECK(get_distance(world, id, world.get_entities()[other].position) > diameter);
		}
	}
}

TEST_CASE("groups get past each other")
{
	sim::Setup setup = make_empty_setup(40);
	std::vector<EntityId> left;
	std::vector<EntityId> right;
	for (int i = 0; i < 20; i++)
	{
		left.push_back(add_entity(setup, walker, at(3 + i / 10, 15 + i % 10), 1));
		right.push_back(add_entity(setup, walker, at(35 + i / 10, 15 + i % 10), 2));
	}
	World world(setup);
	run(world, {MoveCommand{.player = 1, .entities = left, .target = at(35, 20)}, MoveCommand{.player = 2, .entities = right, .target = at(4, 20)}}, 1500);
	CHECK(!is_anyone_moving(world));
	for (const EntityId id : left) CHECK(get_distance(world, id, at(35, 20)) < Fixed::from_int(7));
	for (const EntityId id : right) CHECK(get_distance(world, id, at(4, 20)) < Fixed::from_int(7));
}

TEST_CASE("a thousand units cross a large map")
{
	constexpr uint32_t size = 280;
	sim::Setup setup = make_empty_setup(size);
	std::mt19937 random(1);
	for (int i = 0; i < 9000; i++)
	{
		const uint32_t x = random() % size;
		const uint32_t y = random() % size;
		if (x + y > 90 && x + y < 2 * size - 90) add_entity(setup, obstacle, at(x, y), 0);
	}
	std::vector<EntityId> group;
	for (int i = 0; i < 1000; i++) group.push_back(add_entity(setup, walker, at(2 + i % 32, 2 + i / 32)));
	World world(setup);
	run(world, {MoveCommand{.player = 1, .entities = group, .target = at(size - 25, size - 25)}}, 6000);
	const auto arrived = std::ranges::count_if(group, [&](EntityId id) { return get_distance(world, id, at(size - 25, size - 25)) < Fixed::from_int(30); });
	CHECK(arrived == 1000);
	CHECK(!is_anyone_moving(world));
}

TEST_CASE("an invalid setup is rejected")
{
	sim::Setup setup = make_empty_setup(4);
	setup.terrain.pop_back();
	CHECK_THROWS_AS(World(setup), std::invalid_argument);
	setup = make_empty_setup(4);
	add_entity(setup, 9, at(1, 1));
	CHECK_THROWS_AS(World(setup), std::invalid_argument);
	setup = make_empty_setup(4);
	add_entity(setup, walker, at(4, 1));
	CHECK_THROWS_AS(World(setup), std::invalid_argument);
}

TEST_CASE("the way of a unit leads around obstacles to its destination")
{
	sim::Setup setup = make_setup({
		"..........",
		".########.",
		"........#.",
		"........#.",
		"..####..#.",
		".....#..#.",
		".....#..#.",
		"######..#.",
		"........#.",
		".........."
	});
	const EntityId id = add_entity(setup, walker, at(3, 3));
	World world(setup);
	CHECK(world.get_way(world.get_entities()[id]).empty());
	world.tick(std::vector<Command>{MoveCommand{.player = 1, .entities = {id}, .target = at(9, 5)}});
	std::vector<Vec2> way = world.get_way(world.get_entities()[id]);
	REQUIRE(way.size() >= 3);
	CHECK(way.back() == at(9, 5));
	way.insert(way.begin(), world.get_entities()[id].position);
	for (std::size_t i = 1; i < way.size(); i++) CHECK(world.get_grid().has_free_line(way[i - 1], way[i], walker_type.radius, sim::Terrain::Land));
	// the unit goes along it
	for (std::size_t i = 1; i < way.size(); i++)
	{
		for (int tick = 0; tick < 200 && get_distance(world, id, way[i]) > Fixed::from_ratio(1, 2); tick++) world.tick({});
		CHECK(get_distance(world, id, way[i]) <= Fixed::from_ratio(1, 2));
	}
}
