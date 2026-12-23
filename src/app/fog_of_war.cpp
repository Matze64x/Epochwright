#include "app/fog_of_war.hpp"

#include <algorithm>

namespace app
{
namespace
{
constexpr float brightness_per_second = 2.5f;
// the ground around buildings and workers without a sight of their own
constexpr int64_t min_sight = 4;
} // namespace

FogOfWar::FogOfWar(uint32_t map_size, sim::PlayerId player, bool is_enabled, bool is_playing) : map_size(map_size), player(player), enabled(is_enabled), is_playing(is_playing)
{
	if (!enabled) return;
	cells.resize(std::size_t(map_size) * map_size, Cell::Unknown);
	brightness.resize(cells.size(), get_brightness(Cell::Unknown));
}

float FogOfWar::get_brightness(Cell cell)
{
	switch (cell)
	{
	case Cell::Unknown: return 0.0f;
	case Cell::Explored: return 0.5f;
	case Cell::Visible: break;
	}
	return 1.0f;
}

void FogOfWar::update(const sim::World& world)
{
	const std::span<const sim::Entity> entities = world.get_entities();
	visible_entities.assign(entities.size(), true);
	const auto is_hidden = [&](const sim::Entity& entity) { return is_playing && entity.is_hidden && world.are_enemies(entity.player, player); };
	for (std::size_t i = 0; i < entities.size() && !enabled; i++) visible_entities[i] = !is_hidden(entities[i]);
	if (!enabled) return;
	std::ranges::replace(cells, Cell::Visible, Cell::Explored);
	const uint32_t team = world.get_players()[player].team;
	for (const sim::Entity& entity : entities)
	{
		if (!entity.is_on_map() || entity.player == 0 || world.get_players()[entity.player].team != team) continue;
		const int64_t sight = std::max(int64_t(world.get_type(entity).sight_range.floor()), min_sight);
		uncover(entity.position, sight, Cell::Visible);
	}
	seen_entities.resize(entities.size(), false);
	for (std::size_t i = 0; i < entities.size(); i++)
	{
		const sim::Entity& entity = entities[i];
		const uint32_t x = uint32_t(std::clamp<int64_t>(entity.position.x.floor(), 0, map_size - 1));
		const uint32_t y = uint32_t(std::clamp<int64_t>(entity.position.y.floor(), 0, map_size - 1));
		const bool is_seen_now = is_cell_visible(x, y);
		if (is_seen_now) seen_entities[i] = true;
		const bool is_fixed = world.get_type(entity).speed == sim::Fixed();
		// nature that doesn't move is part of the landscape
		visible_entities[i] = is_seen_now || (is_fixed && (seen_entities[i] || (entity.player == 0 && is_explored(x, y))));
		if (is_hidden(entity)) visible_entities[i] = false;
	}
}

void FogOfWar::disable()
{
	enabled = false;
	is_playing = false;
	brightness.clear();
	visible_entities.assign(visible_entities.size(), true);
}

void FogOfWar::explore(sim::Vec2 center, int64_t radius)
{
	if (enabled) uncover(center, radius, Cell::Explored);
}

void FogOfWar::uncover(sim::Vec2 center, int64_t radius, Cell cell)
{
	const int64_t center_x = center.x.floor();
	const int64_t center_y = center.y.floor();
	for (int64_t y = std::max<int64_t>(center_y - radius, 0); y <= std::min<int64_t>(center_y + radius, map_size - 1); y++)
	{
		for (int64_t x = std::max<int64_t>(center_x - radius, 0); x <= std::min<int64_t>(center_x + radius, map_size - 1); x++)
		{
			if ((x - center_x) * (x - center_x) + (y - center_y) * (y - center_y) <= radius * radius + radius) cells[std::size_t(y) * map_size + std::size_t(x)] = cell;
		}
	}
}

void FogOfWar::animate(float seconds)
{
	const float step = seconds * brightness_per_second;
	for (std::size_t i = 0; i < brightness.size(); i++)
	{
		const float target = get_brightness(cells[i]);
		brightness[i] = target > brightness[i] ? std::min(brightness[i] + step, target) : std::max(brightness[i] - step, target);
	}
}

float FogOfWar::get_brightness(sim::Vec2 position) const
{
	if (!enabled) return 1.0f;
	const std::size_t x = std::size_t(std::clamp<int64_t>(position.x.floor(), 0, map_size - 1));
	const std::size_t y = std::size_t(std::clamp<int64_t>(position.y.floor(), 0, map_size - 1));
	return brightness[y * map_size + x];
}
} // namespace app
