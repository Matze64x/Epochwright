#include <array>
#include <functional>
#include <memory>
#include <stdexcept>
#include <utility>

#include <catch2/catch_test_macros.hpp>

#include "sim/mission.hpp"
#include "sim/test_map.hpp"
#include "sim/world.hpp"

using sim::EntityId;
using sim::Fixed;
using sim::MissionControl;
using sim::World;

namespace
{
class TestMission : public sim::Mission
{
public:
	explicit TestMission(std::function<void(MissionControl&)> action) : action(std::move(action)) {}

	void tick(MissionControl& control) override
	{
		if (control.get_world().get_tick_count() == 0) action(control);
	}
	bool is_captured(sim::PlayerId, EntityId, sim::PlayerId) const override { return true; }
	uint64_t get_hash() const override { return 1; }

private:
	std::function<void(MissionControl&)> action;
};

constexpr uint32_t soldier_type = 0;
constexpr uint32_t center_type = 1;

sim::Setup make_setup(std::function<void(MissionControl&)> action)
{
	sim::Setup setup = make_empty_setup(40);
	sim::EntityType soldier = walker_type;
	soldier.hit_points = 100;
	soldier.damage = 50;
	soldier.attack_range = Fixed::from_int(1);
	soldier.sight_range = Fixed::from_int(6);
	soldier.ticks_between_attacks = 10;
	sim::EntityType center{.size = 2, .is_obstacle = true, .hit_points = 200, .is_building = true};
	center.claims_territory = true;
	setup.rules.types = {soldier, center};
	for (auto& row : setup.rules.weapon_percentages) row.fill(100);
	setup.players = {{}, {.team = 1}, {.team = 2}};
	setup.entities = {{.type = soldier_type, .player = 1, .position = at(5, 5), .facing = at(1, 0)}, {.type = center_type, .player = 2, .position = at(20, 20), .facing = at(1, 0)}};
	setup.script.emplace();
	setup.make_mission = [action = std::move(action)] { return std::make_unique<TestMission>(action); };
	return setup;
}

void run(World& world, int ticks)
{
	for (int i = 0; i < ticks; i++) world.tick({});
}
} // namespace

TEST_CASE("a mission makes units, which don't stand on each other")
{
	World world(make_setup([](MissionControl& control)
	{
		const std::optional<EntityId> first = control.create(soldier_type, 1, at(10, 10), at(1, 0));
		const std::optional<EntityId> second = control.create(soldier_type, 1, at(10, 10), at(1, 0));
		REQUIRE((first && second));
		CHECK(control.get_world().get_entities()[*first].position != control.get_world().get_entities()[*second].position);
		// neither a type nor a player that isn't there
		CHECK(!control.create(7, 1, at(10, 10), at(1, 0)));
		CHECK(!control.create(soldier_type, 7, at(10, 10), at(1, 0)));
	}));
	run(world, 1);
	CHECK(world.get_entities().size() == 4);
}

TEST_CASE("in a mission, a center is captured instead of destroyed")
{
	World world(make_setup([](MissionControl& control) { control.interact(std::array{EntityId(0)}, 1); }));
	run(world, 2000);
	CHECK(world.get_entities()[1].is_alive);
	CHECK(world.get_entities()[1].player == 1);
}

TEST_CASE("a mission decides who fights whom")
{
	World world(make_setup([](MissionControl& control)
	{
		CHECK(control.get_world().are_enemies(1, 2));
		control.set_allies(1, 2, true);
	}));
	run(world, 1);
	CHECK(!world.are_enemies(1, 2));
	CHECK(world.are_friends(1, 2));
	CHECK(world.shares_sight(2, 1));
}

TEST_CASE("nobody hurts what a mission protects, and the mission decides who wins")
{
	World world(make_setup([](MissionControl& control)
	{
		control.set_invincible(1, true);
		control.interact(std::array{EntityId(0)}, 1);
		control.win(1);
	}));
	run(world, 2000);
	CHECK(world.get_entities()[1].hit_points == 200);
	CHECK(world.get_winner() == 1);
}

TEST_CASE("a mission needs a script")
{
	sim::Setup setup = make_setup([](MissionControl&) {});
	setup.script.reset();
	CHECK_THROWS_AS(World(setup), std::invalid_argument);
}
