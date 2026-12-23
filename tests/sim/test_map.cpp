#include "sim/test_map.hpp"

namespace
{
sim::Setup make_setup(uint32_t size)
{
	return sim::Setup{.map_size = size, .terrain = std::vector<sim::Terrain>(std::size_t(size) * size, sim::Terrain::Land), .heights = {}, .rules = {.types = {obstacle_type, walker_type, ship_type, plane_type}}, .players = {}, .entities = {}};
}
} // namespace

sim::Setup make_empty_setup(uint32_t size)
{
	return make_setup(size);
}

sim::Setup make_setup(const std::vector<std::string_view>& rows)
{
	const uint32_t size = uint32_t(rows.size());
	sim::Setup setup = make_setup(size);
	for (uint32_t y = 0; y < size; y++)
	{
		for (uint32_t x = 0; x < size; x++)
		{
			const char c = rows[size - 1 - y].at(x);
			sim::Terrain& terrain = setup.terrain[std::size_t(y) * size + x];
			if (c == '~') terrain = sim::Terrain::Water;
			if (c == ' ') terrain = sim::Terrain::None;
			if (c == '#') add_entity(setup, obstacle, at(x, y), 0);
		}
	}
	return setup;
}

sim::Vec2 at(int64_t x, int64_t y)
{
	return {sim::Fixed::from_ratio(2 * x + 1, 2), sim::Fixed::from_ratio(2 * y + 1, 2)};
}

sim::EntityId add_entity(sim::Setup& setup, uint32_t type, sim::Vec2 position, sim::PlayerId player)
{
	const sim::Vec2 facing = type < setup.rules.types.size() && setup.rules.types[type].is_building ? sim::World::get_building_facing(0) : sim::Vec2{sim::Fixed::from_int(1), {}};
	setup.entities.push_back({.type = type, .player = player, .position = position, .facing = facing});
	return sim::EntityId(setup.entities.size() - 1);
}
