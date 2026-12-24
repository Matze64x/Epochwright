#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "sim/test_map.hpp"
#include "sim/world.hpp"

using sim::EntityId;
using sim::World;
using Check = sim::World::TerritoryCheck;

namespace
{
constexpr uint32_t worker = 4;
constexpr uint32_t center = 5;
constexpr uint32_t house = 6;
constexpr uint32_t dock = 7;

// Two territories next to each other, and a strip at the upper end that belongs to none. Each player has a center in one of them.
sim::Setup make_game()
{
	sim::Setup setup = make_empty_setup(20);
	sim::EntityType citizen = walker_type;
	citizen.is_worker = true;
	citizen.hit_points = 50;
	setup.rules.types.push_back(citizen);
	setup.rules.types.push_back({.size = 2, .is_obstacle = true, .hit_points = 500, .is_building = true, .claims_territory = true});
	setup.rules.types.push_back({.size = 2, .is_obstacle = true, .hit_points = 500, .is_building = true});
	setup.rules.types.push_back({.medium = sim::Medium::Water, .size = 2, .is_obstacle = true, .hit_points = 500, .is_building = true});
	for (const uint32_t type : {center, house}) setup.rules.techs.push_back({.type = type, .costs = {}, .ticks = 20, .first_epoch = 0, .last_epoch = 9, .producers = {worker}});
	for (uint32_t y = 0; y < 20; y++)
	{
		for (uint32_t x = 0; x < 20; x++) setup.territories.push_back(y >= 18 ? sim::no_territory : x < 10 ? 0 : 1);
	}
	setup.players = {{}, {.team = 1}, {.team = 2}, {.team = 1}};
	return setup;
}

sim::Vec2 corner(int64_t x, int64_t y)
{
	return {sim::Fixed::from_int(x), sim::Fixed::from_int(y)};
}
} // namespace

TEST_CASE("players only build in the territories of their team")
{
	sim::Setup setup = make_game();
	add_entity(setup, center, corner(5, 5), 1);
	const World world(setup);
	CHECK(std::vector(world.get_territory_owners().begin(), world.get_territory_owners().end()) == std::vector<sim::PlayerId>{1, 0});
	const std::vector<sim::EntityType>& types = setup.rules.types;
	for (const sim::PlayerId player : {sim::PlayerId(1), sim::PlayerId(3)}) CHECK(world.check_territory(player, types[house], corner(8, 8)) == Check::Allowed);
	CHECK(world.check_territory(2, types[house], corner(8, 8)) == Check::Foreign);
	CHECK(world.check_territory(1, types[house], corner(15, 8)) == Check::Unclaimed);
	CHECK(world.check_territory(1, types[house], corner(8, 19)) == Check::Unclaimable);
	CHECK(world.check_territory(1, types[center], corner(8, 8)) == Check::Claimed);
	CHECK(world.check_territory(2, types[center], corner(15, 8)) == Check::Allowed);
	CHECK(world.check_territory(2, types[center], corner(15, 19)) == Check::Unclaimable);
	CHECK(world.check_territory(2, types[dock], corner(15, 8)) == Check::Allowed);
	CHECK(world.check_territory(2, types[dock], corner(8, 8)) == Check::Foreign);
}

TEST_CASE("a finished center claims its territory until it is gone")
{
	sim::Setup setup = make_game();
	add_entity(setup, center, corner(5, 5), 1);
	const EntityId own_worker = add_entity(setup, worker, at(12, 5), 1);
	const EntityId enemy = add_entity(setup, worker, at(12, 12), 2);
	World world(setup);
	const auto build = [&](sim::PlayerId player, EntityId entity, uint32_t tech, sim::Vec2 position) { world.tick(std::vector<sim::Command>{sim::BuildCommand{.player = player, .entities = {entity}, .tech = tech, .position = position}}); };
	const auto count_buildings = [&] { return std::ranges::count_if(world.get_entities(), [&](const sim::Entity& entity) { return entity.is_alive && world.get_type(entity).is_building; }); };
	build(1, own_worker, 1, corner(15, 5));
	CHECK(count_buildings() == 1);
	build(1, own_worker, 0, corner(15, 5));
	CHECK(count_buildings() == 2);
	CHECK(world.get_territory_owners()[1] == 0);
	// somebody else is faster
	build(2, enemy, 0, corner(15, 12));
	CHECK(count_buildings() == 2);
	for (int i = 0; i < 400; i++) world.tick({});
	CHECK(world.get_territory_owners()[1] == 1);
	build(1, own_worker, 1, corner(15, 9));
	CHECK(count_buildings() == 3);
}

TEST_CASE("territories let more people live in a town")
{
	sim::Setup setup = make_game();
	setup.rules.population_per_territory = 25;
	add_entity(setup, center, corner(5, 5), 1);
	CHECK(World(setup).get_max_population(1) == setup.rules.max_population);
	add_entity(setup, center, corner(15, 5), 1);
	CHECK(World(setup).get_max_population(1) == setup.rules.max_population + 25);
	setup.territories.pop_back();
	CHECK_THROWS_AS(World(setup), std::invalid_argument);
}
