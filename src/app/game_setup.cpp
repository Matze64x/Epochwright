#include "app/game_setup.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>

namespace app
{
namespace
{
// A float times a power of two is exact, so this is the same on every machine.
sim::Fixed to_fixed(float value)
{
	return sim::Fixed::from_raw(std::llround(double(value) * double(int64_t(1) << sim::Fixed::fraction_bits)));
}

// The table doesn't seem to tell, but every kind of unit has its own AI scripts.
sim::Medium get_medium(std::string_view script_name)
{
	constexpr std::array<std::string_view, 7> water{"Sea", "Sea Patrolling", "Sea Transport", "Fishing boat", "Aircraft Carrier", "Nuclear Submarine", "Torpedo"};
	constexpr std::array<std::string_view, 8> air{"Air", "Bomber", "Eagle", "helicopter", "helicopter transport", "Nuke Missile", "Projectile", "Anti Matter Storm"};
	if (std::ranges::contains(water, script_name)) return sim::Medium::Water;
	if (std::ranges::contains(air, script_name)) return sim::Medium::Air;
	return sim::Medium::Land;
}

bool is_walkable(const formats::ObjectEntry& object)
{
	return object.name.starts_with("Amb ") || object.name == "x Camera Object" || object.ai_script_name == "Farm" || object.ai_script_name == "Gate";
}

sim::EntityType make_type(const formats::ObjectEntry& object)
{
	constexpr sim::Fixed tick_length = sim::Fixed::from_ratio(1, sim::ticks_per_second);
	const bool is_building = object.ai_script_name.ends_with("Building");
	const sim::Fixed speed = is_building ? sim::Fixed() : to_fixed(object.speed) * tick_length;
	return sim::EntityType{
		.medium = get_medium(object.ai_script_name),
		.speed = speed,
		.turn_rate = to_fixed(object.turn_rate) * tick_length,
		// buildings have twice the radius that fits their size, so units probably do too
		.radius = to_fixed(object.collision_radius / 2.0f),
		.obstacle_size = speed == sim::Fixed() && !is_walkable(object) ? object.tile_count : 0
	};
}

// The terrain of a cell depends on the height of its middle.
std::vector<sim::Terrain> make_terrain(const formats::TerrainMap& map)
{
	std::vector<sim::Terrain> terrain;
	for (uint32_t y = 0; y < map.size; y++)
	{
		for (uint32_t x = 0; x < map.size; x++)
		{
			const sim::Fixed height = to_fixed(map.get_corner_height(x, y)) + to_fixed(map.get_corner_height(x + 1, y)) + to_fixed(map.get_corner_height(x, y + 1)) + to_fixed(map.get_corner_height(x + 1, y + 1));
			if (map.get_terrain_index(x, y) == formats::TerrainMap::no_terrain) terrain.push_back(sim::Terrain::None);
			else terrain.push_back(height < sim::Fixed() ? sim::Terrain::Water : sim::Terrain::Land);
		}
	}
	return terrain;
}
} // namespace

sim::Setup make_setup(const formats::Scenario& scenario, std::span<const formats::ObjectEntry> object_table)
{
	sim::Setup setup{.map_size = scenario.terrain.size, .terrain = make_terrain(scenario.terrain), .types = {}, .entities = {}};
	// something unknown is just there
	setup.types.push_back(sim::EntityType{});
	std::map<uint32_t, uint32_t> types_by_object_id;
	for (const formats::ObjectEntry& object : object_table)
	{
		types_by_object_id.emplace(object.id, uint32_t(setup.types.size()));
		setup.types.push_back(make_type(object));
	}
	const sim::Fixed half = sim::Fixed::from_ratio(1, 2);
	for (const formats::MapObject& object : scenario.objects)
	{
		const auto type = types_by_object_id.find(object.object_id);
		sim::Setup::Entity entity{
			.type = type == types_by_object_id.end() ? 0 : type->second,
			.player = sim::PlayerId(object.owner),
			.position = {sim::Fixed::from_int(object.cell_x) + half, sim::Fixed::from_int(object.cell_y) + half},
			.facing = {sim::Fixed::from_int(1), sim::Fixed()}
		};
		if (object.transform)
		{
			const std::array<float, 12>& rows = *object.transform;
			const sim::Vec2 position{to_fixed(rows[3]), to_fixed(rows[7])};
			const sim::Fixed size = sim::Fixed::from_int(setup.map_size);
			if (position.x >= sim::Fixed() && position.y >= sim::Fixed() && position.x < size && position.y < size) entity.position = position;
			// where the first axis of the model points to
			const sim::Vec2 facing = sim::normalize({to_fixed(rows[0]), to_fixed(rows[4])});
			if (facing != sim::Vec2()) entity.facing = facing;
		}
		setup.entities.push_back(entity);
	}
	return setup;
}
} // namespace app
