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

TEST_CASE("units behave as their stance tells")
{
	sim::Setup setup = make_battle();
	setup.rules.types[soldier].hit_points = 100000;
	const EntityId guard = add_entity(setup, soldier, at(10, 10), 1);
	World world(setup);
	const EntityId enemy = 1;
	const auto set_stance = [&](sim::Stance stance) { run(world, {sim::StanceCommand{.player = 1, .entities = {guard}, .stance = stance}}, 1); };
	const auto create_enemy = [&](sim::Vec2 position) { run(world, {sim::CheatCommand{.player = 2, .cheat = sim::Cheat::Create, .target = 2, .value = walker, .position = position}}, 1); };
	setup.rules.types[walker].hit_points = 1000;
	world = World(setup);
	SECTION("guards come back")
	{
		create_enemy(at(16, 10));
		run(world, {}, 60);
		CHECK(world.get_entities()[guard].order == sim::Order::Attack);
		// it runs away
		run(world, {sim::MoveCommand{.player = 2, .entities = {enemy}, .target = at(38, 10)}}, 600);
		CHECK(world.get_entities()[enemy].is_alive);
		CHECK(world.get_entities()[guard].order == sim::Order::Idle);
		CHECK(sim::get_length(world.get_entities()[guard].position - at(10, 10)) <= Fixed::from_int(1));
	}
	SECTION("aggressive ones don't")
	{
		set_stance(sim::Stance::Aggressive);
		create_enemy(at(16, 10));
		run(world, {}, 60);
		run(world, {sim::MoveCommand{.player = 2, .entities = {enemy}, .target = at(38, 10)}}, 600);
		CHECK(world.get_entities()[guard].position.x > Fixed::from_int(30));
	}
	SECTION("those that hold their position don't move")
	{
		set_stance(sim::Stance::Hold);
		create_enemy(at(13, 10));
		run(world, {}, 60);
		CHECK(world.get_entities()[guard].position == at(10, 10));
		CHECK(world.get_entities()[enemy].hit_points == 1000);
		run(world, {sim::MoveCommand{.player = 2, .entities = {enemy}, .target = at(11, 10)}}, 80);
		CHECK(world.get_entities()[enemy].hit_points < 1000);
		// an order counts more
		run(world, {sim::MoveCommand{.player = 2, .entities = {enemy}, .target = at(20, 10)}}, 150);
		run(world, {sim::InteractCommand{.player = 1, .entities = {guard}, .target = enemy}}, 200);
		CHECK(world.get_entities()[guard].position.x > Fixed::from_int(17));
	}
	SECTION("peaceful ones only fight when they are told to")
	{
		set_stance(sim::Stance::Peaceful);
		create_enemy(at(11, 10));
		run(world, {}, 60);
		CHECK(world.get_entities()[enemy].hit_points == 1000);
		run(world, {sim::InteractCommand{.player = 1, .entities = {guard}, .target = enemy}}, 60);
		CHECK(world.get_entities()[enemy].hit_points < 1000);
	}
}

TEST_CASE("those who shoot farther than they see need somebody who sees for them")
{
	sim::Setup setup = make_battle();
	setup.rules.types[archer].attack_range = Fixed::from_int(12);
	setup.rules.types[archer].sight_range = Fixed::from_int(5);
	const EntityId artillery = add_entity(setup, archer, at(5, 10), 1);
	const EntityId enemy = add_entity(setup, soldier, at(15, 10), 2);
	setup.rules.types[soldier].sight_range = Fixed::from_int(3);
	setup.rules.types[walker].sight_range = Fixed::from_int(8);
	SECTION("nobody does")
	{
		World world(setup);
		run(world, {}, 60);
		CHECK(world.get_entities()[enemy].hit_points == 100);
	}
	SECTION("a scout does")
	{
		add_entity(setup, walker, at(15, 16), 1);
		World world(setup);
		run(world, {}, 60);
		CHECK(world.get_entities()[enemy].hit_points < 100);
		CHECK(world.get_entities()[artillery].position == at(5, 10));
	}
}

TEST_CASE("neighbors help who is attacked")
{
	sim::Setup setup = make_battle();
	setup.rules.types[soldier].sight_range = Fixed::from_int(2);
	setup.rules.types[archer].hit_points = 1000;
	setup.rules.types[archer].attack_range = Fixed::from_int(7);
	add_entity(setup, soldier, at(20, 10), 1);
	const EntityId neighbor = add_entity(setup, soldier, at(17, 10), 1);
	const EntityId far_away = add_entity(setup, soldier, at(5, 30), 1);
	const EntityId attacker = add_entity(setup, archer, at(26, 10), 2);
	World world(setup);
	run(world, {}, 30);
	CHECK(world.get_entities()[neighbor].order == sim::Order::Attack);
	CHECK(world.get_entities()[neighbor].target == attacker);
	CHECK(world.get_entities()[far_away].order == sim::Order::Idle);
}

TEST_CASE("shots do their damage when they arrive")
{
	sim::Setup setup = make_battle();
	sim::EntityType& type = setup.rules.types[archer];
	type.shot_speed = Fixed::from_ratio(1, 4);
	type.attack_range = Fixed::from_int(10);
	type.sight_range = Fixed::from_int(10);
	type.ticks_between_attacks = 1000;
	setup.rules.types[walker].hit_points = 100;
	add_entity(setup, archer, at(10, 10), 1);
	const EntityId enemy = add_entity(setup, walker, at(18, 10), 2);
	const auto shoot = [&](World& world)
	{
		for (int i = 0; i < 20 && world.get_shots().empty(); i++) world.tick({});
		REQUIRE(world.get_shots().size() == 1);
		CHECK(world.get_shots()[0].total_ticks == 32);
		run(world, {sim::MoveCommand{.player = 2, .entities = {enemy}, .target = at(18, 20)}}, 31);
		CHECK(world.get_entities()[enemy].hit_points == 100);
		run(world, {}, 2);
		CHECK(world.get_shots().empty());
	};
	SECTION("arrows follow their target")
	{
		World world(setup);
		shoot(world);
		CHECK(world.get_entities()[enemy].hit_points < 100);
	}
	SECTION("stones hit who is there")
	{
		type.splash_radius = Fixed::from_int(1);
		const EntityId neighbor = add_entity(setup, walker, at(18, 9), 2);
		World world(setup);
		shoot(world);
		CHECK(world.get_entities()[enemy].hit_points == 100);
		CHECK(world.get_entities()[neighbor].hit_points < 100);
	}
}

TEST_CASE("tanks attack while they drive")
{
	sim::Setup setup = make_battle();
	sim::EntityType& type = setup.rules.types[archer];
	type.fires_on_the_move = true;
	setup.rules.types[soldier].hit_points = 1000;
	setup.rules.types[soldier].damage = 0;
	const EntityId tank = add_entity(setup, archer, at(5, 10), 1);
	const EntityId enemy = add_entity(setup, soldier, at(15, 13), 2);
	World world(setup);
	const auto drive = [&] { run(world, {sim::MoveCommand{.player = 1, .entities = {tank}, .target = at(30, 10)}}, 270); };
	SECTION("on its own")
	{
		drive();
		CHECK(world.get_entities()[tank].position == at(30, 10));
		CHECK(world.get_entities()[enemy].hit_points < 1000);
	}
	SECTION("not if it is peaceful")
	{
		world.tick(std::vector<Command>{sim::StanceCommand{.player = 1, .entities = {tank}, .stance = sim::Stance::Peaceful}});
		drive();
		CHECK(world.get_entities()[enemy].hit_points == 1000);
	}
}
