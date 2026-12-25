#include "app/random_map.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "app/game_setup.hpp"
#include "app/team_places.hpp"
#include "sim/fixed.hpp"

namespace app
{
namespace
{
using formats::TerrainMap;
using sim::Fixed;
using sim::Vec2;

// indices in dbterrain
constexpr uint8_t grass = 3;
constexpr uint8_t grass_patches = 16;
constexpr uint8_t rock = 18;
constexpr uint8_t underwater = 26;
constexpr uint8_t beach = 31;
constexpr uint8_t forest_floor = 56;
// of planets
constexpr uint8_t red_craters = 82;
constexpr uint8_t red_rocks = 88;
constexpr uint8_t volcanic_rocks = 89;
constexpr uint8_t striations = 91;

// numbers in dbobjects
constexpr uint32_t capitol = 41;
constexpr uint32_t citizen = 32;
constexpr uint32_t female_citizen = 480;
constexpr uint32_t gold_mine = 50;
constexpr uint32_t stone_mine = 38;
constexpr uint32_t iron_mine = 224;
constexpr uint32_t forage_bush = 55;
constexpr uint32_t goat = 326;
constexpr uint32_t deer = 261;
constexpr uint32_t fish = 315;
constexpr std::array<uint32_t, 8> trees{338, 339, 340, 341, 342, 238, 239, 282};

// they have wood
constexpr std::array<uint32_t, 3> carbon_rocks{763, 774, 775};

constexpr uint32_t starting_citizen_count = 6;
constexpr Fixed half = Fixed::from_ratio(1, 2);

class Random
{
public:
	explicit Random(uint32_t seed) : state(uint64_t(seed) * 2 + 1) {}

	uint32_t get(uint32_t count)
	{
		state = state * 6364136223846793005 + 1442695040888963407;
		return uint32_t(state >> 33) % count;
	}
	// from 0 to 1
	Fixed get_part() { return Fixed::from_raw(get((1 << Fixed::fraction_bits) + 1)); }

private:
	uint64_t state;
};

// Smooth random values between 0 and 1.
class Noise
{
public:
	Noise(Random& random, uint32_t map_size, uint32_t distance) : distance(distance), width(map_size / distance + 3)
	{
		for (uint32_t i = 0; i < width * width; i++) values.push_back(random.get_part());
	}

	Fixed get(uint32_t x, uint32_t y) const
	{
		const uint32_t column = x / distance;
		const uint32_t row = y / distance;
		const Fixed part_x = smooth(Fixed::from_ratio(x % distance, distance));
		const Fixed part_y = smooth(Fixed::from_ratio(y % distance, distance));
		const auto mix = [](Fixed a, Fixed b, Fixed part) { return a + (b - a) * part; };
		const Fixed lower = mix(values[row * width + column], values[row * width + column + 1], part_x);
		const Fixed upper = mix(values[(row + 1) * width + column], values[(row + 1) * width + column + 1], part_x);
		return mix(lower, upper, part_y);
	}

private:
	uint32_t distance;
	uint32_t width;
	std::vector<Fixed> values;

	static Fixed smooth(Fixed part) { return part * part * (Fixed::from_int(3) - part * Fixed::from_int(2)); }
};

class Generator
{
public:
	explicit Generator(const RandomMapSettings& settings) : settings(settings), random(settings.seed), map(formats::make_flat_terrain(settings.side_length, settings.side_length, grass)), is_taken(map.terrain_indices.size())
	{}

	formats::Scenario run()
	{
		if (has_sides()) place_sides();
		else if (settings.kind == MapKind::TeamIslands) place_team_islands();
		else place_towns();
		make_heights();
		if (has_sides())
		{
			connect_allies();
			make_crossings();
		}
		else if (settings.kind == MapKind::TeamIslands) connect_allies();
		else if (!has_islands()) connect_towns();
		choose_terrain();
		for (uint32_t i = 0; i < towns.size(); i++) add_town(i);
		add_second_resources();
		add_wilderness();
		clear_ways();
		return formats::Scenario{.terrain = std::move(map), .objects = std::move(objects), .players = {}, .script = std::nullopt};
	}

private:
	RandomMapSettings settings;
	Random random;
	TerrainMap map;
	std::vector<Vec2> towns;
	std::vector<formats::MapObject> objects;
	std::vector<bool> is_taken;
	bool is_turned = false;
	// which of the sides or islands each is on
	std::vector<std::size_t> sides_of_towns;

	bool has_islands() const { return settings.kind == MapKind::Islands || settings.kind == MapKind::Space || settings.kind == MapKind::TeamIslands; }
	bool has_sides() const { return settings.kind == MapKind::Bridge || settings.kind == MapKind::River; }
	uint32_t get_team(std::size_t index) const { return index < settings.teams.size() ? settings.teams[index] : uint32_t(index) + 1; }

	// How far it is from the middle to the edges of the map, from -1 to 1: first between the halves of a map that has some, then along
	// the water between them. Which edges those are is random.
	Vec2 from_sides(Fixed across, Fixed along) const
	{
		if (is_turned) std::swap(across, along);
		const Fixed extent = Fixed::from_ratio(settings.side_length, 2);
		return get_center() + Vec2{(across - along) * extent, (across + along) * extent};
	}
	std::pair<Fixed, Fixed> to_sides(Vec2 position) const
	{
		const Vec2 offset = position - get_center();
		const Fixed extent = Fixed::from_int(settings.side_length);
		const Fixed first = (offset.x + offset.y) / extent;
		const Fixed second = (offset.y - offset.x) / extent;
		return is_turned ? std::pair(second, first) : std::pair(first, second);
	}

	// the players of each team, the largest one first
	std::vector<std::vector<std::size_t>> find_teams() const
	{
		std::map<uint32_t, std::vector<std::size_t>> by_team;
		for (std::size_t i = 0; i < settings.player_count; i++) by_team[get_team(i)].push_back(i);
		std::vector<std::vector<std::size_t>> teams;
		for (auto& [team, members] : by_team) teams.push_back(std::move(members));
		std::ranges::stable_sort(teams, std::ranges::greater(), &std::vector<std::size_t>::size);
		return teams;
	}

	void set_town(std::size_t player, Vec2 position)
	{
		towns.resize(settings.player_count);
		towns[player] = {Fixed::from_int(position.x.floor()), Fixed::from_int(position.y.floor())};
	}

	// Those of a team are on the same side. With more than two teams, both sides get about as many players.
	void place_sides()
	{
		is_turned = random.get(2) == 1;
		std::array<std::vector<std::size_t>, 2> sides;
		const std::size_t first = random.get(2);
		for (const std::vector<std::size_t>& team : find_teams())
		{
			std::vector<std::size_t>& side = sides[first].size() <= sides[1 - first].size() ? sides[first] : sides[1 - first];
			side.insert(side.end(), team.begin(), team.end());
		}
		sides_of_towns.resize(settings.player_count);
		for (std::size_t i = 0; i < sides.size(); i++)
		{
			const Fixed sign = Fixed::from_int(i == 0 ? -1 : 1);
			const int64_t count = int64_t(sides[i].size());
			for (int64_t j = 0; j < count; j++)
			{
				sides_of_towns[sides[i][std::size_t(j)]] = i;
				const Fixed along = Fixed::from_ratio(count <= 2 ? 45 : 72, 100) * Fixed::from_ratio(2 * j + 1 - count, std::max<int64_t>(count - 1, 1));
				// many don't fit next to each other
				const Fixed across = count <= 3 ? Fixed::from_ratio(64, 100) : Fixed::from_ratio(j % 2 == 0 ? 78 : 50, 100);
				set_town(sides[i][std::size_t(j)], from_sides(across * sign, along));
			}
		}
	}

	void place_team_islands()
	{
		const std::vector<std::vector<std::size_t>> teams = find_teams();
		if (teams.size() == 2)
		{
			place_sides();
			return;
		}
		// in the corners of the map, or around its middle
		constexpr std::array<std::array<int, 2>, 8> places{{{-1, -1}, {1, 1}, {-1, 1}, {1, -1}, {0, -1}, {0, 1}, {-1, 0}, {1, 0}}};
		const uint32_t rotation = random.get(4);
		sides_of_towns.resize(settings.player_count);
		for (std::size_t i = 0; i < teams.size(); i++)
		{
			const std::array<int, 2>& place = places[teams.size() <= 4 ? (i + rotation) % 4 : i];
			const Fixed distance = Fixed::from_ratio(66, 100);
			const Vec2 middle = from_sides(Fixed::from_int(place[0]) * distance, Fixed::from_int(place[1]) * distance);
			// next to each other, then around the first ones
			constexpr std::array<std::array<int, 2>, 6> offsets{{{0, 0}, {15, 0}, {0, 15}, {15, 15}, {-15, 0}, {0, -15}}};
			const std::size_t count = teams[i].size();
			for (std::size_t j = 0; j < count; j++)
			{
				sides_of_towns[teams[i][j]] = i;
				Vec2 offset{Fixed::from_int(offsets[j][0]), Fixed::from_int(offsets[j][1])};
				// towards the middle of the map, so that all of them have room
				if (middle.x > get_center().x) offset.x = -offset.x;
				if (middle.y > get_center().y) offset.y = -offset.y;
				set_town(teams[i][j], middle + offset);
			}
		}
	}

	// so that everybody can reach the others on the same side
	void connect_allies()
	{
		for (std::size_t i = 0; i < towns.size(); i++)
		{
			for (std::size_t j = i + 1; j < towns.size(); j++)
			{
				if (sides_of_towns[i] == sides_of_towns[j] && !is_connected(towns[i], towns[j])) raise_way(towns[i], towns[j]);
			}
		}
	}

	void raise_way(Vec2 start, Vec2 end)
	{
		const Vec2 way = end - start;
		const int64_t step_count = sim::get_length(way).floor() + 1;
		for (int64_t step = 0; step <= step_count; step++) raise_land(start + way * Fixed::from_ratio(step, step_count));
	}

	void make_crossings()
	{
		// from land to land, whatever the water between them looks like
		const Fixed reach = Fixed::from_ratio(42, 100);
		const int count = settings.kind == MapKind::Bridge ? 1 : settings.side_length < 70 ? 2 : 3;
		for (int i = 0; i < count; i++)
		{
			const Fixed place = count == 1 ? Fixed() : Fixed::from_ratio(2 * i + 1 - count, count - 1) * Fixed::from_ratio(55, 100);
			const Fixed along = place + (random.get_part() - half) * Fixed::from_ratio(1, 5);
			const Vec2 start = from_sides(-reach, along);
			const Vec2 way = from_sides(reach, along) - start;
			raise_way(start, start + way);
			// nothing is in the way there
			const int64_t step_count = sim::get_length(way).floor();
			for (int64_t step = 0; step <= step_count; step++)
			{
				const Vec2 middle = start + way * Fixed::from_ratio(step, step_count);
				for (int64_t y = -4; y <= 4; y++)
				{
					for (int64_t x = -4; x <= 4; x++) take(middle.x.floor() + x, middle.y.floor() + y);
				}
			}
		}
	}
	bool is_space() const { return settings.kind == MapKind::Space; }

	Vec2 get_center() const { return {Fixed::from_int(map.size) * half, Fixed::from_int(map.size) * half}; }

	// Around the middle, as far from each other as possible. The first four directions point to the map's corners.
	void place_towns()
	{
		constexpr std::array<std::array<int, 2>, 8> directions{{{100, 0}, {-100, 0}, {0, 100}, {0, -100}, {52, 52}, {-52, -52}, {52, -52}, {-52, 52}}};
		const uint32_t rotation = random.get(2) * 4;
		const Fixed radius = Fixed::from_ratio(settings.side_length * 62, 100);
		for (uint32_t i = 0; i < std::min(settings.player_count, 8u); i++)
		{
			const auto& direction = directions[(i + (settings.player_count <= 4 ? rotation : 0)) % 8];
			const Vec2 offset{Fixed::from_ratio(direction[0], 100) * radius, Fixed::from_ratio(direction[1], 100) * radius};
			const Vec2 town = get_center() + offset;
			towns.push_back({Fixed::from_int(town.x.floor()), Fixed::from_int(town.y.floor())});
		}
		if (!settings.keeps_teams_together || !has_allies(settings.teams)) return;
		std::vector<std::array<int64_t, 2>> places;
		for (const Vec2 town : towns) places.push_back({town.x.floor(), town.y.floor()});
		const std::vector<std::size_t> chosen = find_team_places(places, settings.teams, settings.seed);
		const std::vector<Vec2> old_towns = towns;
		for (std::size_t i = 0; i < chosen.size(); i++) towns[i] = old_towns[chosen[i]];
	}

	Fixed get_town_distance(Vec2 position) const
	{
		Fixed distance = Fixed::from_int(map.size);
		for (const Vec2 town : towns) distance = std::min(distance, sim::get_length(position - town));
		return distance;
	}

	// from the middle of a player's island to its coast, with enough water between them
	Fixed get_island_radius() const
	{
		Fixed distance = Fixed::from_int(map.size);
		for (std::size_t i = 0; i < towns.size(); i++)
		{
			for (std::size_t j = i + 1; j < towns.size(); j++)
			{
				if (settings.kind != MapKind::TeamIslands || sides_of_towns[i] != sides_of_towns[j]) distance = std::min(distance, sim::get_length(towns[i] - towns[j]));
			}
		}
		return std::clamp(distance * half - Fixed::from_int(7), Fixed::from_int(13), Fixed::from_int(24));
	}

	void make_heights()
	{
		const Noise coarse(random, map.size, 26);
		const Noise medium(random, map.size, 11);
		const Noise fine(random, map.size, 5);
		const Fixed island_radius = get_island_radius();
		const Fixed flat_radius = has_islands() ? island_radius : Fixed::from_int(20);
		const Fixed center_radius = Fixed::from_ratio(settings.side_length, 1);
		for (uint32_t y = 0; y <= map.size; y++)
		{
			for (uint32_t x = 0; x <= map.size; x++)
			{
				const Vec2 position{Fixed::from_int(x), Fixed::from_int(y)};
				const Fixed noise = coarse.get(x, y) * Fixed::from_ratio(6, 10) + medium.get(x, y) * Fixed::from_ratio(3, 10) + fine.get(x, y) * Fixed::from_ratio(1, 10);
				const Fixed center_distance = sim::get_length(position - get_center()) / center_radius;
				Fixed height;
				switch (settings.kind)
				{
				case MapKind::Continental: height = (noise - Fixed::from_ratio(36, 100)) * Fixed::from_int(10); break;
				case MapKind::Mediterranean: height = (center_distance - Fixed::from_ratio(38, 100)) * Fixed::from_int(8) + (noise - half) * Fixed::from_int(4); break;
				case MapKind::Highlands: height = Fixed::from_ratio(1, 2) + noise * noise * Fixed::from_int(14); break;
				case MapKind::Islands:
				case MapKind::Space:
				{
					const Fixed town_distance = get_town_distance(position);
					height = (island_radius - town_distance) * Fixed::from_ratio(1, 4) + (noise - half) * Fixed::from_int(4);
					// the ones without a player
					if (town_distance > island_radius + Fixed::from_int(9)) height = std::max(height, (noise - Fixed::from_ratio(55, 100)) * Fixed::from_int(16));
					break;
				}
				case MapKind::TeamIslands:
				{
					const Fixed town_distance = get_town_distance(position);
					height = (island_radius - town_distance) * Fixed::from_ratio(1, 4) + (noise - half) * Fixed::from_int(4);
					// not between them
					if (town_distance > island_radius + Fixed::from_int(12)) height = std::max(height, (noise - Fixed::from_ratio(60, 100)) * Fixed::from_int(16));
					break;
				}
				case MapKind::Bridge:
				case MapKind::River:
				{
					const Fixed across = to_sides(position).first;
					// it winds, but both halves are about the same size
					const Fixed bend = (coarse.get(x, y) - half) * Fixed::from_ratio(settings.kind == MapKind::Bridge ? 14 : 45, 100);
					const Fixed width = Fixed::from_ratio(settings.kind == MapKind::Bridge ? 24 : 8, 100);
					const Fixed offset = across + bend;
					const Fixed bank = ((offset < Fixed() ? -offset : offset) - width) * Fixed::from_int(settings.side_length) * Fixed::from_ratio(1, 4);
					const Fixed hills = Fixed::from_ratio(1, 2) + noise * noise * Fixed::from_int(6);
					height = std::min(bank, hills);
					break;
				}
				case MapKind::Plains: height = Fixed::from_ratio(1, 2) + noise * Fixed::from_ratio(3, 2); break;
				}
				height = std::clamp(height, Fixed::from_int(-3), Fixed::from_int(9));
				// flat land above the water around the towns
				const Fixed flatness = std::clamp((flat_radius - get_town_distance(position)) / Fixed::from_int(8), Fixed(), Fixed::from_int(1));
				height = height + (Fixed::from_int(1) - height) * flatness;
				// a multiple of a small power of two, which a float has exactly
				map.corner_heights[std::size_t(y) * (map.size + 1) + x] = float(height.get_raw() >> 6) / 1024.0f;
			}
		}
	}

	bool is_land(int64_t x, int64_t y) const { return is_inside(x, y) && std::ranges::min(get_heights(uint32_t(x), uint32_t(y))) > 0.05f; }

	// on all but the islands, units on land must be able to reach everybody
	void connect_towns()
	{
		for (std::size_t i = 1; i < towns.size(); i++)
		{
			if (is_connected(towns[0], towns[i])) continue;
			// a land bridge through the middle of the map
			for (const Vec2 town : {towns[0], towns[i]})
			{
				const Vec2 way = get_center() - town;
				const int64_t step_count = sim::get_length(way).floor() + 1;
				for (int64_t step = 0; step <= step_count; step++) raise_land(town + way * Fixed::from_ratio(step, step_count));
			}
		}
	}

	bool is_connected(Vec2 first, Vec2 second) const
	{
		std::vector<bool> is_reached(is_taken.size());
		std::vector<std::array<int64_t, 2>> cells{{first.x.floor(), first.y.floor()}};
		while (!cells.empty())
		{
			const auto [x, y] = cells.back();
			cells.pop_back();
			if (!is_land(x, y) || is_reached[std::size_t(y) * map.size + std::size_t(x)]) continue;
			if (x == second.x.floor() && y == second.y.floor()) return true;
			is_reached[std::size_t(y) * map.size + std::size_t(x)] = true;
			for (const auto& [dx, dy] : {std::array{1, 0}, std::array{-1, 0}, std::array{0, 1}, std::array{0, -1}}) cells.push_back({x + dx, y + dy});
		}
		return false;
	}

	void raise_land(Vec2 position)
	{
		constexpr int64_t radius = 4;
		for (int64_t y = position.y.floor() - radius; y <= position.y.floor() + radius; y++)
		{
			for (int64_t x = position.x.floor() - radius; x <= position.x.floor() + radius; x++)
			{
				if (x < 0 || y < 0 || x > map.size || y > map.size) continue;
				float& height = map.corner_heights[std::size_t(y) * (map.size + 1) + std::size_t(x)];
				height = std::max(height, 0.5f);
			}
		}
	}

	bool is_inside(int64_t x, int64_t y) const { return x >= 0 && y >= 0 && x < map.size && y < map.size && map.get_terrain_index(uint32_t(x), uint32_t(y)) != TerrainMap::no_terrain; }

	std::array<float, 4> get_heights(uint32_t x, uint32_t y) const { return {map.get_corner_height(x, y), map.get_corner_height(x + 1, y), map.get_corner_height(x, y + 1), map.get_corner_height(x + 1, y + 1)}; }

	void choose_terrain()
	{
		const Noise patches(random, map.size, 7);
		for (uint32_t y = 0; y < map.size; y++)
		{
			for (uint32_t x = 0; x < map.size; x++)
			{
				if (!is_inside(x, y)) continue;
				const std::array<float, 4> heights = get_heights(x, y);
				const auto [lowest, highest] = std::ranges::minmax(heights);
				uint8_t& terrain = map.terrain_indices[std::size_t(y) * map.size + x];
				if (is_space())
				{
					// only where the ground has vanished in the dark, so that the cells don't show at the edges
					if (highest < -1.2f) terrain = space_terrain;
					else if (highest - lowest > 1.1f || lowest < 0.35f) terrain = volcanic_rocks;
					else terrain = patches.get(x, y) > Fixed::from_ratio(64, 100) ? striations : patches.get(x, y) < Fixed::from_ratio(36, 100) ? red_craters : red_rocks;
					continue;
				}
				if (lowest < -0.8f) terrain = underwater;
				else if (lowest < 0.35f) terrain = beach;
				else if (highest - lowest > 1.1f || lowest > 6.5f) terrain = rock;
				else if (patches.get(x, y) > Fixed::from_ratio(68, 100)) terrain = grass_patches;
			}
		}
	}

	bool is_free_land(int64_t x, int64_t y) const
	{
		return is_land(x, y) && !is_taken[std::size_t(y) * map.size + std::size_t(x)];
	}

	void take(int64_t x, int64_t y)
	{
		if (is_inside(x, y)) is_taken[std::size_t(y) * map.size + std::size_t(x)] = true;
	}

	// something that stands in the middle of a cell without a transform
	void add_natural(uint32_t object_id, int64_t x, int64_t y)
	{
		objects.push_back({.object_id = object_id, .owner = 0, .cell_x = uint32_t(x), .cell_y = uint32_t(y), .transform = std::nullopt, .look_index = 0});
		take(x, y);
	}

	void add_placed(uint32_t object_id, uint32_t owner, Vec2 position)
	{
		const uint32_t x = uint32_t(position.x.floor());
		const uint32_t y = uint32_t(position.y.floor());
		const auto to_float = [](Fixed value) { return float(double(value.get_raw()) / double(1 << Fixed::fraction_bits)); };
		objects.push_back({.object_id = object_id, .owner = owner, .cell_x = x, .cell_y = y, .transform = std::array<float, 12>{1.0f, 0.0f, 0.0f, to_float(position.x), 0.0f, 1.0f, 0.0f, to_float(position.y), 0.0f, 0.0f, 1.0f, map.get_corner_height(x, y)}, .look_index = 0});
	}

	// a free cell about this far away in a random direction
	std::optional<std::array<int64_t, 2>> find_spot(Vec2 around, uint32_t min_distance, uint32_t max_distance)
	{
		for (int attempt = 0; attempt < 200; attempt++)
		{
			const int64_t x = around.x.floor() + int64_t(random.get(2 * max_distance + 1)) - max_distance;
			const int64_t y = around.y.floor() + int64_t(random.get(2 * max_distance + 1)) - max_distance;
			const Fixed distance = sim::get_length(Vec2{Fixed::from_int(x), Fixed::from_int(y)} - around);
			if (distance < Fixed::from_int(min_distance) || distance > Fixed::from_int(max_distance)) continue;
			// with some room around it
			bool is_free = true;
			for (int64_t dy = -1; dy <= 1; dy++)
			{
				for (int64_t dx = -1; dx <= 1; dx++) is_free = is_free && is_free_land(x + dx, y + dy);
			}
			if (is_free) return std::array{x, y};
		}
		return std::nullopt;
	}

	bool has_neighbor(int64_t x, int64_t y) const
	{
		for (int64_t dy = -1; dy <= 1; dy++)
		{
			for (int64_t dx = -1; dx <= 1; dx++)
			{
				if (is_inside(x + dx, y + dy) && is_taken[std::size_t(y + dy) * map.size + std::size_t(x + dx)]) return true;
			}
		}
		return false;
	}

	// returns whether there was room
	bool add_group(Vec2 around, uint32_t min_distance, uint32_t max_distance, uint32_t object_id, uint32_t count)
	{
		constexpr std::array<std::array<int, 2>, 6> offsets{{{0, 0}, {2, 0}, {0, 2}, {2, 2}, {-2, 0}, {0, -2}}};
		// These models are larger than their cell, so nothing else may be next to them. Within a group they have their distances.
		const bool is_wide = object_id != goat && object_id != deer;
		count = std::min(count, uint32_t(offsets.size()));
		std::vector<std::array<int64_t, 2>> places;
		// where as many of them as possible have room
		for (int attempt = 0; attempt < 20 && places.size() < count; attempt++)
		{
			const auto spot = find_spot(around, min_distance, max_distance);
			if (!spot) break;
			std::vector<std::array<int64_t, 2>> new_places;
			for (uint32_t i = 0; i < count; i++)
			{
				const int64_t x = (*spot)[0] + offsets[i][0];
				const int64_t y = (*spot)[1] + offsets[i][1];
				if (is_free_land(x, y) && (!is_wide || !has_neighbor(x, y))) new_places.push_back({x, y});
			}
			if (new_places.size() > places.size()) places = std::move(new_places);
		}
		if (places.empty()) return false;
		for (const auto& [x, y] : places)
		{
			if (object_id == goat || object_id == deer) add_placed(object_id, 0, {Fixed::from_int(x) + half, Fixed::from_int(y) + half});
			else add_natural(object_id, x, y);
			for (int64_t dy = -1; dy <= 1 && is_wide; dy++)
			{
				for (int64_t dx = -1; dx <= 1; dx++) take(x + dx, y + dy);
			}
		}
		return true;
	}

	// further away if there is no room
	void add_town_group(Vec2 town, uint32_t min_distance, uint32_t max_distance, uint32_t object_id, uint32_t count)
	{
		for (uint32_t further = 0; further <= 12 && !add_group(town, min_distance, max_distance + further, object_id, count); further += 3) {}
	}

	// Cuts down the trees between towns that a forest separates.
	void clear_ways()
	{
		std::vector<bool> is_blocked(is_taken.size());
		for (const formats::MapObject& object : objects)
		{
			if (!object.transform) is_blocked[std::size_t(object.cell_y) * map.size + object.cell_x] = true;
		}
		const auto get_index = [&](Vec2 position) { return std::size_t(position.y.floor()) * map.size + std::size_t(position.x.floor()); };
		for (std::size_t i = 1; i < towns.size(); i++)
		{
			// the way with the fewest things on it: cells without anything first
			constexpr std::size_t unknown = SIZE_MAX;
			std::vector<std::size_t> previous(is_taken.size(), unknown);
			std::deque<std::size_t> cells{get_index(towns[0])};
			std::vector<uint32_t> costs(is_taken.size(), UINT32_MAX);
			costs[cells.front()] = 0;
			while (!cells.empty())
			{
				const std::size_t cell = cells.front();
				cells.pop_front();
				const int64_t x = int64_t(cell % map.size);
				const int64_t y = int64_t(cell / map.size);
				for (const auto& [dx, dy] : {std::array{1, 0}, std::array{-1, 0}, std::array{0, 1}, std::array{0, -1}})
				{
					if (!is_land(x + dx, y + dy)) continue;
					const std::size_t next = std::size_t(y + dy) * map.size + std::size_t(x + dx);
					const uint32_t cost = costs[cell] + (is_blocked[next] ? 1 : 0);
					if (cost >= costs[next]) continue;
					costs[next] = cost;
					previous[next] = cell;
					if (is_blocked[next]) cells.push_back(next);
					else cells.push_front(next);
				}
			}
			const std::size_t goal = get_index(towns[i]);
			if (costs[goal] == 0 || costs[goal] == UINT32_MAX) continue;
			for (std::size_t cell = goal; previous[cell] != unknown; cell = previous[cell]) is_blocked[cell] = false;
		}
		std::erase_if(objects, [&](const formats::MapObject& object) { return !object.transform && object.object_id != fish && !is_blocked[std::size_t(object.cell_y) * map.size + object.cell_x]; });
	}

	void add_forest(Vec2 around, uint32_t min_distance, uint32_t max_distance, uint32_t radius)
	{
		const auto spot = find_spot(around, min_distance, max_distance);
		if (!spot) return;
		const Fixed reach = Fixed::from_int(radius);
		for (int64_t y = (*spot)[1] - radius; y <= (*spot)[1] + radius; y++)
		{
			for (int64_t x = (*spot)[0] - radius; x <= (*spot)[0] + radius; x++)
			{
				const Fixed distance = sim::get_length({Fixed::from_int(x - (*spot)[0]), Fixed::from_int(y - (*spot)[1])}) + random.get_part() * Fixed::from_int(2);
				// not in the middle of a town
				if (distance > reach || !is_free_land(x, y) || get_town_distance({Fixed::from_int(x), Fixed::from_int(y)}) < Fixed::from_int(9)) continue;
				map.terrain_indices[std::size_t(y) * map.size + std::size_t(x)] = is_space() ? volcanic_rocks : forest_floor;
				if (random.get(100) >= 72) continue;
				add_natural(is_space() ? carbon_rocks[random.get(uint32_t(carbon_rocks.size()))] : trees[random.get(uint32_t(trees.size()))], x, y);
			}
		}
	}

	void add_town(uint32_t index)
	{
		const Vec2 town = towns[index];
		const uint32_t player = index + 1;
		for (int64_t y = -4; y < 4; y++)
		{
			for (int64_t x = -4; x < 4; x++) take(town.x.floor() + x, town.y.floor() + y);
		}
		add_placed(capitol, player, town);
		for (uint32_t i = 0; i < starting_citizen_count; i++)
		{
			const Vec2 offset{Fixed::from_int(int64_t(i % 3)) - Fixed::from_int(1), -Fixed::from_int(2 + i / 3)};
			add_placed(i % 2 == 0 ? citizen : female_citizen, player, town + offset + Vec2{half, half});
		}
		// everything that a town needs, at the same distances for everybody
		// nothing grows or lives on planets, so they need farms
		if (!is_space()) add_town_group(town, 6, 9, forage_bush, 3);
		add_town_group(town, 7, 11, gold_mine, 2);
		add_town_group(town, 8, 12, stone_mine, 2);
		add_town_group(town, 9, 13, iron_mine, 2);
		if (!is_space()) add_town_group(town, 6, 11, goat, 5);
		for (int i = 0; i < 3; i++) add_forest(town, 13, 18, 4);
	}

	// the next ones that everybody can get to, as far away for one as for the others
	void add_second_resources()
	{
		for (const uint32_t resource : {gold_mine, iron_mine, stone_mine})
		{
			for (const Vec2 town : towns) add_town_group(town, 18, 26, resource, 2);
		}
		if (is_space()) return;
		for (const Vec2 town : towns)
		{
			add_town_group(town, 15, 24, forage_bush, 2);
			add_town_group(town, 15, 24, deer, 4);
		}
	}

	void add_wilderness()
	{
		const uint32_t area = settings.side_length * settings.side_length;
		const Vec2 center = get_center();
		for (uint32_t i = 0; i < area / 110; i++) add_forest(center, 0, settings.side_length, 3 + random.get(4));
		for (uint32_t i = 0; i < area / 1300; i++)
		{
			add_group(center, 0, settings.side_length, gold_mine, 2);
			add_group(center, 0, settings.side_length, iron_mine, 2);
			add_group(center, 0, settings.side_length, stone_mine, 1);
			if (is_space()) continue;
			add_group(center, 0, settings.side_length, forage_bush, 2);
			add_group(center, 0, settings.side_length, deer, 4);
		}
		if (is_space()) return;
		for (uint32_t i = 0; i < area / 40; i++)
		{
			const uint32_t x = random.get(map.size);
			const uint32_t y = random.get(map.size);
			if (is_inside(x, y) && std::ranges::max(get_heights(x, y)) < -0.9f && !is_taken[std::size_t(y) * map.size + x]) add_natural(fish, x, y);
		}
	}
};
} // namespace

formats::Scenario make_random_map(const RandomMapSettings& settings)
{
	return Generator(settings).run();
}
} // namespace app
