#include <algorithm>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "sim/test_map.hpp"
#include "sim/world.hpp"

using sim::Command;
using sim::Entity;
using sim::Fixed;
using sim::Order;
using sim::Power;
using sim::PowerCommand;
using sim::World;

namespace
{
constexpr uint32_t second = uint32_t(sim::ticks_per_second);

struct Types
{
	uint32_t prophet;
	uint32_t soldier;
	uint32_t building;
	uint32_t temple;
	uint32_t ship;
};

// a prophet with one power, which needs 60 of its 100 points
sim::Setup make_game(Types& types, Power power)
{
	sim::Setup setup = make_empty_setup(40);
	const auto add = [&](const sim::EntityType& type)
	{
		setup.rules.types.push_back(type);
		return uint32_t(setup.rules.types.size() - 1);
	};
	sim::EntityType prophet = walker_type;
	prophet.hit_points = 100;
	prophet.powers = {0};
	prophet.max_energy = 100;
	prophet.energy_per_tick = 50;
	types.prophet = add(prophet);
	sim::EntityType soldier = walker_type;
	soldier.hit_points = 100;
	types.soldier = add(soldier);
	types.building = add({.size = 2, .is_obstacle = true, .hit_points = 1000, .is_building = true});
	types.temple = add({.size = 2, .is_obstacle = true, .hit_points = 1000, .is_building = true, .auras = {{.kind = sim::Aura::Kind::Sanctuary, .range = Fixed::from_int(5)}}});
	sim::EntityType boat = walker_type;
	boat.medium = sim::Medium::Water;
	boat.hit_points = 100;
	types.ship = add(boat);
	for (auto& row : setup.rules.weapon_percentages) row.fill(100);
	power.energy = 60;
	if (power.range == Fixed()) power.range = Fixed::from_int(6);
	setup.rules.powers = {power};
	setup.players = {{}, {.team = 1}, {.team = 2}};
	return setup;
}

void run(World& world, const std::vector<Command>& commands, uint32_t ticks)
{
	world.tick(commands);
	for (uint32_t i = 1; i < ticks; i++) world.tick({});
}

uint32_t get_hit_points(const World& world, std::size_t id)
{
	return world.get_entities()[id].hit_points;
}
} // namespace

TEST_CASE("an earthquake hurts the buildings of enemies for a while, and needs energy")
{
	Types types{};
	sim::Setup setup = make_game(types, {.kind = Power::Kind::Earthquake, .radius = Fixed::from_int(3), .ticks = 5 * second, .interval = second, .damage = 30, .victims = {}});
	setup.rules.powers[0].victims.assign(setup.rules.types.size(), false);
	setup.rules.powers[0].victims[types.building] = true;
	setup.entities = {{.type = types.prophet, .player = 1, .position = at(10, 10)}, {.type = types.building, .player = 2, .position = at(14, 10)}, {.type = types.soldier, .player = 2, .position = at(14, 12)}, {.type = types.building, .player = 1, .position = at(14, 7)}};
	World world(setup);
	run(world, {PowerCommand{.player = 1, .entities = {0}, .power = 0, .target = at(14, 10)}}, 2);
	REQUIRE(world.get_disasters().size() == 1);
	CHECK_FALSE(world.can_use_power(world.get_entities()[0], 0));
	run(world, {}, 6 * second);
	CHECK(world.get_disasters().empty());
	CHECK(get_hit_points(world, 1) == 850);
	CHECK(get_hit_points(world, 2) == 100);
	CHECK(get_hit_points(world, 3) == 1000);
	// what is missing comes back
	run(world, {}, 20 * second);
	CHECK(world.can_use_power(world.get_entities()[0], 0));
}

TEST_CASE("whoever uses a power goes there first")
{
	Types types{};
	sim::Setup setup = make_game(types, {.kind = Power::Kind::Malaria, .radius = Fixed::from_int(2), .ticks = 3 * second, .interval = second, .damage = 10});
	setup.entities = {{.type = types.prophet, .player = 1, .position = at(5, 10)}, {.type = types.prophet, .player = 1, .position = at(3, 10)}, {.type = types.soldier, .player = 2, .position = at(20, 10)}};
	World world(setup);
	const PowerCommand command{.player = 1, .entities = {0, 1}, .power = 0, .target = at(20, 10)};
	run(world, {command}, 2);
	// only the closest one
	CHECK(world.get_entities()[0].order == Order::UsePower);
	CHECK(world.get_entities()[1].order == Order::Idle);
	CHECK(world.get_disasters().empty());
	for (int i = 0; i < 4000 && world.get_disasters().empty(); i++) world.tick({});
	REQUIRE(world.get_disasters().size() == 1);
	CHECK(sim::get_length(world.get_entities()[0].position - at(20, 10)) <= Fixed::from_int(6));
	run(world, {}, 4 * second);
	CHECK(get_hit_points(world, 2) == 70);
	SECTION("others can't order it")
	{
		run(world, {PowerCommand{.player = 2, .entities = {1}, .power = 0, .target = at(4, 10)}, PowerCommand{.player = 1, .entities = {1, 99}, .power = 7, .target = at(4, 10)}}, 2);
		CHECK(world.get_disasters().empty());
	}
}

TEST_CASE("a plague goes from one to another")
{
	Types types{};
	sim::Setup setup = make_game(types, {.kind = Power::Kind::Plague, .radius = Fixed::from_int(1), .ticks = 4 * second, .interval = second, .damage = 5, .spread_radius = Fixed::from_int(2), .spread_chance = 100});
	setup.entities = {{.type = types.prophet, .player = 1, .position = at(10, 10)}, {.type = types.soldier, .player = 2, .position = at(14, 10)}, {.type = types.soldier, .player = 2, .position = at(16, 10)}, {.type = types.soldier, .player = 2, .position = at(20, 10)}, {.type = types.soldier, .player = 1, .position = at(14, 11)}};
	World world(setup);
	run(world, {PowerCommand{.player = 1, .entities = {0}, .power = 0, .target = at(14, 10)}}, 12 * second);
	CHECK(get_hit_points(world, 1) == 80);
	CHECK(get_hit_points(world, 2) == 80);
	CHECK(get_hit_points(world, 3) == 100);
	CHECK(get_hit_points(world, 4) == 100);
}

TEST_CASE("temples protect from calamities")
{
	Types types{};
	sim::Setup setup = make_game(types, {.kind = Power::Kind::Malaria, .radius = Fixed::from_int(5), .ticks = 3 * second, .interval = second, .damage = 10});
	setup.entities = {{.type = types.prophet, .player = 1, .position = at(10, 10)}, {.type = types.temple, .player = 2, .position = at(20, 10)}, {.type = types.soldier, .player = 2, .position = at(17, 10)}, {.type = types.soldier, .player = 2, .position = at(12, 10)}};
	World world(setup);
	CHECK_FALSE(world.can_use_power_at(1, 0, at(18, 10)));
	CHECK(world.can_use_power_at(1, 0, at(13, 10)));
	CHECK(world.can_use_power_at(2, 0, at(18, 10)));
	run(world, {PowerCommand{.player = 1, .entities = {0}, .power = 0, .target = at(13, 10)}}, 5 * second);
	CHECK(get_hit_points(world, 2) == 100);
	CHECK(get_hit_points(world, 3) == 70);
}

TEST_CASE("storms go over the water to those that they hurt")
{
	Types types{};
	sim::Setup setup = make_game(types, {.kind = Power::Kind::Hurricane, .radius = Fixed::from_int(1), .ticks = 30 * second, .interval = second, .damage = 10, .speed = Fixed::from_ratio(1, second)});
	for (std::size_t y = 0; y < 40; y++)
	{
		for (std::size_t x = 12; x < 40; x++) setup.terrain[y * 40 + x] = sim::Terrain::Water;
	}
	setup.entities = {{.type = types.prophet, .player = 1, .position = at(10, 10)}, {.type = types.ship, .player = 2, .position = at(22, 10)}};
	World world(setup);
	CHECK_FALSE(world.can_use_power_at(1, 0, at(10, 12)));
	run(world, {PowerCommand{.player = 1, .entities = {0}, .power = 0, .target = at(14, 10)}}, 5 * second);
	CHECK(get_hit_points(world, 1) == 100);
	run(world, {}, 10 * second);
	CHECK(get_hit_points(world, 1) < 100);
}

TEST_CASE("a volcano hits places around it")
{
	Types types{};
	sim::Setup setup = make_game(types, {.kind = Power::Kind::Volcano, .radius = Fixed::from_int(4), .ticks = 20 * second, .interval = 5, .damage = 1});
	setup.entities = {{.type = types.prophet, .player = 1, .position = at(10, 10)}};
	for (uint32_t y = 6; y <= 14; y++)
	{
		for (uint32_t x = 10; x <= 18; x++) setup.entities.push_back({.type = types.soldier, .player = 2, .position = at(x, y)});
	}
	World world(setup);
	world.tick(std::vector<Command>{PowerCommand{.player = 1, .entities = {0}, .power = 0, .target = at(14, 10)}});
	uint32_t strikes = 0;
	for (uint32_t i = 0; i < 20 * second; i++)
	{
		world.tick({});
		for (const sim::Disaster& disaster : world.get_disasters())
		{
			const auto strike = world.find_strike(disaster);
			if (!strike) continue;
			strikes++;
			CHECK(sim::get_length(strike->position - at(14, 10)) <= Fixed::from_int(4));
		}
	}
	CHECK(strikes > 60);
	const auto hurt = std::ranges::count_if(world.get_entities(), [](const Entity& entity) { return entity.player == 2 && entity.hit_points < 100; });
	CHECK(hurt > 30);
}

TEST_CASE("battle cries, shields and time warps change how much harm is done")
{
	Types types{};
	const auto fight = [&](Power::Kind kind, sim::PlayerId user)
	{
		sim::Setup setup = make_game(types, {.kind = kind, .radius = Fixed::from_int(8), .ticks = 30 * second});
		sim::EntityType& soldier = setup.rules.types[types.soldier];
		soldier.hit_points = 1000;
		soldier.damage = 40;
		soldier.attack_range = Fixed::from_int(4);
		soldier.ticks_between_attacks = second;
		setup.entities = {{.type = types.prophet, .player = user, .position = at(10, 12)}, {.type = types.soldier, .player = 1, .position = at(10, 10)}, {.type = types.building, .player = 2, .position = at(12, 10)}, {.type = types.soldier, .player = 2, .position = at(11, 13)}};
		World world(setup);
		run(world, {PowerCommand{.player = user, .entities = {0}, .power = 0, .target = at(10, 10)}, sim::InteractCommand{.player = 1, .entities = {1}, .target = 3}}, 6 * second);
		return 1000 - get_hit_points(world, 3);
	};
	const uint32_t usual = fight(Power::Kind::Teleport, 1);
	CHECK(usual >= 200);
	CHECK(fight(Power::Kind::BattleCry, 1) > usual);
	CHECK(fight(Power::Kind::BattleCry, 2) < usual);
	CHECK(fight(Power::Kind::Shield, 2) < usual);
	// neither he nor whom he attacks can do anything
	CHECK(fight(Power::Kind::TimeWarp, 2) == 0);
	CHECK(fight(Power::Kind::TimeWarp, 1) == 0);
}

TEST_CASE("a mission can forbid a power")
{
	Types types{};
	sim::Setup setup = make_game(types, {.kind = Power::Kind::BattleCry, .radius = Fixed::from_int(8), .ticks = second});
	setup.players[1].forbidden_powers = {0};
	setup.entities = {{.type = types.prophet, .player = 1, .position = at(10, 12)}, {.type = types.prophet, .player = 2, .position = at(20, 12)}};
	const World world(setup);
	CHECK_FALSE(world.can_use_power(world.get_entities()[0], 0));
	CHECK(world.can_use_power(world.get_entities()[1], 0));
}

TEST_CASE("leaders heal the units and complete the buildings around them")
{
	Types types{};
	SECTION("rally")
	{
		sim::Setup setup = make_game(types, {.kind = Power::Kind::Rally, .radius = Fixed::from_int(6), .damage = 20});
		setup.rules.types[types.soldier].damage = 50;
		setup.rules.types[types.soldier].ticks_between_attacks = 1000;
		setup.rules.types[types.soldier].attack_range = Fixed::from_int(5);
		setup.rules.types[types.soldier].sight_range = Fixed::from_int(5);
		add_entity(setup, types.prophet, at(10, 10));
		add_entity(setup, types.soldier, at(12, 10));
		add_entity(setup, types.soldier, at(13, 10), 2);
		World world(setup);
		run(world, {}, second);
		const uint32_t before = get_hit_points(world, 1);
		REQUIRE(before < 80);
		run(world, {PowerCommand{.player = 1, .entities = {0}, .power = 0, .target = at(10, 10)}}, 1);
		CHECK(get_hit_points(world, 1) == before + 20);
		CHECK(get_hit_points(world, 2) < 80);
	}
	SECTION("mobilization")
	{
		sim::Setup setup = make_game(types, {.kind = Power::Kind::Mobilization, .radius = Fixed::from_int(6)});
		setup.rules.techs = {{.type = types.soldier, .ticks = 100 * second, .first_epoch = 0, .last_epoch = 9, .producers = {types.building}}};
		add_entity(setup, types.prophet, at(10, 10));
		add_entity(setup, types.building, at(13, 10));
		World world(setup);
		run(world, {sim::TrainCommand{.player = 1, .building = 1, .tech = 0}}, 5);
		REQUIRE(world.get_entities().size() == 2);
		run(world, {PowerCommand{.player = 1, .entities = {0}, .power = 0, .target = at(10, 10)}}, 3);
		CHECK(world.get_entities().size() == 3);
	}
}

TEST_CASE("spies need a building of an enemy")
{
	Types types{};
	const auto make = [&](Power::Kind kind, uint32_t damage)
	{
		sim::Setup setup = make_game(types, {.kind = kind, .range = Fixed::from_int(2), .radius = Fixed::from_int(2), .ticks = 10 * second, .damage = damage});
		setup.rules.powers[0].victims.assign(setup.rules.types.size(), false);
		setup.rules.powers[0].victims[types.building] = true;
		setup.players[2].resources.fill(1000);
		setup.players[2].resources[0] = 10000;
		add_entity(setup, types.prophet, at(10, 10));
		add_entity(setup, types.building, at(20, 10), 2);
		return setup;
	};
	const auto use = [](sim::Vec2 target) { return PowerCommand{.player = 1, .entities = {0}, .power = 0, .target = target}; };
	SECTION("to sabotage it")
	{
		World world(make(Power::Kind::Sabotage, 15));
		CHECK(!world.can_use_power_at(1, 0, at(10, 14)));
		run(world, {use(at(20, 10))}, 8 * second);
		CHECK(get_hit_points(world, 1) == 850);
		CHECK(world.get_entities()[1].disabled_ticks > 0);
	}
	SECTION("to steal")
	{
		World world(make(Power::Kind::Theft, 10));
		run(world, {use(at(20, 10))}, 8 * second);
		CHECK(world.get_players()[1].resources[0] == sim::max_theft);
		CHECK(world.get_players()[2].resources[0] == 10000 - sim::max_theft);
		CHECK(world.get_players()[1].resources[1] == 100);
	}
}
