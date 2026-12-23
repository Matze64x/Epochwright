#include <algorithm>
#include <cstdint>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "sim/test_map.hpp"
#include "sim/world.hpp"

using sim::Ability;
using sim::AbilityCommand;
using sim::Command;
using sim::Entity;
using sim::EntityId;
using sim::Fixed;
using sim::Order;
using sim::World;

namespace
{
constexpr uint32_t second = uint32_t(sim::ticks_per_second);

struct Types
{
	uint32_t soldier;
	uint32_t building;
	uint32_t worker;
	uint32_t weapon;
	uint32_t tree;
};

sim::Setup make_game(Types& types)
{
	sim::Setup setup = make_empty_setup(40);
	const auto add = [&](const sim::EntityType& type)
	{
		setup.rules.types.push_back(type);
		return uint32_t(setup.rules.types.size() - 1);
	};
	sim::EntityType soldier = walker_type;
	soldier.hit_points = 100;
	soldier.damage = 10;
	soldier.attack_range = Fixed::from_int(4);
	soldier.sight_range = Fixed::from_int(8);
	soldier.ticks_between_attacks = second;
	soldier.population = 1;
	types.soldier = add(soldier);
	types.building = add({.size = 2, .is_obstacle = true, .hit_points = 1000, .is_building = true});
	sim::EntityType worker = walker_type;
	worker.is_worker = true;
	worker.hit_points = 50;
	worker.population = 1;
	types.worker = add(worker);
	types.weapon = add({.hit_points = 1, .damage = 400, .splash_radius = Fixed::from_int(2)});
	types.tree = add({.size = 1, .is_obstacle = true, .resource = sim::Resource::Wood, .resource_amount = 400});
	for (auto& row : setup.rules.weapon_percentages) row.fill(100);
	setup.rules.max_population = 20;
	setup.rules.techs = {{.type = types.soldier, .costs = {50, 0, 0, 20, 0}, .ticks = 30 * second, .first_epoch = 0, .last_epoch = 9, .producers = {types.building}}};
	setup.players = {{}, {.team = 1, .resources = {1000, 1000, 1000, 1000, 1000}}, {.team = 2, .resources = {1000, 1000, 1000, 1000, 1000}}};
	return setup;
}

void run(World& world, const std::vector<Command>& commands, uint32_t ticks)
{
	world.tick(commands);
	for (uint32_t i = 1; i < ticks; i++) world.tick({});
}

std::ptrdiff_t count(const World& world, uint32_t type, sim::PlayerId player)
{
	return std::ranges::count_if(world.get_entities(), [&](const Entity& entity) { return entity.is_alive && entity.type == type && entity.player == player; });
}
} // namespace

TEST_CASE("a frenzy costs hit points and does more damage for a while")
{
	Types types{};
	sim::Setup setup = make_game(types);
	setup.rules.types[types.soldier].skills.ability = Ability::Frenzy;
	setup.entities = {{.type = types.soldier, .player = 1, .position = at(10, 10)}, {.type = types.building, .player = 2, .position = at(12, 10)}};
	World world(setup);
	run(world, {AbilityCommand{.player = 1, .entities = {0}}}, 1);
	CHECK(world.get_entities()[0].hit_points == 75);
	CHECK_FALSE(world.can_use_ability(world.get_entities()[0]));
	run(world, {sim::InteractCommand{.player = 1, .entities = {0}, .target = 1}}, 3);
	CHECK(world.get_entities()[1].hit_points == 985);
	run(world, {}, 25 * second);
	const uint32_t before = world.get_entities()[1].hit_points;
	run(world, {}, second);
	CHECK(before - world.get_entities()[1].hit_points == 10);
}

TEST_CASE("only the owner uses an ability, in its epochs and if it can pay")
{
	Types types{};
	sim::Setup setup = make_game(types);
	setup.rules.types[types.worker].skills = {.ability = Ability::Draft, .ability_type = types.soldier, .ability_costs = {0, 0, 0, 0, 40}, .first_ability_epoch = 1, .last_ability_epoch = 2};
	setup.players[1].epoch = 1;
	setup.entities = {{.type = types.worker, .player = 1, .position = at(10, 10)}, {.type = types.worker, .player = 2, .position = at(20, 20)}};
	SECTION("a worker becomes a soldier")
	{
		World world(setup);
		run(world, {AbilityCommand{.player = 2, .entities = {0, 1, 99}}}, 1);
		CHECK(world.get_entities()[0].type == types.worker);
		CHECK(world.get_entities()[1].type == types.worker);
		run(world, {AbilityCommand{.player = 1, .entities = {0, 0}}}, 1);
		CHECK(world.get_entities()[0].type == types.soldier);
		CHECK(world.get_entities()[0].hit_points == 100);
		CHECK(world.get_players()[1].resources[4] == 960);
		CHECK(world.get_players()[1].population == 1);
	}
	SECTION("too poor")
	{
		setup.players[1].resources = {};
		World world(setup);
		run(world, {AbilityCommand{.player = 1, .entities = {0}}}, 1);
		CHECK(world.get_entities()[0].type == types.worker);
	}
}

TEST_CASE("bombs explode where they are planted, and missiles anywhere")
{
	Types types{};
	sim::Setup setup = make_game(types);
	setup.entities = {{.type = types.soldier, .player = 1, .position = at(10, 10)}, {.type = types.building, .player = 2, .position = at(12, 10)}, {.type = types.building, .player = 2, .position = at(30, 30)}, {.type = types.building, .player = 1, .position = at(8, 10)}};
	SECTION("a bomb")
	{
		setup.rules.types[types.soldier].damage = 0;
		setup.rules.types[types.soldier].skills = {.ability = Ability::PlantBomb, .ability_type = types.weapon};
		World world(setup);
		run(world, {AbilityCommand{.player = 1, .entities = {0}, .target = at(30, 30)}}, 9 * second);
		CHECK(world.get_entities()[1].hit_points == 1000);
		run(world, {}, 2 * second);
		CHECK(world.get_entities()[1].hit_points == 600);
		CHECK(world.get_entities()[2].hit_points == 1000);
		CHECK(world.get_entities()[3].hit_points == 1000);
		CHECK(world.get_entities()[0].is_alive);
	}
	SECTION("a missile")
	{
		setup.rules.types[types.building].skills = {.ability = Ability::LaunchMissile, .ability_type = types.weapon, .ability_costs = {0, 0, 0, 900, 0}};
		World world(setup);
		run(world, {AbilityCommand{.player = 1, .entities = {3}, .target = at(30, 30)}}, 10 * second);
		CHECK(world.get_entities()[2].hit_points == 600);
		CHECK(world.get_players()[1].resources[3] == 100);
	}
}

TEST_CASE("the first unit in the queue can be completed at once")
{
	Types types{};
	sim::Setup setup = make_game(types);
	setup.rules.types[types.building].skills.ability = Ability::Hurry;
	setup.entities = {{.type = types.building, .player = 1, .position = at(10, 10)}, {.type = types.building, .player = 2, .position = at(30, 30)}};
	World world(setup);
	run(world, {AbilityCommand{.player = 1, .entities = {0}}}, 1);
	CHECK(world.can_use_ability(world.get_entities()[0]) == false);
	run(world, {sim::TrainCommand{.player = 1, .building = 0, .tech = 0}, AbilityCommand{.player = 1, .entities = {0}}}, 2);
	CHECK(count(world, types.soldier, 1) == 1);
	CHECK(world.get_players()[1].resources == sim::Resources{925, 1000, 1000, 970, 1000});
}

TEST_CASE("what is hidden can't be attacked until somebody comes close")
{
	Types types{};
	sim::Setup setup = make_game(types);
	setup.rules.types[types.worker].skills.is_cloaked = true;
	setup.rules.types[types.soldier].skills.hides_when_idle = true;
	setup.entities = {{.type = types.worker, .player = 1, .position = at(10, 10)}, {.type = types.building, .player = 2, .position = at(30, 30)}};
	const auto is_hidden = [](const World& world, EntityId id) { return world.get_entities()[id].is_hidden; };
	SECTION("always")
	{
		setup.entities.push_back({.type = types.soldier, .player = 2, .position = at(16, 10)});
		World world(setup);
		run(world, {}, second);
		CHECK(is_hidden(world, 0));
		CHECK_FALSE(world.can_attack(world.get_entities()[2], world.get_entities()[0]));
		run(world, {}, 10 * second);
		CHECK(world.get_entities()[0].hit_points == 50);
		run(world, {sim::MoveCommand{.player = 2, .entities = {2}, .target = at(12, 10)}}, 10 * second);
		CHECK((!is_hidden(world, 0) || !world.get_entities()[0].is_alive));
	}
	SECTION("only after a while without doing anything")
	{
		setup.entities.push_back({.type = types.soldier, .player = 1, .position = at(16, 10)});
		World world(setup);
		run(world, {}, 2 * second);
		CHECK_FALSE(is_hidden(world, 2));
		run(world, {}, 5 * second);
		CHECK(is_hidden(world, 2));
		run(world, {sim::MoveCommand{.player = 1, .entities = {2}, .target = at(20, 10)}}, 3);
		CHECK_FALSE(is_hidden(world, 2));
	}
	SECTION("buildings around one that cloaks them")
	{
		setup.rules.types[types.building].skills.ability = Ability::Cloak;
		setup.entities.push_back({.type = types.building, .player = 1, .position = at(12, 12)});
		setup.entities.push_back({.type = types.building, .player = 1, .position = at(18, 12)});
		setup.entities.push_back({.type = types.building, .player = 1, .position = at(12, 30)});
		World world(setup);
		run(world, {AbilityCommand{.player = 1, .entities = {2}}}, second);
		CHECK(is_hidden(world, 2));
		CHECK(is_hidden(world, 3));
		CHECK_FALSE(is_hidden(world, 4));
		run(world, {}, 61 * second);
		CHECK_FALSE(is_hidden(world, 3));
	}
}

TEST_CASE("buildings burn and stop working after certain hits")
{
	Types types{};
	sim::Setup setup = make_game(types);
	setup.entities = {{.type = types.soldier, .player = 1, .position = at(10, 10)}, {.type = types.building, .player = 2, .position = at(12, 10)}};
	const std::vector<Command> attack{sim::InteractCommand{.player = 1, .entities = {0}, .target = 1}, sim::TrainCommand{.player = 2, .building = 1, .tech = 0}};
	SECTION("fire")
	{
		setup.rules.types[types.soldier].skills.sets_on_fire = true;
		setup.rules.types[types.soldier].ticks_between_attacks = 1000 * second;
		World world(setup);
		run(world, attack, 15 * second);
		CHECK(world.get_entities()[1].hit_points == 940);
	}
	SECTION("the last of it")
	{
		setup.rules.types[types.soldier].skills.sets_on_fire = true;
		setup.rules.types[types.soldier].ticks_between_attacks = 1000 * second;
		setup.rules.types[types.building].hit_points = 30;
		World world(setup);
		run(world, attack, 15 * second);
		CHECK_FALSE(world.get_entities()[1].is_alive);
	}
	SECTION("sabotage")
	{
		setup.rules.types[types.soldier].skills.disables_buildings = true;
		World world(setup);
		run(world, attack, 40 * second);
		CHECK(world.get_entities()[1].queue_ticks <= second);
		CHECK(count(world, types.soldier, 2) == 0);
	}
}

TEST_CASE("some of the defeated change sides")
{
	Types types{};
	sim::Setup setup = make_game(types);
	setup.rules.types[types.soldier].skills.recruits_defeated = true;
	setup.entities = {{.type = types.soldier, .player = 1, .position = at(10, 10)}, {.type = types.building, .player = 2, .position = at(35, 35)}};
	for (int i = 0; i < 12; i++) setup.entities.push_back({.type = types.worker, .player = 2, .position = at(8 + i % 6, 13 + i / 6)});
	World world(setup);
	run(world, {}, 200 * second);
	CHECK(count(world, types.worker, 2) == 0);
	CHECK(count(world, types.worker, 1) >= 1);
	CHECK(count(world, types.worker, 1) <= 9);
	CHECK(world.get_players()[1].population == uint32_t(count(world, types.worker, 1)) + 1);
}

TEST_CASE("forests don't stop everybody")
{
	Types types{};
	sim::Setup setup = make_game(types);
	for (int64_t y = 0; y < 40; y++) setup.entities.push_back({.type = types.tree, .position = {Fixed::from_int(20) + Fixed::from_ratio(1, 2), Fixed::from_int(y) + Fixed::from_ratio(1, 2)}});
	setup.entities.push_back({.type = types.soldier, .player = 1, .position = at(10, 20)});
	setup.entities.push_back({.type = types.worker, .player = 1, .position = at(10, 22)});
	setup.players[1].civilization.types[types.soldier].skills.passes_forests = true;
	World world(setup);
	run(world, {sim::MoveCommand{.player = 1, .entities = {40, 41}, .target = at(30, 20)}}, 60 * second);
	CHECK(world.get_entities()[40].position.x > Fixed::from_int(28));
	CHECK(world.get_entities()[41].position.x < Fixed::from_int(20));
}

TEST_CASE("towers and priests can convert more than usual")
{
	Types types{};
	sim::Setup setup = make_game(types);
	SECTION("a tower converts who comes close")
	{
		setup.rules.types[types.building].converts = true;
		setup.rules.types[types.building].attack_range = Fixed::from_int(5);
		setup.rules.types[types.building].sight_range = Fixed::from_int(5);
		setup.entities = {{.type = types.building, .player = 1, .position = at(10, 10)}, {.type = types.worker, .player = 2, .position = at(14, 10)}, {.type = types.worker, .player = 2, .position = at(30, 30)}};
		World world(setup);
		run(world, {}, 10 * second);
		CHECK(world.get_entities()[1].player == 1);
		CHECK(world.get_entities()[2].player == 2);
	}
	SECTION("a priest takes the center of a town and learns from it")
	{
		setup.rules.types[types.building].accepts.fill(true);
		setup.rules.types[types.worker].converts = true;
		setup.rules.types[types.worker].is_worker = false;
		setup.rules.types[types.worker].attack_range = Fixed::from_int(4);
		sim::Research research;
		research.population = 5;
		setup.rules.research = {research};
		setup.rules.techs.push_back({.costs = {10, 0, 0, 0, 0}, .ticks = 1, .first_epoch = 1, .last_epoch = 9, .producers = {types.building}, .research = 0});
		setup.players[2].epoch = 1;
		setup.players[1].civilization.types[types.worker].skills.takes_towns = true;
		setup.entities = {{.type = types.worker, .player = 1, .position = at(10, 10)}, {.type = types.building, .player = 2, .position = at(13, 10)}, {.type = types.building, .player = 2, .position = at(30, 30)}};
		World world(setup);
		run(world, {sim::InteractCommand{.player = 1, .entities = {0}, .target = 1}}, 10 * second);
		CHECK(world.get_entities()[1].player == 2);
		run(world, {}, 20 * second);
		CHECK(world.get_entities()[1].player == 1);
		CHECK(world.get_max_population(1) == 25);
	}
}

TEST_CASE("paratroopers jump off at the place and are paid then")
{
	Types types{};
	sim::Setup setup = make_game(types);
	setup.rules.types[types.building].hangar_capacity = 4;
	const uint32_t transport = uint32_t(setup.rules.types.size());
	setup.rules.types.push_back({.medium = sim::Medium::Air, .speed = Fixed::from_ratio(1, 5), .turn_rate = Fixed::from_ratio(1, 10), .radius = Fixed::from_ratio(1, 2), .hit_points = 100, .is_plane = true, .flight_ticks = 100 * second, .ammunition = 4, .ticks_to_rearm = second, .skills = {.ability = Ability::DropTroops, .ability_type = types.soldier}});
	setup.rules.techs.push_back({.type = transport, .costs = {}, .ticks = 1, .first_epoch = 0, .last_epoch = 9, .producers = {types.building}});
	setup.players[1].resources = {150, 0, 0, 1000, 0};
	setup.entities = {{.type = types.building, .player = 1, .position = at(8, 8)}, {.type = types.building, .player = 2, .position = at(36, 36)}};
	World world(setup);
	run(world, {sim::TrainCommand{.player = 1, .building = 0, .tech = 1}}, 3 * second);
	REQUIRE(count(world, transport, 1) == 1);
	run(world, {AbilityCommand{.player = 1, .entities = {2}, .target = at(28, 20)}}, 40 * second);
	// there is food for three of the four
	CHECK(count(world, types.soldier, 1) == 3);
	CHECK(world.get_players()[1].resources[0] == 0);
	for (const Entity& entity : world.get_entities())
	{
		if (entity.type == types.soldier) CHECK(sim::get_length(entity.position - at(28, 20)) < Fixed::from_int(5));
	}
}

TEST_CASE("a teleporter sends those around it")
{
	Types types{};
	sim::Setup setup = make_game(types);
	setup.rules.types[types.building].ticks_between_attacks = 15 * second;
	setup.rules.types[types.building].skills = {.ability = Ability::Teleport, .teleported_units = 3, .teleport_range = Fixed::from_int(25)};
	setup.entities = {{.type = types.building, .player = 1, .position = at(10, 10)}, {.type = types.building, .player = 2, .position = at(36, 36)}, {.type = types.soldier, .player = 2, .position = at(10, 13)}, {.type = types.soldier, .player = 1, .position = at(20, 10)}};
	setup.rules.types[types.soldier].damage = 0;
	for (int i = 0; i < 4; i++) setup.entities.push_back({.type = types.soldier, .player = 1, .position = at(12 + i % 2, 9 + i)});
	World world(setup);
	const auto count_at = [&](sim::Vec2 place) { return std::ranges::count_if(world.get_entities(), [&](const Entity& entity) { return entity.type == types.soldier && sim::get_length(entity.position - place) < Fixed::from_int(3); }); };
	SECTION("as many as fit, once in a while")
	{
		run(world, {AbilityCommand{.player = 1, .entities = {0}, .target = at(28, 14)}}, 1);
		CHECK(count_at(at(28, 14)) == 3);
		CHECK(world.get_entities()[2].position == at(10, 13));
		CHECK(world.get_entities()[3].position == at(20, 10));
		CHECK_FALSE(world.can_use_ability(world.get_entities()[0]));
		run(world, {}, 15 * second);
		run(world, {AbilityCommand{.player = 1, .entities = {0}, .target = at(28, 14)}}, 1);
		CHECK(count_at(at(28, 14)) == 4);
	}
	SECTION("not too far")
	{
		run(world, {AbilityCommand{.player = 1, .entities = {0}, .target = at(38, 30)}}, 1);
		CHECK(count_at(at(38, 30)) == 0);
		CHECK(world.can_use_ability(world.get_entities()[0]));
	}
}

TEST_CASE("farms can work without workers")
{
	Types types{};
	sim::Setup setup = make_game(types);
	setup.rules.types[types.building].ticks_per_food = second;
	setup.entities = {{.type = types.building, .player = 1, .position = at(10, 10)}, {.type = types.building, .player = 1, .position = at(14, 10)}, {.type = types.worker, .player = 2, .position = at(30, 30)}};
	World world(setup);
	run(world, {}, 60 * second);
	CHECK(world.get_players()[1].resources == sim::Resources{1120, 1000, 1000, 1000, 1000});
	CHECK(world.get_players()[2].resources[0] == 1000);
}
