#include <catch2/catch_test_macros.hpp>

#include "sim/test_map.hpp"
#include "sim/world.hpp"

using sim::Command;
using sim::EntityId;
using sim::Fixed;
using sim::World;

namespace
{
constexpr uint32_t soldier = 4;
constexpr uint32_t archer = 5;
constexpr uint32_t barracks = 6;
constexpr uint32_t tower = 7;

sim::Setup make_battle(uint32_t size = 40)
{
	sim::Setup setup = make_empty_setup(size);
	sim::EntityType soldier_type = walker_type;
	soldier_type.hit_points = 100;
	soldier_type.damage = 20;
	soldier_type.attack_range = Fixed::from_ratio(1, 2);
	soldier_type.ticks_between_attacks = 20;
	soldier_type.sight_range = Fixed::from_int(8);
	soldier_type.armor = {5, 0, 0, 0, 0, 0};
	sim::EntityType archer_type = soldier_type;
	archer_type.hit_points = 50;
	archer_type.weapon = 1;
	archer_type.attack_class = 1;
	archer_type.family = 1;
	archer_type.attack_range = Fixed::from_int(5);
	const sim::EntityType barracks_type{.size = 2, .is_obstacle = true, .hit_points = 200, .family = 2, .is_building = true};
	sim::EntityType tower_type = barracks_type;
	tower_type.damage = 25;
	tower_type.attack_range = Fixed::from_int(6);
	tower_type.ticks_between_attacks = 20;
	for (const sim::EntityType& type : {soldier_type, archer_type, barracks_type, tower_type}) setup.rules.types.push_back(type);
	setup.rules.techs = {sim::Tech{.type = soldier, .ticks = 1000000, .first_epoch = 0, .last_epoch = 9, .producers = {barracks}}};
	// rows are soldiers, archers and buildings; archers can't do anything against buildings
	setup.rules.family_percentages = {{100, 100}, {150, 100}, {50, 0}};
	for (auto& row : setup.rules.weapon_percentages) row.fill(100);
	setup.players = {{.team = 0}, {.team = 1}, {.team = 2}};
	return setup;
}

void run(World& world, const std::vector<Command>& commands, uint32_t tick_count)
{
	world.tick(commands);
	for (uint32_t i = 1; i < tick_count; i++) world.tick({});
}
} // namespace

TEST_CASE("damage depends on the families, weapons and armor")
{
	sim::Setup setup = make_battle();
	const EntityId attacker = add_entity(setup, soldier, at(10, 10), 1);
	const EntityId other_soldier = add_entity(setup, soldier, at(11, 10), 2);
	World world(setup);
	run(world, {sim::InteractCommand{.player = 1, .entities = {attacker}, .target = other_soldier}}, 1);
	CHECK(world.get_entities()[other_soldier].hit_points == 85);

	setup.entities.back().type = archer;
	World archer_world(setup);
	run(archer_world, {sim::InteractCommand{.player = 1, .entities = {attacker}, .target = other_soldier}}, 1);
	CHECK(archer_world.get_entities()[other_soldier].hit_points == 25);

	setup.entities.back() = {.type = barracks, .player = 2, .position = {Fixed::from_int(12), Fixed::from_int(10)}, .facing = {Fixed::from_int(1), {}}};
	World building_world(setup);
	run(building_world, {sim::InteractCommand{.player = 1, .entities = {attacker}, .target = other_soldier}}, 1);
	CHECK(building_world.get_entities()[other_soldier].hit_points == 190);
}

TEST_CASE("idle units attack enemies that come close, but not friends")
{
	sim::Setup setup = make_battle();
	const EntityId first = add_entity(setup, soldier, at(10, 10), 1);
	const EntityId friendly = add_entity(setup, soldier, at(10, 12), 1);
	const EntityId enemy = add_entity(setup, soldier, at(16, 10), 2);
	const EntityId far_enemy = add_entity(setup, soldier, at(35, 35), 2);
	World world(setup);
	run(world, {}, 400);
	CHECK(!world.get_entities()[enemy].is_alive);
	CHECK(world.get_entities()[first].is_alive);
	CHECK(world.get_entities()[friendly].is_alive);
	CHECK(world.get_entities()[far_enemy].hit_points == 100);

	setup.players[2].team = 1;
	World peaceful(setup);
	run(peaceful, {}, 400);
	CHECK(peaceful.get_entities()[enemy].hit_points == 100);
}

TEST_CASE("an attack move goes on after the fight")
{
	sim::Setup setup = make_battle();
	std::vector<EntityId> group;
	for (int i = 0; i < 4; i++) group.push_back(add_entity(setup, soldier, at(3, 10 + i), 1));
	const EntityId enemy = add_entity(setup, soldier, at(18, 12), 2);
	World world(setup);
	run(world, {sim::MoveCommand{.player = 1, .entities = group, .target = at(34, 12), .attacks = true}}, 900);
	CHECK(!world.get_entities()[enemy].is_alive);
	for (const EntityId id : group) CHECK(sim::get_length(world.get_entities()[id].position - at(34, 12)) < Fixed::from_int(4));
}

TEST_CASE("towers shoot, and archers can't hurt them")
{
	sim::Setup setup = make_battle();
	const EntityId tower_id = add_entity(setup, tower, {Fixed::from_int(20), Fixed::from_int(20)}, 1);
	const EntityId archer_id = add_entity(setup, archer, at(25, 20), 2);
	World world(setup);
	run(world, {sim::InteractCommand{.player = 2, .entities = {archer_id}, .target = tower_id}}, 100);
	CHECK(world.get_entities()[tower_id].hit_points == 200);
	CHECK(!world.get_entities()[archer_id].is_alive);
}

TEST_CASE("whoever loses everything is defeated")
{
	sim::Setup setup = make_battle();
	std::vector<EntityId> group;
	for (int i = 0; i < 5; i++) group.push_back(add_entity(setup, soldier, at(5, 10 + i), 1));
	const EntityId enemy_barracks = add_entity(setup, barracks, {Fixed::from_int(12), Fixed::from_int(12)}, 2);
	World world(setup);
	run(world, {}, 40);
	CHECK(!world.get_winner());
	run(world, {sim::InteractCommand{.player = 1, .entities = group, .target = enemy_barracks}}, 1000);
	CHECK(!world.get_entities()[enemy_barracks].is_alive);
	CHECK(world.get_players()[2].is_defeated);
	CHECK(world.get_winner() == 1);
	CHECK(world.get_grid().is_free(12, 12, sim::Terrain::Land));
}

TEST_CASE("a gate lets only friends pass, until it is destroyed")
{
	sim::Setup setup = make_battle(20);
	sim::EntityType gate_type{.size = 1, .is_obstacle = false, .hit_points = 30, .is_building = true, .is_gate = true};
	setup.rules.types.push_back(gate_type);
	const uint32_t gate = uint32_t(setup.rules.types.size() - 1);
	// a wall with a gate in the middle
	for (int64_t y = 0; y < 20; y++)
	{
		if (y != 10) add_entity(setup, obstacle, at(10, y), 0);
	}
	const EntityId gate_id = add_entity(setup, gate, at(10, 10), 1);
	const EntityId owner = add_entity(setup, walker, at(5, 9), 1);
	const EntityId enemy = add_entity(setup, walker, at(5, 11), 2);
	World world(setup);
	run(world, {sim::MoveCommand{.player = 1, .entities = {owner}, .target = at(15, 10)}, sim::MoveCommand{.player = 2, .entities = {enemy}, .target = at(15, 10)}}, 600);
	CHECK(world.get_entities()[owner].position.x > Fixed::from_int(14));
	CHECK(world.get_entities()[enemy].position.x < Fixed::from_int(10));

	setup.entities[enemy].type = soldier;
	World other_world(setup);
	run(other_world, {sim::MoveCommand{.player = 2, .entities = {enemy}, .target = at(15, 10), .attacks = true}}, 1500);
	CHECK(!other_world.get_entities()[gate_id].is_alive);
}

TEST_CASE("units that stand at the same place move apart")
{
	sim::Setup setup = make_battle();
	std::vector<EntityId> ids;
	for (int i = 0; i < 4; i++) ids.push_back(add_entity(setup, soldier, at(10, 10), 1));
	World world(setup);
	run(world, {}, 100);
	for (const EntityId a : ids)
	{
		for (const EntityId b : ids)
		{
			if (a != b) CHECK(sim::get_length(world.get_entities()[a].position - world.get_entities()[b].position) > world.get_type(world.get_entities()[a]).radius);
		}
	}
}

TEST_CASE("whoever attacks a building turns to those who defend it")
{
	sim::Setup setup = make_battle();
	const EntityId attacker = add_entity(setup, soldier, at(10, 10), 1);
	const EntityId building = add_entity(setup, barracks, {Fixed::from_int(14), Fixed::from_int(10)}, 2);
	const EntityId defender = add_entity(setup, soldier, at(30, 10), 2);
	World world(setup);
	run(world, {sim::MoveCommand{.player = 1, .entities = {attacker}, .target = at(20, 10), .attacks = true}}, 60);
	REQUIRE(world.get_entities()[attacker].target == building);
	run(world, {sim::InteractCommand{.player = 2, .entities = {defender}, .target = attacker}}, 600);
	const bool has_fought = world.get_entities()[attacker].target == defender || !world.get_entities()[defender].is_alive || world.get_entities()[defender].hit_points < 100;
	CHECK(has_fought);
}

TEST_CASE("idle units go after somebody who shoots them from far away")
{
	sim::Setup setup = make_battle();
	setup.rules.types[soldier].sight_range = Fixed::from_int(2);
	setup.rules.types[archer].attack_range = Fixed::from_int(9);
	const EntityId shooter = add_entity(setup, archer, at(10, 10), 1);
	const EntityId victim = add_entity(setup, soldier, at(18, 10), 2);
	setup.rules.types[soldier].hit_points = 1000;
	World world(setup);
	run(world, {sim::InteractCommand{.player = 1, .entities = {shooter}, .target = victim}}, 400);
	CHECK(world.get_entities()[shooter].hit_points < 50);
}

TEST_CASE("an attack move ignores what can't be reached")
{
	sim::Setup setup = make_battle();
	// a river along the way
	for (uint32_t x = 0; x < 40; x++)
	{
		for (uint32_t y = 12; y < 14; y++) setup.terrain[y * 40 + x] = sim::Terrain::Water;
	}
	const EntityId attacker = add_entity(setup, soldier, at(5, 10), 1);
	add_entity(setup, barracks, {Fixed::from_int(15), Fixed::from_int(17)}, 2);
	World world(setup);
	run(world, {sim::MoveCommand{.player = 1, .entities = {attacker}, .target = at(30, 10), .attacks = true}}, 1000);
	CHECK(sim::get_length(world.get_entities()[attacker].position - at(30, 10)) < Fixed::from_int(2));
}

TEST_CASE("an attack with splash hits the enemies around its target")
{
	sim::Setup setup = make_battle();
	setup.rules.types[archer].splash_radius = Fixed::from_ratio(3, 2);
	setup.rules.types[soldier].damage = 0;
	const EntityId attacker = add_entity(setup, archer, at(10, 10), 1);
	const EntityId target = add_entity(setup, soldier, at(13, 10), 2);
	const EntityId neighbor = add_entity(setup, soldier, at(14, 10), 2);
	const EntityId friendly = add_entity(setup, soldier, at(13, 11), 1);
	const EntityId far_away = add_entity(setup, soldier, at(17, 10), 2);
	World world(setup);
	run(world, {sim::InteractCommand{.player = 1, .entities = {attacker}, .target = target}}, 1);
	CHECK(world.get_entities()[target].hit_points == 80);
	CHECK(world.get_entities()[neighbor].hit_points == 80);
	CHECK(world.get_entities()[friendly].hit_points == 100);
	CHECK(world.get_entities()[far_away].hit_points == 100);
}

TEST_CASE("a bomber gets new bombs at an airport and goes on")
{
	sim::Setup setup = make_battle();
	sim::EntityType bomber_type = plane_type;
	bomber_type.hit_points = 100;
	bomber_type.damage = 40;
	bomber_type.attack_range = Fixed::from_int(1);
	bomber_type.ticks_between_attacks = 5;
	bomber_type.sight_range = Fixed::from_int(4);
	bomber_type.ammunition = 2;
	bomber_type.ticks_to_rearm = 30;
	sim::EntityType airport_type = setup.rules.types[barracks];
	airport_type.rearms = true;
	setup.rules.types.push_back(bomber_type);
	setup.rules.types.push_back(airport_type);
	const uint32_t airport = uint32_t(setup.rules.types.size()) - 1;
	const EntityId bomber_id = add_entity(setup, airport - 1, at(6, 5));
	// takes 20 from each bomb
	const EntityId target_id = add_entity(setup, barracks, {Fixed::from_int(30), Fixed::from_int(6)}, 2);
	const std::vector<Command> attack{sim::InteractCommand{.player = 1, .entities = {bomber_id}, .target = target_id}};
	SECTION("there is one")
	{
		add_entity(setup, airport, {Fixed::from_int(6), Fixed::from_int(6)});
		World world(setup);
		run(world, attack, 70);
		CHECK(world.get_entities()[target_id].hit_points == 160);
		CHECK(world.get_entities()[bomber_id].attacks_left == 0);
		CHECK(world.get_entities()[bomber_id].is_rearming);
		CHECK(world.get_entities()[bomber_id].order == sim::Order::Attack);
		run(world, {}, 160);
		CHECK(world.get_entities()[target_id].hit_points == 120);
		run(world, {}, 1200);
		CHECK(!world.get_entities()[target_id].is_alive);
		// back at the start, it is ready again
		run(world, {sim::MoveCommand{.player = 1, .entities = {bomber_id}, .target = at(6, 5)}}, 300);
		CHECK(world.get_entities()[bomber_id].attacks_left == 2);
		CHECK(world.get_entities()[bomber_id].order == sim::Order::Idle);
	}
	SECTION("there is none")
	{
		World world(setup);
		run(world, attack, 300);
		CHECK(world.get_entities()[target_id].hit_points == 160);
		CHECK(world.get_entities()[bomber_id].order == sim::Order::Idle);
	}
}
