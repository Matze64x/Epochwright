#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "sim/world.hpp"

namespace app
{
// What a player has explored and sees. It only decides what is shown; the simulation doesn't know about it.
class FogOfWar
{
public:
	// without a fog, everything is visible
	// and whoever plays doesn't see what enemies hide
	FogOfWar(uint32_t map_size, sim::PlayerId player, bool is_enabled, bool is_playing);

	void update(const sim::World& world);
	// a circle of cells
	void explore(sim::Vec2 center, int64_t radius);
	// moves the brightness towards what is seen now
	void animate(float seconds);

	// for whoever only watches from now on
	void disable();

	// shows everything for a while
	void reveal(bool is_all_shown) { is_revealed = is_all_shown; }

	bool is_enabled() const { return enabled; }
	bool is_visible(sim::EntityId entity) const { return visible_entities[entity]; }
	// not only remembered
	bool is_seen_now(const sim::Entity& entity) const { return !enabled || is_cell_visible(uint32_t(entity.position.x.floor()), uint32_t(entity.position.y.floor())); }
	const std::vector<bool>& get_visible_entities() const { return visible_entities; }
	bool is_explored(uint32_t x, uint32_t y) const { return !enabled || is_revealed || cells[y * map_size + x] != Cell::Unknown; }
	bool is_cell_visible(uint32_t x, uint32_t y) const { return !enabled || is_revealed || cells[y * map_size + x] == Cell::Visible; }
	// per cell of the map's square, from 0 to 1; empty without a fog
	std::span<const float> get_brightness() const { return brightness; }
	float get_brightness(sim::Vec2 position) const;

private:
	enum class Cell : uint8_t
	{
		Unknown,
		Explored,
		Visible
	};

	uint32_t map_size;
	sim::PlayerId player;
	bool enabled;
	bool is_playing;
	bool is_revealed = false;
	std::vector<Cell> cells;
	std::vector<float> brightness;
	std::vector<bool> visible_entities;
	// what doesn't move stays on the map once it was seen
	std::vector<bool> seen_entities;

	void uncover(sim::Vec2 center, int64_t radius, Cell cell);
	static float get_brightness(Cell cell);
};
} // namespace app
