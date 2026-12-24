#include <algorithm>
#include <iterator>
#include <variant>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "ai/computer_player.hpp"
#include "sim/world.hpp"

using sim::Fixed;
using sim::Tech;
using sim::World;

namespace
{
enum Type : uint32_t
{
	Worker,
	Soldier,
	Center,
	Barracks,
	Bush,
	Tree,
	GoldMine
};

constexpr uint32_t map_size = 60;

void add_entity(sim::Setup& setup, Type type, sim::PlayerId player, int64_t x, int64_t y)
{
	const Fixed offset = setup.rules.types[type].size == 2 ? Fixed() : Fixed::from_ratio(1, 2);
	setup.entities.push_back({.type = type, .player = player, .position = {Fixed::from_int(x) + offset, Fixed::from_int(y) + offset}, .facing = {Fixed::from_int(1), Fixed()}});
}

// two towns with everything that they need next to them
sim::Setup make_setup()
{
	sim::Setup setup{.map_size = map_size, .terrain = std::vector<sim::Terrain>(std::size_t(map_size) * map_size, sim::Terrain::Land), .rules = {}, .players = {}, .entities = {}};
	const sim::EntityType unit{.speed = Fixed::from_ratio(1, 10), .turn_rate = Fixed::from_ratio(1, 2), .radius = Fixed::from_ratio(1, 4), .hit_points = 50, .damage = 2, .attack_range = Fixed::from_ratio(1, 2), .ticks_between_attacks = 20, .sight_range = Fixed::from_int(8), .population = 1};
	sim::EntityType worker = unit;
	worker.is_worker = true;
	sim::EntityType soldier = unit;
	soldier.damage = 15;
	const sim::EntityType building{.size = 2, .is_obstacle = true, .hit_points = 300, .is_building = true};
	sim::EntityType center = building;
	center.accepts.fill(true);
	const auto make_resource = [](sim::Resource resource) { return sim::EntityType{.size = 1, .is_obstacle = true, .resource = resource, .resource_amount = 5000}; };
	setup.rules.types = {worker, soldier, center, building, make_resource(sim::Resource::Food), make_resource(sim::Resource::Wood), make_resource(sim::Resource::Gold)};
	setup.rules.family_percentages = {{100}};
	setup.rules.techs = {
		Tech{.type = Worker, .costs = {50, 0, 0, 0, 0}, .ticks = 200, .first_epoch = 0, .last_epoch = 9, .producers = {Center}},
		Tech{.type = Barracks, .costs = {0, 100, 0, 0, 0}, .ticks = 200, .first_epoch = 0, .last_epoch = 9, .producers = {Worker}},
		Tech{.type = Soldier, .costs = {30, 0, 0, 30, 0}, .ticks = 200, .first_epoch = 0, .last_epoch = 9, .producers = {Barracks}},
		Tech{.type = std::nullopt, .costs = {300, 0, 0, 0, 0}, .ticks = 200, .first_epoch = 0, .last_epoch = 0, .producers = {Center}}
	};
	setup.players = {{}, {.team = 1, .epoch = 0, .resources = {200, 200, 0, 100, 0}}, {.team = 2, .epoch = 0, .resources = {200, 200, 0, 100, 0}}};
	for (const sim::PlayerId player : {sim::PlayerId(1), sim::PlayerId(2)})
	{
		const int64_t town = player == 1 ? 14 : 46;
		add_entity(setup, Center, player, town, town);
		for (int64_t i = 0; i < 4; i++) add_entity(setup, Worker, player, town - 2 + i, town - 3);
		add_entity(setup, Bush, 0, town + 5, town);
		add_entity(setup, Tree, 0, town - 6, town);
		add_entity(setup, GoldMine, 0, town, town + 6);
	}
	return setup;
}

World play(std::vector<ai::ComputerPlayer> computers, uint32_t minutes, const sim::Setup& setup = make_setup())
{
	World world(setup);
	for (uint32_t i = 0; i < minutes * 60 * uint32_t(sim::ticks_per_second) && !world.get_winner(); i++)
	{
		std::vector<sim::Command> commands;
		for (ai::ComputerPlayer& computer : computers) std::ranges::copy(computer.play(world), std::back_inserter(commands));
		world.tick(commands);
	}
	return world;
}

int count(const World& world, sim::PlayerId player, Type type)
{
	return int(std::ranges::count_if(world.get_entities(), [&](const sim::Entity& entity) { return entity.is_alive && entity.player == player && entity.type == type; }));
}
} // namespace

TEST_CASE("the computer builds up a town with an army and gets to the next epoch")
{
	const World world = play({ai::ComputerPlayer(1, ai::Difficulty::Normal, 1)}, 6);
	CHECK(count(world, 1, Worker) >= 12);
	CHECK(count(world, 1, Soldier) >= 3);
	CHECK(count(world, 1, Barracks) >= 1);
	CHECK(world.get_players()[1].epoch == 1);
}

TEST_CASE("the others work although somebody is locked in")
{
	sim::Setup setup = make_setup();
	const auto worker = std::ranges::find_if(setup.entities, [](const auto& entity) { return entity.type == Worker && entity.player == 1; });
	worker->position = {Fixed::from_ratio(3, 2), Fixed::from_ratio(3, 2)};
	for (int64_t i = 0; i < 9; i++)
	{
		if (i != 4) add_entity(setup, Tree, 0, i % 3, i / 3);
	}
	const World world = play({ai::ComputerPlayer(1, ai::Difficulty::Normal, 1)}, 6, setup);
	CHECK(count(world, 1, Worker) >= 12);
	CHECK(count(world, 1, Barracks) >= 1);
}

TEST_CASE("the computer changes the orders of whoever has played before")
{
	sim::Setup setup = make_setup();
	add_entity(setup, Soldier, 1, 20, 20);
	const sim::EntityId soldier = sim::EntityId(setup.entities.size() - 1);
	World world(setup);
	world.tick(std::vector<sim::Command>{sim::StanceCommand{.player = 1, .entities = {soldier}, .stance = sim::Stance::Peaceful}});
	ai::ComputerPlayer computer(1, ai::Difficulty::Normal, 1);
	for (int i = 0; i < 100; i++) world.tick(computer.play(world));
	CHECK(world.get_entities()[soldier].stance == sim::Stance::Guard);
}

TEST_CASE("every difficulty defeats somebody who does nothing")
{
	for (const ai::Difficulty difficulty : {ai::Difficulty::Easy, ai::Difficulty::Normal, ai::Difficulty::Hard})
	{
		CAPTURE(int(difficulty));
		CHECK(play({ai::ComputerPlayer(1, difficulty, 5)}, 40).get_winner() == 1);
	}
}

TEST_CASE("the computer plays the same way for the same seed")
{
	const auto play_both = [](uint32_t seed) { return play({ai::ComputerPlayer(1, ai::Difficulty::Hard, seed), ai::ComputerPlayer(2, ai::Difficulty::Normal, seed + 1)}, 5).get_hash(); };
	CHECK(play_both(3) == play_both(3));
	CHECK(play_both(3) != play_both(4));
}

TEST_CASE("the computer bombs others, who defend themselves against it")
{
	sim::Setup setup = make_setup();
	// soldiers can't hit planes
	constexpr uint32_t ground_family = 0;
	constexpr uint32_t air_family = 1;
	constexpr uint32_t usual_class = 0;
	constexpr uint32_t anti_air_class = 1;
	setup.rules.family_percentages = {{100, 100}, {0, 100}};
	const uint32_t airport = uint32_t(setup.rules.types.size());
	const uint32_t bomber = airport + 1;
	const uint32_t anti_air_gun = airport + 2;
	sim::EntityType airport_type = setup.rules.types[Barracks];
	airport_type.hangar_capacity = 6;
	sim::EntityType bomber_type = setup.rules.types[Soldier];
	bomber_type.medium = sim::Medium::Air;
	bomber_type.is_plane = true;
	bomber_type.speed = Fixed::from_ratio(1, 4);
	bomber_type.turn_rate = Fixed::from_ratio(1, 10);
	bomber_type.family = air_family;
	bomber_type.attack_class = usual_class;
	bomber_type.damage = 40;
	bomber_type.ammunition = 4;
	bomber_type.ticks_to_rearm = 20;
	bomber_type.flight_ticks = 1200;
	sim::EntityType gun_type = setup.rules.types[Barracks];
	gun_type.family = ground_family;
	gun_type.damage = 10;
	gun_type.attack_class = anti_air_class;
	gun_type.attack_range = Fixed::from_int(8);
	gun_type.sight_range = Fixed::from_int(8);
	gun_type.ticks_between_attacks = 20;
	for (const sim::EntityType& type : {airport_type, bomber_type, gun_type}) setup.rules.types.push_back(type);
	setup.rules.techs.push_back({.type = airport, .costs = {0, 100, 0, 0, 0}, .ticks = 200, .first_epoch = 0, .last_epoch = 9, .producers = {Worker}});
	setup.rules.techs.push_back({.type = bomber, .costs = {0, 0, 0, 50, 0}, .ticks = 200, .first_epoch = 0, .last_epoch = 9, .producers = {airport}});
	setup.rules.techs.push_back({.type = anti_air_gun, .costs = {0, 50, 0, 0, 0}, .ticks = 200, .first_epoch = 0, .last_epoch = 9, .producers = {Worker}});
	for (sim::Setup::Player& player : setup.players) player.resources = {20000, 20000, 0, 20000, 0};

	World world(setup);
	ai::ComputerPlayer attacker(1, ai::Difficulty::Hard, 3);
	ai::ComputerPlayer defender(2, ai::Difficulty::Normal, 4);
	const auto count_type = [&](uint32_t player, uint32_t type) { return std::ranges::count_if(world.get_entities(), [&](const sim::Entity& entity) { return entity.is_alive && entity.player == player && entity.type == type; }); };
	// the defender has none of their own
	const auto is_airport = [&](const sim::Command& command) { return std::holds_alternative<sim::BuildCommand>(command) && std::get<sim::BuildCommand>(command).tech == 4; };
	bool had_guns_too_early = false;
	int raid_count = 0;
	for (uint32_t i = 0; i < 20 * 60 * uint32_t(sim::ticks_per_second) && !world.get_winner(); i++)
	{
		std::vector<sim::Command> commands = attacker.play(world);
		for (const sim::Command& command : commands)
		{
			const auto* const attack = std::get_if<sim::InteractCommand>(&command);
			if (attack && world.get_entities()[attack->entities[0]].type == bomber) raid_count++;
		}
		std::ranges::copy_if(defender.play(world), std::back_inserter(commands), [&](const sim::Command& command) { return !is_airport(command); });
		had_guns_too_early |= count_type(1, bomber) == 0 && raid_count == 0 && count_type(2, anti_air_gun) > 0;
		world.tick(commands);
		if (raid_count > 0 && count_type(2, anti_air_gun) > 0) break;
	}
	CHECK(!had_guns_too_early);
	CHECK(raid_count > 0);
	CHECK(count_type(2, anti_air_gun) > 0);
	CHECK(count_type(1, anti_air_gun) == 0);
}

TEST_CASE("the computer uses the abilities of its units and buildings")
{
	sim::Setup setup = make_setup();
	setup.players[1].resources = {5000, 5000, 5000, 5000, 5000};
	setup.players[1].civilization.types[Soldier].skills.ability = sim::Ability::Frenzy;
	setup.players[1].civilization.types[Center].skills = {.ability = sim::Ability::LaunchMissile, .ability_type = Soldier};
	for (int64_t i = 0; i < 5; i++)
	{
		add_entity(setup, Soldier, 1, 28 + i, 20);
		add_entity(setup, Soldier, 2, 28 + i, 22);
	}
	World world(setup);
	ai::ComputerPlayer computer(1, ai::Difficulty::Hard, 1);
	bool has_launched = false;
	bool has_frenzy = false;
	for (uint32_t i = 0; i < 60 * uint32_t(sim::ticks_per_second); i++)
	{
		const std::vector<sim::Command> commands = computer.play(world);
		for (const sim::Command& command : commands)
		{
			const sim::AbilityCommand* const use = std::get_if<sim::AbilityCommand>(&command);
			if (!use) continue;
			for (const sim::EntityId id : use->entities)
			{
				if (world.get_entities()[id].type == Center) has_launched = true;
				if (world.get_entities()[id].type == Soldier) has_frenzy = true;
			}
		}
		world.tick(commands);
	}
	CHECK(has_launched);
	CHECK(has_frenzy);
}

TEST_CASE("the computer walls in its town, but not itself")
{
	sim::Setup setup = make_setup();
	setup.players[1].resources = {5000, 5000, 5000, 5000, 0};
	const uint32_t wall = uint32_t(setup.rules.types.size());
	setup.rules.types.push_back({.size = 1, .is_obstacle = true, .hit_points = 500, .is_building = true, .is_wall = true});
	setup.rules.types.push_back({.size = 1, .hit_points = 500, .is_building = true, .is_gate = true});
	for (const uint32_t type : {wall, wall + 1}) setup.rules.techs.push_back({.type = type, .costs = {0, 0, 10, 0, 0}, .ticks = 60, .first_epoch = 0, .last_epoch = 9, .producers = {Worker}});
	setup.rules.max_population = 40;
	// the other town only stands there, so that there is enough time
	setup.rules.types.push_back({.size = 2, .is_obstacle = true, .hit_points = 100000000, .is_building = true});
	setup.rules.techs[0].producers.push_back(wall + 2);
	std::erase_if(setup.entities, [](const auto& entity) { return entity.player == 2; });
	add_entity(setup, Type(wall + 2), 2, 46, 46);

	std::size_t builder_count = 0;
	for (uint32_t seed = 1; seed <= 6; seed++)
	{
		const World world = play({ai::ComputerPlayer(1, ai::Difficulty::Hard, seed)}, 20, setup);
		const int wall_count = count(world, 1, Type(wall));
		if (wall_count == 0) continue;
		builder_count++;
		CHECK(wall_count >= 40);
		CHECK(count(world, 1, Type(wall + 1)) >= 8);
		// from the center to the other town
		const auto center = std::ranges::find_if(world.get_entities(), [](const sim::Entity& entity) { return entity.type == Worker && entity.is_alive; });
		CHECK(world.can_reach(*center, {Fixed::from_int(46), Fixed::from_int(46)}, 1));
	}
	// not everybody likes walls
	CHECK(builder_count >= 2);
	CHECK(builder_count < 6);
}
