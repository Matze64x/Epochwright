#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "sim/test_map.hpp"
#include "sim/world.hpp"

using sim::Command;
using sim::Fixed;
using sim::World;

namespace
{
constexpr uint32_t trader = 4;
constexpr uint32_t market = 5;
constexpr uint32_t outpost = 6;
constexpr uint32_t center = 7;
constexpr uint32_t spy = 8;
constexpr std::size_t gold = std::size_t(sim::Resource::Gold);

sim::Setup make_setup()
{
	sim::Setup setup = make_empty_setup(40);
	sim::EntityType trader_type = walker_type;
	trader_type.hit_points = 50;
	trader_type.gold_per_trip = 100;
	sim::EntityType spy_type = walker_type;
	spy_type.hit_points = 50;
	spy_type.skills.is_cloaked = true;
	const sim::EntityType market_type{.size = 2, .is_obstacle = true, .hit_points = 100, .is_building = true, .is_market = true};
	const sim::EntityType outpost_type{.size = 1, .is_obstacle = true, .hit_points = 100, .is_building = true, .detection_range = Fixed::from_int(8), .holds_territory = true};
	const sim::EntityType center_type{.size = 2, .is_obstacle = true, .hit_points = 100, .is_building = true, .claims_territory = true};
	for (const sim::EntityType& type : {trader_type, market_type, outpost_type, center_type, spy_type}) setup.rules.types.push_back(type);
	// the third one is an ally of the first one
	setup.players = {{}, {.team = 1}, {.team = 2}, {.team = 1}};
	return setup;
}

void run(World& world, int ticks)
{
	for (int i = 0; i < ticks; i++) world.tick({});
}

uint32_t get_gold(const World& world, sim::PlayerId player)
{
	return world.get_players()[player].resources[gold];
}
} // namespace

TEST_CASE("traders go back and forth between markets on their own")
{
	sim::Setup setup = make_setup();
	add_entity(setup, trader, at(8, 10));
	add_entity(setup, market, at(6, 10));
	SECTION("of their player")
	{
		add_entity(setup, market, at(26, 10));
		World world(setup);
		run(world, 2000);
		// 20 cells for each trip
		CHECK(get_gold(world, 1) >= 80);
		CHECK(get_gold(world, 1) % 20 == 0);
		CHECK(world.get_entities()[0].order == sim::Order::Trade);
		// it goes on with another one, or not at all
		world.tick(std::vector<Command>{sim::DestroyCommand{.player = 1, .entities = {2}}});
		run(world, 200);
		CHECK(world.get_entities()[0].order == sim::Order::Idle);
	}
	SECTION("or of an ally, who gets something as well")
	{
		add_entity(setup, market, at(26, 10), 3);
		World world(setup);
		run(world, 2000);
		CHECK(get_gold(world, 1) >= 80);
		CHECK(get_gold(world, 3) >= 20);
	}
	SECTION("but not of an enemy")
	{
		add_entity(setup, market, at(26, 10), 2);
		World world(setup);
		run(world, 500);
		CHECK(get_gold(world, 1) == 0);
	}
	SECTION("and not between neighbors")
	{
		add_entity(setup, market, at(10, 14));
		World world(setup);
		run(world, 500);
		CHECK(get_gold(world, 1) == 0);
	}
}

TEST_CASE("outposts hold territories and see spies")
{
	sim::Setup setup = make_setup();
	setup.territories.assign(40 * 40, 0);
	for (std::size_t i = 0; i < setup.territories.size(); i++) setup.territories[i] = i % 40 < 20 ? 0 : 1;
	add_entity(setup, outpost, at(30, 10), 2);
	add_entity(setup, spy, at(25, 10));
	add_entity(setup, spy, at(5, 30));
	World world(setup);
	run(world, 100);
	const auto check = [&](sim::PlayerId player, uint32_t type, sim::Vec2 position) { return world.check_territory(player, world.get_rules().types[type], position); };
	using enum World::TerritoryCheck;
	CHECK(check(1, center, at(25, 25)) == Held);
	CHECK(check(2, center, at(25, 25)) == Allowed);
	CHECK(check(1, center, at(10, 25)) == Allowed);
	CHECK(check(1, outpost, at(10, 25)) == Allowed);
	CHECK(check(1, market, at(10, 25)) == Unclaimed);
	CHECK(!world.get_entities()[1].is_hidden);
	CHECK(world.get_entities()[2].is_hidden);
}
