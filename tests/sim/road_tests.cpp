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
constexpr uint32_t road = 5;
constexpr uint32_t bridge = 6;
constexpr uint32_t boat = 7;

sim::Setup make_setup()
{
	sim::Setup setup = make_empty_setup(30);
	sim::EntityType builder_type = walker_type;
	builder_type.is_worker = true;
	builder_type.hit_points = 50;
	sim::EntityType boat_type = walker_type;
	boat_type.medium = sim::Medium::Water;
	const sim::EntityType road_type{.size = 1, .hit_points = 100, .is_building = true, .is_road = true};
	const sim::EntityType bridge_type{.size = 1, .hit_points = 200, .is_building = true, .is_bridge = true};
	for (const sim::EntityType& type : {builder_type, road_type, bridge_type, boat_type}) setup.rules.types.push_back(type);
	setup.rules.techs = {{.type = road, .costs = {}, .ticks = 20, .first_epoch = 0, .last_epoch = 9, .producers = {builder}}, {.type = bridge, .costs = {}, .ticks = 20, .first_epoch = 0, .last_epoch = 9, .producers = {builder}}};
	setup.players = {{}, {.team = 1}, {.team = 2}};
	add_entity(setup, builder, at(5, 14));
	return setup;
}

// from the top of the map to its bottom, five cells wide
sim::Setup make_river()
{
	sim::Setup setup = make_setup();
	for (uint32_t y = 0; y < 30; y++)
	{
		for (uint32_t x = 12; x < 17; x++) setup.terrain[y * 30 + x] = sim::Terrain::Water;
	}
	add_entity(setup, boat, at(14, 3));
	return setup;
}

void run(World& world, const std::vector<Command>& commands, int ticks)
{
	world.tick(commands);
	for (int i = 1; i < ticks; i++) world.tick({});
}

int count_ticks_to(World& world, sim::Vec2 target)
{
	world.tick(std::vector<Command>{sim::MoveCommand{.player = 1, .entities = {0}, .target = target}});
	int ticks = 1;
	for (; ticks < 2000 && world.get_entities()[0].is_moving; ticks++) world.tick({});
	return ticks;
}
} // namespace

TEST_CASE("a finished road belongs to the ground")
{
	World world(make_setup());
	const auto build = [](int64_t x) { return sim::BuildCommand{.player = 1, .entities = {0}, .tech = 0, .position = at(x, 14), .is_queued = true}; };
	const uint64_t hash = world.get_hash();
	run(world, {build(7), build(8), build(9)}, 400);
	REQUIRE(world.get_roads().size() == 3);
	for (int64_t x = 7; x <= 9; x++) CHECK(world.get_grid().is_road(world.get_grid().get_index(uint32_t(x), 14)));
	for (EntityId id = 1; id < world.get_entities().size(); id++) CHECK(!world.get_entities()[id].is_alive);
	CHECK(world.get_hash() != hash);
	// not twice
	const std::size_t count = world.get_entities().size();
	run(world, {build(8)}, 1);
	CHECK(world.get_entities().size() == count);
}

TEST_CASE("roads are faster, and worth a detour")
{
	World without(make_setup());
	const int usual_ticks = count_ticks_to(without, at(25, 14));
	sim::Setup setup = make_setup();
	for (uint32_t x = 5; x <= 25; x++) setup.roads.push_back(15 * 30 + x);
	World world(setup);
	world.tick(std::vector<Command>{sim::MoveCommand{.player = 1, .entities = {0}, .target = at(25, 14)}});
	int ticks = 1;
	int ticks_on_road = 0;
	for (; ticks < 2000 && world.get_entities()[0].is_moving; ticks++)
	{
		world.tick({});
		if (world.get_grid().is_road(*world.get_grid().find_cell(world.get_entities()[0].position))) ticks_on_road++;
	}
	CHECK(world.get_entities()[0].position == at(25, 14));
	CHECK(ticks < usual_ticks * 9 / 10);
	CHECK(ticks_on_road > ticks / 2);
}

TEST_CASE("a bridge leads over the water")
{
	World world(make_river());
	const auto has_place = [&](uint32_t direction) { return world.find_bridge(at(14, 14), direction).has_value(); };
	CHECK(has_place(0));
	// along the river
	CHECK(!has_place(4));
	// not on land
	CHECK(!world.find_bridge(at(5, 20), 0));
	run(world, {sim::MoveCommand{.player = 1, .entities = {0}, .target = at(25, 14)}}, 400);
	CHECK(world.get_entities()[0].position.x < Fixed::from_int(12));

	const EntityId id = EntityId(world.get_entities().size());
	run(world, {sim::BuildCommand{.player = 1, .entities = {0}, .tech = 1, .position = at(14, 14), .direction = 0}}, 300);
	REQUIRE(world.get_entities().size() == id + 1);
	REQUIRE(world.get_entities()[id].ticks_to_build == 0);
	run(world, {sim::MoveCommand{.player = 1, .entities = {0}, .target = at(25, 14)}}, 600);
	CHECK(world.get_entities()[0].position == at(25, 14));
	// nothing can be built on it
	CHECK(!world.can_build_at(world.get_rules().types[road], at(14, 14)));

	SECTION("ships pass below it")
	{
		run(world, {sim::MoveCommand{.player = 1, .entities = {1}, .target = at(14, 26)}}, 800);
		CHECK(world.get_entities()[1].position == at(14, 26));
	}
	SECTION("who is on it goes down with it")
	{
		run(world, {sim::MoveCommand{.player = 1, .entities = {0}, .target = at(14, 14)}}, 400);
		REQUIRE(world.get_entities()[0].position == at(14, 14));
		run(world, {sim::DestroyCommand{.player = 1, .entities = {id}}}, 2);
		CHECK(!world.get_entities()[id].is_alive);
		CHECK(!world.get_entities()[0].is_alive);
		CHECK(world.get_grid().get_terrain(world.get_grid().get_index(14, 14)) == sim::Terrain::Water);
	}
	SECTION("the others stay")
	{
		run(world, {sim::DestroyCommand{.player = 1, .entities = {id}}}, 2);
		CHECK(world.get_entities()[0].is_alive);
		run(world, {sim::MoveCommand{.player = 1, .entities = {0}, .target = at(5, 14)}}, 400);
		CHECK(world.get_entities()[0].position.x > Fixed::from_int(16));
	}
}
