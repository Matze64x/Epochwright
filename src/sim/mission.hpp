#pragma once

#include <cstdint>
#include <optional>
#include <set>
#include <span>
#include <vector>

#include "sim/command.hpp"
#include "sim/fixed.hpp"
#include "sim/rules.hpp"

namespace sim
{
class World;
struct Entity;

// What a mission can do to the world besides commands. What isn't possible is ignored.
class MissionControl
{
public:
	explicit MissionControl(World& world) : world(world) {}

	const World& get_world() const { return world; }

	// At the place or close to it, where nobody stands yet. None if there is no room, or if nobody can be there.
	std::optional<EntityId> create(uint32_t type, PlayerId player, Vec2 position, Vec2 facing);
	// in a transport or hangar, or next to it if it can't be inside
	void put_inside(EntityId id, EntityId carrier);
	// as if an enemy had done it, or without a trace
	void remove(EntityId id);
	// this can kill it
	void harm(EntityId id, uint32_t hit_points);
	void heal(EntityId id);
	void fill_energy(EntityId id);
	void change_owner(EntityId id, PlayerId player);
	void teleport(EntityId id, Vec2 position);

	// Units of any players; each one follows its own.
	void move(std::span<const EntityId> ids, Vec2 target, bool attacks, const Formation& formation = {});
	// back and forth between all of them
	void patrol(std::span<const EntityId> ids, std::span<const Vec2> points);
	// whatever makes sense with the target
	void interact(std::span<const EntityId> ids, EntityId target);
	void guard(std::span<const EntityId> ids, EntityId target);
	void unload(std::span<const EntityId> ids);
	void set_stance(std::span<const EntityId> ids, Stance stance);
	// what the computer player leaves alone
	void set_reserved(EntityId id, bool is_reserved);

	void set_resource(PlayerId player, std::size_t resource, uint32_t amount);
	void set_enemies(PlayerId a, PlayerId b, bool are_enemies);
	// they see what the other one does and can use its land
	void set_allies(PlayerId a, PlayerId b, bool are_allies);
	void allow(PlayerId player, uint32_t tech, bool is_allowed);
	// what it does happens at once, without costs
	void award(PlayerId player, uint32_t tech);
	// that of nature takes it from everybody
	void give_territory(uint32_t territory, PlayerId player);
	// How much damage it does, how long everything takes and what it costs, in percent.
	void set_factors(PlayerId player, uint32_t damage, uint32_t time, uint32_t costs);
	void set_invincible(EntityId id, bool is_invincible);
	void limit_population(PlayerId player, uint32_t max_population);
	// whether a computer plays for it, and whether it attacks others
	void set_active(PlayerId player, bool is_active);
	void set_peaceful(PlayerId player, bool is_peaceful);
	// in cells
	void add_goal(PlayerId player, Vec2 position, Fixed bonus);
	void win(PlayerId player);
	void lose(PlayerId player);

private:
	World& world;
	// where somebody stands or was put in this tick
	std::optional<std::set<uint32_t>> taken_cells;

	bool exists(EntityId id) const;
	std::optional<Vec2> find_room(const EntityType& type, Vec2 position);
};

// A mission whose rules are code instead of a Script. It is a part of the state: the same things have to happen on every machine.
class Mission
{
public:
	virtual ~Mission() = default;

	// at the end of each tick
	virtual void tick(MissionControl& control) = 0;
	// somebody was trained, or killed by a player
	virtual void count_training(const Entity&) {}
	virtual void count_kill(PlayerId, const Entity&) {}
	// before it belongs to the player
	virtual void count_conversion(PlayerId, const Entity&) {}
	// one of its traders has come from or to a market of somebody, who can be the same
	virtual void count_trade(PlayerId, PlayerId) {}
	// whether a building that claims a territory goes to who has defeated it, instead of falling down; the last one is the owner
	virtual bool is_captured(PlayerId, EntityId, PlayerId) const { return false; }
	virtual uint64_t get_hash() const = 0;
};
} // namespace sim
