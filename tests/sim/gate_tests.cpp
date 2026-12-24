#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "sim/test_map.hpp"
#include "sim/world.hpp"

using sim::Command;
using sim::EntityId;
using sim::Fixed;
using sim::World;

namespace
{
constexpr uint32_t builder = 4;
constexpr uint32_t wall = 5;
constexpr uint32_t gate = 6;

// a wall across the whole map, which the builder is on one side of
sim::Setup make_wall()
{
	sim::Setup setup = make_empty_setup(30);
	sim::EntityType builder_type = walker_type;
	builder_type.is_worker = true;
	builder_type.hit_points = 50;
	const sim::EntityType wall_type{.size = 1, .is_obstacle = true, .hit_points = 100, .is_building = true, .is_wall = true};
	const sim::EntityType gate_type{.size = 1, .hit_points = 200, .is_building = true, .is_gate = true};
	for (const sim::EntityType& type : {builder_type, wall_type, gate_type}) setup.rules.types.push_back(type);
	setup.rules.techs = {{.type = gate, .costs = {}, .ticks = 20, .first_epoch = 0, .last_epoch = 9, .producers = {builder}}};
	setup.players = {{}, {.team = 1}, {.team = 2}};
	add_entity(setup, builder, at(8, 14));
	for (int64_t y = 0; y < 30; y++) add_entity(setup, wall, at(10, y));
	return setup;
}

void run(World& world, const std::vector<Command>& commands, int ticks)
{
	world.tick(commands);
	for (int i = 1; i < ticks; i++) world.tick({});
}
} // namespace

TEST_CASE("a gate replaces a part of a wall")
{
	World world(make_wall());
	const EntityId first = EntityId(world.get_entities().size());
	run(world, {sim::BuildCommand{.player = 1, .entities = {0}, .tech = 0, .position = at(10, 12)}}, 400);
	REQUIRE(world.get_entities().size() == first + 4);
	for (EntityId part = first; part < first + 4; part++)
	{
		CHECK(world.get_entities()[part].is_alive);
		CHECK(world.get_entities()[part].ticks_to_build == 0);
		CHECK(world.get_entities()[part].hit_points == 200);
		CHECK(world.get_entities()[part].is_gate_tower == (part == first || part == first + 3));
	}
	// the wall that was there
	CHECK(!world.get_entities()[1 + 13].is_alive);
	CHECK(world.get_entities()[1 + 16].is_alive);

	const auto walk = [&](int64_t x) { run(world, {sim::MoveCommand{.player = 1, .entities = {0}, .target = at(x, 14)}}, 300); };
	SECTION("friends get through")
	{
		walk(20);
		CHECK(world.get_entities()[0].position == at(20, 14));
		CHECK(!world.is_gate_open(world.get_entities()[first]));
		walk(11);
		CHECK(world.is_gate_open(world.get_entities()[first]));
	}
	SECTION("unless it is locked")
	{
		world.tick(std::vector<Command>{sim::LockCommand{.player = 1, .entities = {first + 1}, .is_locked = true}});
		walk(20);
		CHECK(world.get_entities()[0].position.x < Fixed::from_int(10));
		CHECK(!world.is_gate_open(world.get_entities()[first]));
		world.tick(std::vector<Command>{sim::LockCommand{.player = 1, .entities = {first}, .is_locked = false}});
		walk(20);
		CHECK(world.get_entities()[0].position == at(20, 14));
	}
	SECTION("its parts are lost together")
	{
		world.tick(std::vector<Command>{sim::DestroyCommand{.player = 1, .entities = {first + 2}}});
		for (EntityId part = first; part < first + 4; part++) CHECK(!world.get_entities()[part].is_alive);
		walk(20);
		CHECK(world.get_entities()[0].position == at(20, 14));
	}
}

TEST_CASE("a gate needs room for all of it")
{
	sim::Setup setup = make_wall();
	add_entity(setup, obstacle, at(14, 12), 0);
	World world(setup);
	const std::size_t count = world.get_entities().size();
	// along the first axis from the wall into the obstacle, and beyond the edge of the map
	run(world, {sim::BuildCommand{.player = 1, .entities = {0}, .tech = 0, .position = at(11, 12), .direction = 1}, sim::BuildCommand{.player = 1, .entities = {0}, .tech = 0, .position = at(5, 28)}}, 2);
	CHECK(world.get_entities().size() == count);
	run(world, {sim::BuildCommand{.player = 1, .entities = {0}, .tech = 0, .position = at(2, 12), .direction = 3}}, 2);
	CHECK(world.get_entities().size() == count + 4);
	CHECK(world.get_entities().back().position == at(5, 15));
}

TEST_CASE("the gates of a map belong together")
{
	sim::Setup setup = make_wall();
	const EntityId first = EntityId(setup.entities.size());
	for (int64_t y = 5; y < 9; y++) add_entity(setup, gate, at(20, y));
	const EntityId single = add_entity(setup, gate, at(25, 20));
	const World world(setup);
	for (EntityId part = first; part < first + 4; part++) CHECK(world.get_entities()[part].gate_group == first);
	CHECK(world.get_entities()[first].is_gate_tower);
	CHECK(!world.get_entities()[first + 1].is_gate_tower);
	CHECK(world.get_entities()[first + 3].is_gate_tower);
	CHECK(world.get_entities()[single].gate_group == single);
	CHECK(!world.get_entities()[single].is_gate_tower);
}

TEST_CASE("a tower can take the place of a wall")
{
	sim::Setup setup = make_wall();
	const uint32_t tower = uint32_t(setup.rules.types.size());
	setup.rules.types.push_back({.size = 1, .is_obstacle = true, .hit_points = 300, .is_building = true, .replaces_walls = true});
	setup.rules.techs.push_back({.type = tower, .costs = {}, .ticks = 20, .first_epoch = 0, .last_epoch = 9, .producers = {builder}});
	World world(setup);
	CHECK(world.can_replace_wall(1, setup.rules.types[tower], at(10, 14)));
	CHECK(!world.can_replace_wall(2, setup.rules.types[tower], at(10, 14)));
	CHECK(!world.can_replace_wall(1, setup.rules.types[tower], at(12, 14)));
	const EntityId id = EntityId(world.get_entities().size());
	run(world, {sim::BuildCommand{.player = 1, .entities = {0}, .tech = 1, .position = at(10, 14)}}, 400);
	REQUIRE(world.get_entities().size() == id + 1);
	CHECK(world.get_entities()[id].hit_points == 300);
	CHECK(!world.get_entities()[1 + 14].is_alive);
	// not in the place of the tower
	run(world, {sim::BuildCommand{.player = 1, .entities = {0}, .tech = 1, .position = at(10, 14)}}, 2);
	CHECK(world.get_entities().size() == id + 1);
}
