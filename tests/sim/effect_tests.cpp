#include <stdexcept>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "sim/test_map.hpp"
#include "sim/world.hpp"

using sim::Aura;
using sim::Command;
using sim::EntityId;
using sim::Fixed;
using sim::ImproveCommand;
using sim::InteractCommand;
using sim::Stat;
using sim::World;

namespace
{
constexpr uint32_t soldier = 4;
constexpr uint32_t priest = 5;
constexpr uint32_t building = 6;
constexpr uint32_t house = 7;

sim::Setup make_town()
{
	sim::Setup setup = make_empty_setup(40);
	sim::EntityType soldier_type = walker_type;
	soldier_type.hit_points = 100;
	soldier_type.damage = 20;
	soldier_type.attack_range = Fixed::from_ratio(1, 2);
	soldier_type.ticks_between_attacks = 1000;
	soldier_type.armor = {10, 0, 0, 0, 0, 0};
	soldier_type.population = 1;
	soldier_type.improvement = 0;
	sim::EntityType priest_type = walker_type;
	priest_type.hit_points = 50;
	priest_type.attack_range = Fixed::from_int(4);
	priest_type.converts = true;
	priest_type.population = 1;
	const sim::EntityType building_type{.size = 2, .is_obstacle = true, .hit_points = 200, .is_building = true};
	sim::EntityType house_type = building_type;
	house_type.size = 1;
	house_type.is_house = true;
	for (const sim::EntityType& type : {soldier_type, priest_type, building_type, house_type}) setup.rules.types.push_back(type);
	sim::Improvement improvement;
	improvement.gains = {50, 20, 10, 0, 40, 10, 0, 0, 0, 0};
	improvement.costs = {200, 100, 100, 100, 50, 50, 0, 0, 0, 0};
	setup.rules.improvements = {improvement};
	setup.rules.techs = {sim::Tech{.type = soldier, .costs = {30, 0, 0, 10, 0}, .ticks = 100, .first_epoch = 0, .last_epoch = 0, .producers = {building}}};
	for (auto& row : setup.rules.weapon_percentages) row.fill(100);
	setup.players = {{.team = 0}, {.team = 1, .epoch = 0, .resources = {1000, 0, 0, 1000, 0}}, {.team = 2, .epoch = 0, .resources = {}}};
	return setup;
}

EntityId add_building(sim::Setup& setup, uint32_t type, int64_t x, int64_t y, sim::PlayerId player)
{
	setup.entities.push_back({.type = type, .player = player, .position = {Fixed::from_int(x), Fixed::from_int(y)}, .facing = {Fixed::from_int(1), {}}});
	return EntityId(setup.entities.size() - 1);
}

void run(World& world, const std::vector<Command>& commands, uint32_t tick_count)
{
	world.tick(commands);
	for (uint32_t i = 1; i < tick_count; i++) world.tick({});
}

ImproveCommand improve(Stat stat, sim::PlayerId player = 1)
{
	return {.player = player, .type = soldier, .stat = uint32_t(stat)};
}
} // namespace

TEST_CASE("improvements change all units of a type and get more expensive")
{
	sim::Setup setup = make_town();
	const EntityId id = add_entity(setup, soldier, at(10, 10), 1);
	const EntityId enemy = add_entity(setup, soldier, at(30, 30), 2);
	World world(setup);
	CHECK(world.get_improvement_costs(1, soldier, std::size_t(Stat::Damage)) == sim::Resources{60, 0, 0, 20, 0});
	CHECK_FALSE(world.get_improvement_costs(1, soldier, std::size_t(Stat::Range)));
	CHECK_FALSE(world.get_improvement_costs(1, building, std::size_t(Stat::Damage)));
	run(world, {improve(Stat::Damage), improve(Stat::Damage), improve(Stat::HitPoints), improve(Stat::Armor), improve(Stat::Speed), improve(Stat::Range)}, 1);
	const sim::EntityType& type = world.get_type(world.get_entities()[id]);
	CHECK(type.damage == 40);
	CHECK(type.hit_points == 120);
	CHECK(world.get_entities()[id].hit_points == 120);
	CHECK(type.armor[0] == 14);
	CHECK(type.speed > setup.rules.types[soldier].speed);
	CHECK(type.attack_range == setup.rules.types[soldier].attack_range);
	// 60 and 120, 30, 15, 30 food
	CHECK(world.get_players()[1].resources[0] == 745);
	CHECK(world.get_type(world.get_entities()[enemy]).damage == 20);
	// can't pay
	run(world, {improve(Stat::Damage, 2)}, 1);
	CHECK(world.get_type(world.get_entities()[enemy]).damage == 20);
}

TEST_CASE("who learns to shoot farther also attacks on its own from there")
{
	for (const bool is_improved : {false, true})
	{
		sim::Setup setup = make_town();
		setup.rules.types[soldier].attack_range = Fixed::from_int(5);
		setup.rules.types[soldier].sight_range = Fixed::from_int(5);
		setup.rules.improvements[0].gains[std::size_t(Stat::Range)] = 50;
		const EntityId id = add_entity(setup, soldier, at(10, 10), 1);
		// the radius of both counts as well
		const EntityId enemy = add_entity(setup, priest, at(17, 10), 2);
		setup.rules.types[priest].attack_range = Fixed::from_int(1);
		World world(setup);
		run(world, {sim::StanceCommand{.player = 1, .entities = {id}, .stance = sim::Stance::Hold}}, 1);
		if (is_improved) run(world, {improve(Stat::Range)}, 1);
		run(world, {}, 60);
		CHECK((world.get_entities()[enemy].hit_points < 50) == is_improved);
		CHECK(world.get_entities()[id].position == at(10, 10));
	}
}

TEST_CASE("there is a limit to improvements")
{
	World world([]
	{
		sim::Setup setup = make_town();
		setup.players[1].resources = {1000000, 0, 0, 1000000, 0};
		return setup;
	}());
	run(world, std::vector<Command>(20, improve(Stat::Damage)), 1);
	CHECK(world.get_players()[1].improvement_levels.at(soldier)[0] == 5);
	run(world, std::vector<Command>(20, improve(Stat::HitPoints)), 1);
	run(world, {improve(Stat::Speed)}, 1);
	CHECK(world.get_players()[1].improvement_levels.at(soldier) == std::array<uint8_t, sim::stat_count>{5, 5});
}

TEST_CASE("buildings can learn to train faster")
{
	sim::Setup setup = make_town();
	sim::Improvement improvement;
	improvement.gains[std::size_t(Stat::Training)] = 25;
	improvement.costs[std::size_t(Stat::Training)] = 100;
	setup.rules.improvements.push_back(improvement);
	setup.rules.types[building].improvement = 1;
	setup.rules.techs.push_back({.type = building, .costs = {50, 0, 0, 0, 0}, .ticks = 100, .first_epoch = 0, .last_epoch = 0, .producers = {soldier}});
	const EntityId first = add_building(setup, building, 10, 10, 1);
	World world(setup);
	const sim::Tech& tech = setup.rules.techs[0];
	CHECK(world.get_ticks(1, tech, building) == 100);
	run(world, {ImproveCommand{.player = 1, .type = building, .stat = uint32_t(Stat::Training)}}, 1);
	CHECK(world.get_players()[1].resources[0] == 950);
	CHECK(world.get_ticks(1, tech, building) == 80);
	CHECK(world.get_ticks(2, tech, building) == 100);
	const std::size_t count = world.get_entities().size();
	run(world, {sim::TrainCommand{.player = 1, .building = first, .tech = 0}}, 79);
	CHECK(world.get_entities().size() == count);
	run(world, {}, 2);
	CHECK(world.get_entities().size() == count + 1);
}

TEST_CASE("a healing aura heals friends within its range")
{
	sim::Setup setup = make_town();
	setup.rules.types[building].auras = {{.kind = Aura::Kind::Healing, .range = Fixed::from_int(3), .amount = 2, .medium = sim::Medium::Land}};
	add_building(setup, building, 10, 10, 1);
	const EntityId attacker = add_entity(setup, soldier, at(12, 10), 2);
	const EntityId close = add_entity(setup, soldier, at(12, 11), 1);
	const EntityId far = add_entity(setup, soldier, at(25, 25), 1);
	const EntityId far_attacker = add_entity(setup, soldier, at(26, 25), 2);
	World world(setup);
	run(world, {InteractCommand{.player = 2, .entities = {attacker}, .target = close}, InteractCommand{.player = 2, .entities = {far_attacker}, .target = far}}, 1);
	// it heals once per second, for the first time in the first tick
	REQUIRE(world.get_entities()[close].hit_points == 92);
	run(world, {}, 60);
	CHECK(world.get_entities()[close].hit_points == 98);
	CHECK(world.get_entities()[far].hit_points == 90);
	run(world, {}, 200);
	CHECK(world.get_entities()[close].hit_points == 100);
}

TEST_CASE("houses around a town center raise the morale")
{
	sim::Setup setup = make_town();
	setup.rules.types[building].auras = {{.kind = Aura::Kind::TownMorale, .range = Fixed::from_int(8)}};
	add_building(setup, building, 10, 10, 1);
	const EntityId defender = add_entity(setup, soldier, at(14, 10), 1);
	const EntityId attacker = add_entity(setup, soldier, at(15, 10), 2);
	const std::vector<Command> attack{InteractCommand{.player = 2, .entities = {attacker}, .target = defender}};
	World poor_town(setup);
	CHECK(poor_town.get_morale(poor_town.get_entities()[defender]) == 0);
	run(poor_town, attack, 1);
	CHECK(poor_town.get_entities()[defender].hit_points == 90);
	for (int64_t i = 0; i < 7; i++) setup.entities.push_back({.type = house, .player = 1, .position = at(5 + i, 5), .facing = {Fixed::from_int(1), {}}});
	World town(setup);
	CHECK(town.get_morale(town.get_entities()[defender]) == 5);
	CHECK(town.get_morale(town.get_entities()[attacker]) == 0);
	run(town, attack, 1);
	// 20 / 1.5 - 10
	CHECK(town.get_entities()[defender].hit_points == 97);
}

TEST_CASE("a priest converts an enemy unless something protects it")
{
	sim::Setup setup = make_town();
	const EntityId priest_id = add_entity(setup, priest, at(10, 10), 1);
	const EntityId target = add_entity(setup, soldier, at(16, 10), 2);
	const EntityId other = add_entity(setup, soldier, at(16, 12), 2);
	const std::vector<Command> convert{InteractCommand{.player = 1, .entities = {priest_id}, .target = target}};
	World world(setup);
	run(world, convert, 200);
	CHECK(world.get_entities()[target].player == 1);
	CHECK(world.get_players()[1].population == 2);
	CHECK(world.get_players()[2].population == 1);
	// has to rest first
	run(world, {InteractCommand{.player = 1, .entities = {priest_id}, .target = other}}, 200);
	CHECK(world.get_entities()[other].player == 2);
	run(world, {}, 600);
	CHECK(world.get_entities()[other].player == 1);

	setup.rules.types[building].auras = {{.kind = Aura::Kind::Protection, .range = Fixed::from_int(8)}};
	add_building(setup, building, 20, 10, 2);
	World protected_world(setup);
	run(protected_world, convert, 300);
	CHECK(protected_world.get_entities()[target].player == 2);
}

TEST_CASE("a wonder wins the game after some time")
{
	sim::Setup setup = make_town();
	setup.rules.types[house].is_wonder = true;
	setup.rules.ticks_to_wonder_victory = 100;
	add_building(setup, house, 10, 10, 2);
	add_entity(setup, soldier, at(16, 12), 1);
	World world(setup);
	run(world, {}, 90);
	CHECK_FALSE(world.get_winner());
	run(world, {}, 20);
	CHECK(world.get_winner() == 2);
}

TEST_CASE("a setup with an unknown improvement is rejected")
{
	sim::Setup setup = make_town();
	setup.rules.improvements.clear();
	CHECK_THROWS_AS(World(setup), std::invalid_argument);
}

TEST_CASE("priests convert priests and buildings only after research")
{
	sim::Setup setup = make_town();
	setup.players[2].resources = {30, 0, 0, 10, 0};
	const EntityId priest_id = add_entity(setup, priest, at(10, 10), 1);
	const EntityId other_priest = add_entity(setup, priest, at(12, 16), 2);
	const EntityId barracks = add_building(setup, building, 16, 10, 2);
	const std::vector<Command> commands{InteractCommand{.player = 1, .entities = {priest_id}, .target = barracks}, sim::TrainCommand{.player = 2, .building = barracks, .tech = 0}};
	World usual_world(setup);
	run(usual_world, commands, 90);
	CHECK(usual_world.get_entities()[barracks].player == 2);
	CHECK(!usual_world.can_attack(usual_world.get_entities()[priest_id], usual_world.get_entities()[barracks]));
	CHECK(!usual_world.can_attack(usual_world.get_entities()[priest_id], usual_world.get_entities()[other_priest]));

	setup.rules.types[priest].converts_buildings = true;
	setup.rules.types[priest].converts_priests = true;
	setup.rules.techs[0].ticks = 1000;
	World world(setup);
	CHECK(world.can_attack(world.get_entities()[priest_id], world.get_entities()[other_priest]));
	run(world, commands, 300);
	CHECK(world.get_entities()[barracks].player == 1);
	// whoever lost it gets back what was to be trained there
	CHECK(world.get_entities()[barracks].queue.empty());
	CHECK(world.get_players()[2].resources[0] == 30);

	setup.rules.types[building].is_wonder = true;
	World wonder_world(setup);
	CHECK(!wonder_world.can_attack(wonder_world.get_entities()[priest_id], wonder_world.get_entities()[barracks]));
}
