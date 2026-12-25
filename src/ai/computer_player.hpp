#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>

#include "sim/world.hpp"

namespace ai
{
enum class Difficulty
{
	Easy,
	Normal,
	Hard
};

// what flies and attacks
bool is_aircraft(const sim::EntityType& type);
// before the armor
uint32_t get_damage_percentage(const sim::Rules& rules, const sim::EntityType& attacker, const sim::EntityType& target);

// Plays for a player with the same commands that a human has. It sees the whole map, but follows all other rules.
class ComputerPlayer
{
public:
	ComputerPlayer(sim::PlayerId player, Difficulty difficulty, uint32_t seed);
	sim::PlayerId get_player() const { return player; }

	// Has to be called before every tick; it only thinks now and then.
	std::vector<sim::Command> play(const sim::World& world);

private:
	// what a type is good for in the air or against those who are there
	enum class Role : uint8_t
	{
		Other,
		// planes that attack those on the ground
		Bomber,
		Fighter,
		Helicopter,
		Paratroopers,
		// on the ground
		AntiAir,
		// such as rams, which do nothing against soldiers
		Siege
	};

	struct Overview
	{
		std::vector<sim::EntityId> workers;
		std::vector<sim::EntityId> idle_workers;
		std::array<std::vector<sim::EntityId>, sim::resource_count> gatherers;
		std::vector<sim::EntityId> soldiers;
		// in hangars as well
		std::vector<sim::EntityId> aircraft;
		uint32_t enemy_aircraft_count = 0;
		std::vector<sim::EntityId> docks;
		std::vector<sim::EntityId> fishing_boats;
		std::vector<sim::EntityId> warships;
		std::vector<sim::EntityId> transports;
		std::vector<sim::EntityId> buildings;
		std::vector<sim::EntityId> unfinished_buildings;
		// and gates; the others don't have them
		std::vector<sim::EntityId> walls;
		std::vector<sim::EntityId> unfinished_walls;
		// where the town is
		std::optional<sim::EntityId> center;
		// with those that are about to start
		std::array<uint32_t, sim::resource_count> gatherer_counts{};
		std::vector<uint32_t> building_counts;
		// NavGrid's area of the town, or of somebody if there is no town
		uint32_t home_area = sim::NavGrid::no_area;
		// enemies are only on other islands
		bool needs_transports = false;
	};

	sim::PlayerId player;
	Difficulty difficulty;
	uint32_t random_state;
	uint32_t wave_count = 0;
	uint64_t last_attack_tick = 0;
	uint64_t last_epoch_tick = 0;
	// where the transports go
	std::optional<sim::Vec2> invasion_target;
	uint64_t invasion_tick = 0;
	uint32_t known_epoch = 0;
	uint64_t next_raid_tick = 0;
	// by type
	std::vector<Role> roles;
	// where the town ends; not everybody wants that
	struct WallPlan
	{
		sim::Vec2 center;
		int64_t radius;
	};
	std::optional<WallPlan> walls;
	std::optional<bool> wants_walls;
	// what is left after the commands of this turn
	sim::Resources budget{};

	uint32_t get_random(uint32_t count);
	Overview look_around(const sim::World& world) const;
	void train_workers(const sim::World& world, const Overview& overview, std::vector<sim::Command>& commands);
	void use_abilities(const sim::World& world, const Overview& overview, std::vector<sim::Command>& commands);
	// calamities and the like, where they do enough harm
	void use_powers(const sim::World& world, const Overview& overview, std::vector<sim::Command>& commands);
	std::optional<sim::Vec2> find_power_target(const sim::World& world, const Overview& overview, sim::EntityId user, uint32_t power) const;
	// undoes what a person who has left before had ordered
	void take_over(const sim::World& world, std::vector<sim::Command>& commands) const;
	void trade(const sim::World& world, const Overview& overview, std::vector<sim::Command>& commands);
	// moves somebody to what is missing most
	void rebalance(const sim::World& world, Overview& overview);
	void assign_workers(const sim::World& world, Overview& overview, std::vector<sim::Command>& commands);
	void build(const sim::World& world, Overview& overview, std::vector<sim::Command>& commands);
	std::optional<uint32_t> find_wall_tech(const sim::World& world, uint32_t worker_type, bool is_gate) const;
	void plan_walls(const sim::World& world, const Overview& overview);
	void build_walls(const sim::World& world, Overview& overview, std::vector<sim::Command>& commands);
	bool build_storage(const sim::World& world, Overview& overview, std::vector<sim::Command>& commands);
	void advance(const sim::World& world, const Overview& overview, std::vector<sim::Command>& commands);
	void train_soldiers(const sim::World& world, const Overview& overview, std::vector<sim::Command>& commands);
	// prophets
	void train_traders(const sim::World& world, const Overview& overview, std::vector<sim::Command>& commands);
	void train_casters(const sim::World& world, const Overview& overview, std::vector<sim::Command>& commands);
	void improve_soldiers(const sim::World& world, const Overview& overview, std::vector<sim::Command>& commands);
	void fight(const sim::World& world, const Overview& overview, std::vector<sim::Command>& commands);
	// takes soldiers across the water to the target
	void invade(const sim::World& world, const Overview& overview, std::vector<sim::EntityId> soldiers, sim::EntityId goal, std::vector<sim::Command>& commands);
	// sends out transports that are full, or for which nobody is left
	void send_transports(const sim::World& world, const Overview& overview, std::vector<sim::Command>& commands);
	void sail(const sim::World& world, const Overview& overview, std::vector<sim::Command>& commands);
	uint64_t get_worth(const sim::World& world, const sim::Tech& tech, const std::map<uint32_t, uint32_t>& enemy_counts) const;
	void learn_roles(const sim::World& world);
	uint32_t get_anti_air_goal(const Overview& overview) const;
	uint32_t get_hangar_goal() const;
	void train_aircraft(const sim::World& world, const Overview& overview, std::vector<sim::Command>& commands);
	void fly(const sim::World& world, const Overview& overview, std::vector<sim::Command>& commands);
	std::optional<sim::EntityId> find_raid_target(const sim::World& world, sim::Vec2 start, std::span<const sim::EntityId> attackers);
	std::optional<sim::Vec2> find_dock_place(const sim::World& world, const sim::EntityType& type, sim::Vec2 around, uint32_t land_area);
	bool is_saving(const sim::World& world) const;
	void upgrade(const sim::World& world, const Overview& overview, std::vector<sim::Command>& commands);
	bool can_pay(const sim::World& world, const sim::Tech& tech) const;
	void pay(const sim::World& world, const sim::Tech& tech);
	// for a center that claims another territory, next to what can be mined there; none if there is no free one close to the town
	std::optional<sim::Vec2> find_territory_place(const sim::World& world, const sim::EntityType& type, sim::Vec2 town, uint32_t area);
	std::optional<sim::Vec2> find_place(const sim::World& world, const sim::EntityType& type, sim::Vec2 around, int64_t min_radius, uint32_t area);
	uint32_t get_worker_goal(const sim::World& world) const;
	// how many workers it wants for each resource, relative to each other
	std::array<uint32_t, sim::resource_count> get_gatherer_weights(const sim::World& world) const;
};
} // namespace ai
