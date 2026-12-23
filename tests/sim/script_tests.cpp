#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "sim/replay.hpp"
#include "sim/test_map.hpp"
#include "sim/world.hpp"

using sim::Command;
using sim::EntityId;
using sim::Fixed;
using sim::Script;
using sim::World;
using Condition = sim::Script::Condition;
using Effect = sim::Script::Effect;

namespace
{
constexpr uint32_t second = uint32_t(sim::ticks_per_second);
constexpr uint32_t first = 1 << 1;
constexpr uint32_t other = 1 << 2;

struct Types
{
	uint32_t soldier;
	uint32_t building;
	uint32_t ship;
};

// a soldier of each player, far from each other
sim::Setup make_mission(Types& types)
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
	soldier.attack_range = Fixed::from_int(1);
	soldier.sight_range = Fixed::from_int(6);
	soldier.ticks_between_attacks = second;
	soldier.population = 1;
	types.soldier = add(soldier);
	types.building = add({.size = 2, .is_obstacle = true, .hit_points = 1000, .is_building = true});
	sim::EntityType transport = walker_type;
	transport.hit_points = 100;
	transport.capacity = 4;
	types.ship = add(transport);
	for (auto& row : setup.rules.weapon_percentages) row.fill(100);
	setup.rules.max_population = 20;
	setup.rules.techs = {{.type = types.soldier, .costs = {50, 0, 0, 20, 0}, .ticks = 30 * second, .first_epoch = 0, .last_epoch = 9, .producers = {types.building}}};
	setup.players = {{}, {.team = 1, .resources = {100, 100, 100, 100, 100}}, {.team = 2, .resources = {100, 100, 100, 100, 100}}};
	setup.entities = {{.type = types.soldier, .player = 1, .position = at(5, 5), .facing = at(1, 0)}, {.type = types.soldier, .player = 2, .position = at(30, 30), .facing = at(1, 0)}};
	setup.script.emplace();
	return setup;
}

uint32_t add_selector(Script& script, const Script::Selector& selector)
{
	script.selectors.push_back(selector);
	return uint32_t(script.selectors.size() - 1);
}

uint32_t add_condition(Script& script, const Condition& condition)
{
	script.conditions.push_back(condition);
	return uint32_t(script.conditions.size() - 1);
}

uint32_t add_effect(Script& script, const Effect& effect)
{
	script.effects.push_back(effect);
	return uint32_t(script.effects.size() - 1);
}

// fires as soon as the condition is met
uint32_t add_trigger(Script& script, std::vector<Script::Trigger::Condition> conditions, std::vector<Script::Trigger::Effect> effects)
{
	script.triggers.push_back({.conditions = std::move(conditions), .effects = std::move(effects)});
	return uint32_t(script.triggers.size() - 1);
}

void run(World& world, uint32_t seconds)
{
	for (uint32_t i = 0; i < seconds * second; i++) world.tick({});
}
} // namespace

TEST_CASE("a trigger fires once when its condition is met")
{
	Types types;
	sim::Setup setup = make_mission(types);
	Script& script = *setup.script;
	script.areas = {{.first = at(10, 0), .last = at(20, 20), .ground = std::nullopt}};
	const uint32_t inside = add_selector(script, {.players = first, .area_test = Script::Test::Yes, .area = 0});
	const uint32_t arrival = add_condition(script, {.kind = Condition::Kind::Exists, .selector = inside});
	const uint32_t gift = add_effect(script, {.kind = Effect::Kind::SetPlayerValue, .players = first, .player_value = Script::PlayerValue::Resource, .value_index = 3, .operation = Script::Operation::Add, .value = 500});
	add_trigger(script, {{.condition = arrival}}, {{.delay_ticks = 2 * second, .effect = gift}});
	World world(setup);
	run(world, 3);
	CHECK_FALSE(world.get_script_state().triggers[0].has_fired);
	const std::vector<Command> commands{sim::MoveCommand{.player = 1, .entities = {0}, .target = at(15, 5)}};
	world.tick(commands);
	uint32_t ticks = 0;
	while (!world.get_script_state().triggers[0].has_fired && ticks++ < 60 * second) world.tick({});
	REQUIRE(world.get_script_state().triggers[0].has_fired);
	CHECK(world.get_entities()[0].position.x >= Fixed::from_int(10));
	// the delay
	CHECK(world.get_players()[1].resources[3] == 100);
	run(world, 3);
	CHECK(world.get_players()[1].resources[3] == 600);
	run(world, 10);
	CHECK(world.get_players()[1].resources[3] == 600);
	CHECK(world.get_script_state().events.size() == 1);
}

TEST_CASE("conditions are combined and can be negated")
{
	Types types;
	sim::Setup setup = make_mission(types);
	Script& script = *setup.script;
	const uint32_t early = add_condition(script, {.kind = Condition::Kind::Time, .first_second = 0, .last_second = 2});
	const uint32_t never = add_condition(script, {});
	const uint32_t nothing = add_effect(script, {});
	const auto add = [&](std::vector<Script::Trigger::Condition> conditions) { return add_trigger(script, std::move(conditions), {{.effect = nothing}}); };
	const uint32_t both = add({{.condition = early}, {.condition = never}});
	const uint32_t any = add({{.condition = never}, {.previous = Script::Trigger::Operator::Or, .condition = early}});
	const uint32_t negated = add({{.is_negated = true, .condition = never}, {.condition = early}});
	const uint32_t late = add({{.is_negated = true, .condition = early}});
	World world(setup);
	run(world, 1);
	const std::vector<sim::ScriptState::Trigger>& triggers = world.get_script_state().triggers;
	CHECK_FALSE(triggers[both].has_fired);
	CHECK(triggers[any].has_fired);
	CHECK(triggers[negated].has_fired);
	CHECK_FALSE(triggers[late].has_fired);
	run(world, 4);
	CHECK(triggers[late].has_fired);
}

TEST_CASE("triggers control other triggers, repeat and wait")
{
	Types types;
	sim::Setup setup = make_mission(types);
	Script& script = *setup.script;
	const uint32_t count = add_effect(script, {.kind = Effect::Kind::SetPlayerValue, .players = first, .player_value = Script::PlayerValue::Variable, .operation = Script::Operation::Add, .value = 1});
	const uint32_t looping = add_trigger(script, {}, {{.effect = count}});
	script.triggers[looping].is_on = false;
	script.triggers[looping].is_looping = true;
	const uint32_t start = add_effect(script, {.kind = Effect::Kind::TurnOn, .trigger = looping});
	const uint32_t stop = add_effect(script, {.kind = Effect::Kind::TurnOff, .trigger = looping});
	const uint32_t switches = add_trigger(script, {}, {{.delay_ticks = 5 * second, .effect = start}, {.delay_ticks = 20 * second, .effect = stop}});
	script.triggers[switches].ticks = 3 * second;
	World world(setup);
	run(world, 2);
	CHECK_FALSE(world.get_script_state().triggers[switches].has_fired);
	run(world, 5);
	CHECK(world.get_script_state().triggers[switches].has_fired);
	CHECK(world.get_script_state().players[1].variables[0] == 0);
	run(world, 17);
	const uint32_t repeated = world.get_script_state().players[1].variables[0];
	CHECK(repeated > 5);
	run(world, 10);
	CHECK(world.get_script_state().players[1].variables[0] == repeated);
}

TEST_CASE("effects create, change and remove units")
{
	Types types;
	sim::Setup setup = make_mission(types);
	Script& script = *setup.script;
	script.areas = {{.first = at(20, 5), .last = at(24, 9), .ground = std::nullopt}};
	const uint32_t created = add_selector(script, {.players = other, .types = std::vector<uint32_t>{types.soldier}, .min_count = 3, .max_count = 3, .area_test = Script::Test::Yes, .area = 0});
	const uint32_t enemy = add_selector(script, {.entities = std::vector<EntityId>{1}});
	const uint32_t own = add_selector(script, {.entities = std::vector<EntityId>{0}});
	const std::vector<uint32_t> effects{
		add_effect(script, {.kind = Effect::Kind::Create, .subject = created}),
		add_effect(script, {.kind = Effect::Kind::SetOwner, .subject = enemy, .other_player = 1}),
		add_effect(script, {.kind = Effect::Kind::SetUnitValue, .subject = own, .unit_value = Script::UnitValue::HitPoints, .value = 30, .is_percentage = true}),
		add_effect(script, {.kind = Effect::Kind::ImproveType, .subject = own, .operation = Script::Operation::Add, .value = 5, .stat = sim::Stat::Damage}),
		add_effect(script, {.kind = Effect::Kind::Freeze, .subject = own})
	};
	const uint32_t removal = add_effect(script, {.kind = Effect::Kind::Remove, .subject = own});
	std::vector<Script::Trigger::Effect> list;
	for (const uint32_t effect : effects) list.push_back({.effect = effect});
	list.push_back({.delay_ticks = 5 * second, .effect = removal});
	add_trigger(script, {}, list);
	World world(setup);
	run(world, 1);
	CHECK(world.find_selected(created).size() == 3);
	CHECK(world.get_entities()[1].player == 1);
	CHECK(world.get_players()[1].population == 2);
	CHECK(world.get_players()[2].population == 3);
	CHECK(world.get_entities()[0].hit_points == 30);
	CHECK(world.get_type(1, types.soldier).damage == 15);
	const sim::Vec2 position = world.get_entities()[0].position;
	const std::vector<Command> commands{sim::MoveCommand{.player = 1, .entities = {0}, .target = at(15, 5)}};
	world.tick(commands);
	run(world, 2);
	CHECK(world.get_entities()[0].position == position);
	run(world, 4);
	CHECK_FALSE(world.get_entities()[0].is_alive);
}

TEST_CASE("the script decides who wins and who is whose enemy")
{
	Types types;
	sim::Setup setup = make_mission(types);
	// the second player starts with nothing
	setup.entities.pop_back();
	setup.players[1].enemies = {false, false, true};
	setup.players[2].enemies = {false, false, false};
	Script& script = *setup.script;
	const uint32_t peace = add_effect(script, {.kind = Effect::Kind::SetAllies, .players = first, .other_player = 2});
	const uint32_t victory = add_effect(script, {.kind = Effect::Kind::Win, .players = first});
	add_trigger(script, {}, {{.delay_ticks = 3 * second, .effect = peace}, {.delay_ticks = 20 * second, .effect = victory}});
	World world(setup);
	CHECK(world.are_enemies(1, 2));
	CHECK_FALSE(world.are_enemies(2, 1));
	run(world, 10);
	CHECK_FALSE(world.are_enemies(1, 2));
	CHECK_FALSE(world.get_players()[2].is_defeated);
	CHECK_FALSE(world.get_winner());
	run(world, 15);
	CHECK(world.get_winner() == 1u);
}

TEST_CASE("a script can allow and forbid technologies")
{
	Types types;
	sim::Setup setup = make_mission(types);
	setup.players[1].forbidden_techs = {0};
	Script& script = *setup.script;
	const uint32_t allowed = add_effect(script, {.kind = Effect::Kind::AllowTech, .players = first, .tech = 0});
	const uint32_t forbidden = add_effect(script, {.kind = Effect::Kind::ForbidTech, .players = other, .tech = 0});
	add_trigger(script, {}, {{.delay_ticks = 2 * second, .effect = allowed}, {.delay_ticks = 2 * second, .effect = forbidden}});
	World world(setup);
	const sim::Tech& tech = world.get_rules().techs[0];
	CHECK_FALSE(world.is_available(1, tech, types.building));
	CHECK(world.is_available(2, tech, types.building));
	run(world, 4);
	CHECK(world.is_available(1, tech, types.building));
	CHECK_FALSE(world.is_available(2, tech, types.building));
}

TEST_CASE("units that patrol go back and forth")
{
	Types types;
	sim::Setup setup = make_mission(types);
	Script& script = *setup.script;
	script.areas = {{.first = at(12, 4), .last = at(14, 6), .ground = std::nullopt}};
	const uint32_t own = add_selector(script, {.entities = std::vector<EntityId>{0}});
	const uint32_t patrol = add_effect(script, {.kind = Effect::Kind::Go, .subject = own, .area = 0, .mode = Script::GoMode::Patrol});
	add_trigger(script, {}, {{.effect = patrol}});
	World world(setup);
	uint32_t turns = 0;
	bool was_there = false;
	for (uint32_t i = 0; i < 120 * second; i++)
	{
		world.tick({});
		const bool is_there = world.get_entities()[0].position.x > Fixed::from_int(9);
		if (is_there != was_there) turns++;
		was_there = is_there;
	}
	CHECK(turns >= 3);
}

TEST_CASE("units can start inside a transport")
{
	Types types;
	sim::Setup setup = make_mission(types);
	setup.entities.push_back({.type = types.ship, .player = 1, .position = at(10, 10), .facing = at(1, 0)});
	setup.entities[0].carrier = 2;
	World world(setup);
	CHECK(world.get_entities()[0].carrier == 2u);
	CHECK(world.get_entities()[2].passengers == std::vector<EntityId>{0});
	CHECK(world.get_players()[1].population == 1);
	setup.entities[0].carrier = 9;
	CHECK_THROWS_AS(World(setup), std::invalid_argument);
}

TEST_CASE("resources can be given to another player")
{
	Types types;
	World world(make_mission(types));
	const std::vector<Command> commands{sim::TributeCommand{.player = 1, .receiver = 2, .resource = 3, .amount = 70}, sim::TributeCommand{.player = 1, .receiver = 2, .resource = 3, .amount = 70}, sim::TributeCommand{.player = 1, .receiver = 9, .resource = 3, .amount = 1}};
	world.tick(commands);
	CHECK(world.get_players()[1].resources[3] == 0);
	CHECK(world.get_players()[2].resources[3] == 200);
	CHECK(world.get_script_state().players[2].tribute[3] == 100);
}

TEST_CASE("a script that refers to nothing is rejected")
{
	Types types;
	sim::Setup setup = make_mission(types);
	add_trigger(*setup.script, {}, {{.effect = 3}});
	CHECK_THROWS_AS(World(setup), std::invalid_argument);
	setup.script->triggers.clear();
	add_effect(*setup.script, {.kind = Effect::Kind::Kill, .subject = 0});
	CHECK_THROWS_AS(World(setup), std::invalid_argument);
}

TEST_CASE("a replay of a mission gives the same game")
{
	Types types;
	sim::Setup setup = make_mission(types);
	Script& script = *setup.script;
	const uint32_t own = add_selector(script, {.players = first, .max_count = 9, .selection_test = Script::Test::Yes});
	const uint32_t selected = add_condition(script, {.kind = Condition::Kind::Exists, .selector = own});
	add_trigger(script, {{.condition = selected}}, {{.effect = add_effect(script, {.kind = Effect::Kind::Kill, .subject = own})}});
	sim::Recorder game(setup, "mission:test");
	for (uint32_t i = 0; i < 20 * second; i++)
	{
		std::vector<Command> commands;
		if (i == 5 * second) commands = {sim::SelectCommand{.player = 1, .entities = {0}}, sim::TributeCommand{.player = 2, .receiver = 1, .resource = 0, .amount = 10}};
		game.tick(std::move(commands));
	}
	CHECK_FALSE(game.get_world().get_entities()[0].is_alive);
	CHECK_FALSE(sim::find_difference(setup, game.get_replay()));
}
