#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "sim/command.hpp"
#include "sim/fixed.hpp"
#include "sim/nav_grid.hpp"
#include "sim/path_search.hpp"

namespace sim
{
constexpr int64_t ticks_per_second = 20;

enum class Medium : uint8_t
{
	Land,
	Water,
	Air
};

struct EntityType
{
	Medium medium = Medium::Land;
	// cells per tick; 0 for what never moves
	Fixed speed;
	// how far it turns per tick, in radians
	Fixed turn_rate;
	Fixed radius;
	// How many cells in each direction it blocks for others; 0 if they can walk over it. Only for what never moves.
	uint32_t obstacle_size = 0;
};

struct Entity
{
	uint32_t type = 0;
	PlayerId player = 0;
	// in cells
	Vec2 position;
	// of length 1
	Vec2 facing;
	// of the previous tick, to draw the time between them
	Vec2 previous_position;
	Vec2 previous_facing;

	bool is_moving = false;
	// where it is going in the end, and which point on the way it is heading for
	Vec2 destination;
	Vec2 waypoint;
	// the cells that lead to the destination; those before path_position are behind it
	std::vector<CellIndex> path;
	uint32_t path_position = 0;
	// to notice that it is stuck: how close it came to the waypoint, and when
	Fixed closest_distance;
	uint32_t ticks_since_closest = 0;
	uint32_t failed_attempts = 0;
};

struct Setup
{
	struct Entity
	{
		uint32_t type = 0;
		PlayerId player = 0;
		Vec2 position;
		Vec2 facing;
	};

	uint32_t map_size = 0;
	std::vector<Terrain> terrain;
	std::vector<EntityType> types;
	std::vector<Entity> entities;
};

// The state of a game. It only changes with tick(), and the same setup and commands lead to the same state on every machine.
class World
{
public:
	// throws a std::invalid_argument if the setup contradicts itself
	explicit World(const Setup& setup);

	void tick(std::span<const Command> commands);
	uint64_t get_tick_count() const { return tick_count; }
	std::span<const Entity> get_entities() const { return entities; }
	const EntityType& get_type(const Entity& entity) const { return types[entity.type]; }
	const NavGrid& get_grid() const { return grid; }
	// of the whole state including the setup, to compare games
	uint64_t get_hash() const;

private:
	uint64_t tick_count = 0;
	uint64_t setup_hash;
	std::vector<EntityType> types;
	std::vector<Entity> entities;
	NavGrid grid;

	// the rest can be derived from the above
	// those that can move
	std::vector<EntityId> movable_entities;
	Fixed max_radius;
	PathSearch path_search;
	// the movable entities per cell, as a range of sorted_entities
	std::vector<uint32_t> first_in_cell;
	std::vector<EntityId> sorted_entities;
	std::vector<Vec2> pushes;

	void execute(const MoveCommand& command);
	void execute(const StopCommand& command);
	// the movable ones among them that the player owns, each once
	std::vector<EntityId> select_entities(PlayerId player, std::span<const EntityId> ids) const;
	void move_group(std::span<const EntityId> group, uint32_t area, Vec2 target);
	void send(Entity& entity, Vec2 destination, std::vector<CellIndex> path);
	void stop(Entity& entity);
	void choose_waypoint(Entity& entity);
	void find_new_path(Entity& entity);
	void move(Entity& entity);
	void separate_entities();
	bool can_stand_at(const EntityType& type, Vec2 position) const;
};
} // namespace sim
