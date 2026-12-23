#include <algorithm>
#include <span>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include "sim/world.hpp"
#include "test_map.hpp"

using sim::Command;
using sim::EntityId;
using sim::Fixed;
using sim::World;

namespace
{
constexpr uint32_t raft = 4;
constexpr uint32_t soldier = 5;
constexpr uint32_t helicopter = 6;

// two pieces of land with a sea from x = 8 to 15 between them
sim::Setup make_strait()
{
	sim::Setup setup = make_setup(std::vector<std::string_view>(24, "........~~~~~~~~........"));
	sim::EntityType raft_type = ship_type;
	raft_type.hit_points = 10;
	raft_type.capacity = 3;
	sim::EntityType soldier_type = walker_type;
	soldier_type.hit_points = 50;
	soldier_type.damage = 10;
	soldier_type.attack_range = Fixed::from_int(4);
	soldier_type.ticks_between_attacks = 20;
	soldier_type.sight_range = Fixed::from_int(6);
	soldier_type.population = 1;
	sim::EntityType helicopter_type = plane_type;
	helicopter_type.hit_points = 50;
	helicopter_type.capacity = 3;
	setup.rules.types.insert(setup.rules.types.end(), {raft_type, soldier_type, helicopter_type});
	setup.players = {{}, {.team = 1}, {.team = 2}};
	return setup;
}

void run(World& world, const std::vector<Command>& commands, int tick_count)
{
	world.tick(commands);
	for (int i = 1; i < tick_count; i++) world.tick({});
}

std::ptrdiff_t count_on_map(const World& world, std::span<const EntityId> ids)
{
	return std::ranges::count_if(ids, [&](EntityId id) { return world.get_entities()[id].is_on_map(); });
}
} // namespace

TEST_CASE("a transport takes as many units across the water as fit in")
{
	const uint32_t type = GENERATE(raft, helicopter);
	CAPTURE(type);
	sim::Setup setup = make_strait();
	const EntityId transport = add_entity(setup, type, at(12, 20));
	std::vector<EntityId> units;
	for (int64_t y = 4; y < 8; y++) units.push_back(add_entity(setup, soldier, at(3, y)));
	World world(setup);
	const uint32_t population = world.get_players()[1].population;

	run(world, {sim::InteractCommand{.player = 1, .entities = units, .target = transport}}, 800);
	CHECK(world.get_entities()[transport].passengers.size() == 3);
	for (const EntityId id : world.get_entities()[transport].passengers) CHECK(world.get_entities()[id].carrier == transport);
	CHECK(count_on_map(world, units) == 1);
	CHECK(world.get_players()[1].population == population);
	CHECK(!world.get_players()[1].is_defeated);

	// whoever is inside can't be commanded
	run(world, {sim::MoveCommand{.player = 1, .entities = units, .target = at(1, 1)}}, 1);
	CHECK(count_on_map(world, units) == 1);

	run(world, {sim::UnloadCommand{.player = 1, .entities = {transport}, .target = at(20, 12)}}, 800);
	CHECK(world.get_entities()[transport].passengers.empty());
	CHECK(count_on_map(world, units) == 4);
	CHECK(std::ranges::count_if(units, [&](EntityId id) { return world.get_entities()[id].position.x > Fixed::from_int(18); }) == 3);
}

TEST_CASE("passengers go down with their transport")
{
	sim::Setup setup = make_strait();
	const EntityId transport = add_entity(setup, raft, at(9, 10));
	const std::vector<EntityId> units{add_entity(setup, soldier, at(6, 10)), add_entity(setup, soldier, at(6, 11))};
	const EntityId enemy = add_entity(setup, soldier, at(22, 10), 2);
	World world(setup);
	run(world, {sim::InteractCommand{.player = 1, .entities = units, .target = transport}}, 200);
	REQUIRE(world.get_entities()[transport].passengers.size() == 2);

	run(world, {sim::MoveCommand{.player = 1, .entities = {transport}, .target = at(15, 10)}, sim::InteractCommand{.player = 2, .entities = {enemy}, .target = transport}}, 600);
	CHECK(!world.get_entities()[transport].is_alive);
	for (const EntityId id : units) CHECK(!world.get_entities()[id].is_alive);
	CHECK(world.get_players()[1].population == 0);
	CHECK(world.get_players()[1].is_defeated);
}

TEST_CASE("only what is on the same land can be reached")
{
	sim::Setup setup = make_strait();
	const EntityId unit = add_entity(setup, soldier, at(3, 3));
	const EntityId near = add_entity(setup, obstacle, at(5, 20), 0);
	const EntityId far = add_entity(setup, obstacle, at(20, 3), 0);
	const EntityId plane_id = add_entity(setup, plane, at(3, 3));
	const World world(setup);
	const std::span<const sim::Entity> entities = world.get_entities();
	CHECK(world.can_reach(entities[unit], entities[near]));
	CHECK(!world.can_reach(entities[unit], entities[far]));
	CHECK(world.can_reach(entities[plane_id], entities[far]));
}
