#include "app/second_match.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <system_error>
#include <utility>

#include <spdlog/spdlog.h>

#include "app/second_game.hpp"
#include "app/second_terrain.hpp"
#include "app/team_places.hpp"
#include "app/third_rules.hpp"
#include "formats/archive_helpers.hpp"

namespace app
{
namespace
{
constexpr std::string_view map_directory = "maps";
constexpr std::string_view map_extension = ".map";
constexpr std::string_view usual_center_name = "CityCenter";
constexpr std::string_view usual_worker_name = "Citizen";
constexpr uint32_t starting_citizen_count = 6;
// what every town needs close to it
constexpr std::array<std::string_view, 7> deposit_names{"ResourceStone", "ResourceGold", "ResourceTin", "ResourceIron", "ResourceSaltpeter", "ResourceOil", "ResourceUranium"};
constexpr float max_deposit_distance = 32.0f;

// what the third game marks as a place for a warehouse
std::string_view get_deposit_name(formats::SecondMap::Site::Kind kind)
{
	using enum formats::SecondMap::Site::Kind;
	switch (kind)
	{
	case Mine: return "ResourceGold";
	case Quarry: return "ResourceStone";
	case Fish: return "ResourceFish";
	default: return "ResourceForest";
	}
}

// the same on every machine
class Random
{
public:
	explicit Random(uint32_t seed) : state(seed * 2 + 1) {}
	uint32_t get(uint32_t count)
	{
		state = state * 1664525 + 1013904223;
		return (state >> 8) % count;
	}

private:
	uint32_t state;
};

// turned around its vertical axis
std::array<float, 12> make_transform(float x, float y, float height, float angle)
{
	const float cosine = std::cos(angle);
	const float sine = std::sin(angle);
	return {cosine, -sine, 0.0f, x, sine, cosine, 0.0f, y, 0.0f, 0.0f, 1.0f, height};
}

formats::TerrainMap make_terrain(const GameData& data, const formats::SecondMap& map)
{
	const uint32_t size = std::max(map.width, map.height);
	formats::TerrainMap terrain{.width = map.width, .height = map.height, .size = size, .terrain_indices = {}, .corner_heights = {}, .is_upright = true, .blocked_cells = {}};
	terrain.terrain_indices.assign(std::size_t(size) * size, formats::TerrainMap::no_terrain);
	terrain.corner_heights.assign(std::size_t(size + 1) * (size + 1), 0.0f);
	terrain.blocked_cells.assign(terrain.terrain_indices.size(), false);
	const std::vector<bool> blocked = find_blocked_cells(*data.second_game, map);
	for (uint32_t y = 0; y <= map.height; y++)
	{
		for (uint32_t x = 0; x <= map.width; x++)
		{
			terrain.corner_heights[std::size_t(y) * (size + 1) + x] = map.heights[map.get_corner(x, y)];
			if (x == map.width || y == map.height) continue;
			const std::size_t cell = std::size_t(y) * size + x;
			// there are about forty
			terrain.terrain_indices[cell] = uint8_t(std::min<uint32_t>(map.terrain_indices[map.get_corner(x, y)], formats::TerrainMap::no_terrain - 1));
			terrain.blocked_cells[cell] = blocked[std::size_t(y) * map.width + x];
		}
	}
	return terrain;
}

float get_distance(std::array<float, 2> a, std::array<float, 2> b)
{
	return std::hypot(a[0] - b[0], a[1] - b[1]);
}

// A place for another deposit that citizens from the town can walk to. None if it doesn't find any.
std::optional<std::array<float, 2>> find_deposit_place(const formats::SecondMap& map, const formats::TerrainMap& terrain, std::span<const std::array<float, 2>> taken, std::array<float, 2> town, Random& random)
{
	constexpr int max_attempts = 300;
	constexpr uint32_t min_distance = 9;
	constexpr uint32_t distance_count = 14;
	constexpr float min_gap = 2.5f;
	const auto is_land = [&](std::array<float, 2> position)
	{
		if (position[0] < 1.0f || position[1] < 1.0f || position[0] >= float(map.width) - 2.0f || position[1] >= float(map.height) - 2.0f) return false;
		const uint32_t x = uint32_t(position[0]);
		const uint32_t y = uint32_t(position[1]);
		constexpr float min_height = 0.1f;
		return !terrain.blocked_cells[std::size_t(y) * terrain.size + x] && std::min({terrain.get_corner_height(x, y), terrain.get_corner_height(x + 1, y), terrain.get_corner_height(x, y + 1), terrain.get_corner_height(x + 1, y + 1)}) > min_height;
	};
	for (int i = 0; i < max_attempts; i++)
	{
		// not on a circle, which isn't exactly the same on every machine
		const float half = float(min_distance + random.get(distance_count));
		const float along = float(random.get(uint32_t(2.0f * half) + 1)) - half;
		const std::array<std::array<float, 2>, 4> sides{{{along, half}, {along, -half}, {half, along}, {-half, along}}};
		const std::array<float, 2> offset = sides[random.get(uint32_t(sides.size()))];
		const std::array<float, 2> place{std::floor(town[0] + offset[0]) + 0.5f, std::floor(town[1] + offset[1]) + 0.5f};
		bool is_reachable = true;
		constexpr int step_count = 64;
		for (int step = 0; step <= step_count && is_reachable; step++)
		{
			const float part = float(step) / float(step_count);
			is_reachable = is_land({town[0] + (place[0] - town[0]) * part, town[1] + (place[1] - town[1]) * part});
		}
		if (is_reachable && std::ranges::none_of(taken, [&](std::array<float, 2> other) { return get_distance(place, other) < min_gap; })) return place;
	}
	return std::nullopt;
}

void add_territories(const formats::SecondMap& map, formats::TerrainMap& terrain)
{
	const uint32_t size = terrain.size;
	terrain.territories.assign(std::size_t(size) * size, sim::no_territory);
	for (uint32_t y = 0; y < map.height; y++)
	{
		for (uint32_t x = 0; x < map.width; x++)
		{
			const int32_t territory = map.territories[std::size_t(y) * map.width + x];
			if (territory >= 0 && territory < int32_t(sim::no_territory)) terrain.territories[std::size_t(y) * size + x] = uint16_t(territory);
		}
	}
}

// by name; the first one is how it starts
std::map<std::string, uint32_t> find_first_types(const GameData& data)
{
	std::map<std::string, uint32_t> types;
	for (const formats::ObjectEntry& object : data.objects) types.emplace(formats::normalize_entry_name(object.name), object.id);
	return types;
}

// what players of this epoch have of it
uint32_t find_newest(const GameData& data, const GameRules& rules, uint32_t type, uint32_t epoch)
{
	uint32_t newest = type;
	for (const sim::Tech& tech : rules.rules.techs)
	{
		if (tech.type && tech.first_epoch <= epoch && data.objects[*tech.type].name == data.objects[type].name) newest = std::max(newest, *tech.type);
	}
	return newest;
}

formats::MapObject make_object(const formats::SecondMap& map, uint32_t type, uint32_t player, std::array<float, 2> position, float angle)
{
	// what is at the edge is still on it
	constexpr float margin = 0.01f;
	const float x = std::clamp(position[0], margin, float(map.width) - margin);
	const float y = std::clamp(position[1], margin, float(map.height) - margin);
	const uint32_t cell_x = uint32_t(x);
	const uint32_t cell_y = uint32_t(y);
	const float height = std::max(map.heights[map.get_corner(cell_x, cell_y)], 0.0f);
	return {.object_id = type, .owner = player, .cell_x = cell_x, .cell_y = cell_y, .transform = make_transform(x, y, height, angle), .look_index = UINT32_MAX};
}

float get_tree_angle(std::size_t index)
{
	return float(index * 7 % 63) * 0.1f;
}

bool is_road(const formats::SecondMap::Unit& unit)
{
	return std::ranges::any_of(std::array<std::string_view, 4>{"Road", "Road_Elbow", "Path", "Path_Elbow"}, [&](std::string_view name) { return formats::is_same_name(unit.type, name); });
}

// the cells from one position to another; those outside of the map are only left out at its lower edges
template<class Visit>
void visit_line(std::array<float, 2> start, std::array<float, 2> end, const Visit& visit)
{
	const float x = std::floor(start[0]);
	const float y = std::floor(start[1]);
	const float width = std::floor(end[0]) - x;
	const float height = std::floor(end[1]) - y;
	const int step_count = int(std::max(std::abs(width), std::abs(height)));
	for (int i = 0; i <= step_count; i++)
	{
		const float part = step_count == 0 ? 0.0f : float(i) / float(step_count);
		const int cell_x = int(x + std::round(width * part));
		const int cell_y = int(y + std::round(height * part));
		if (cell_x >= 0 && cell_y >= 0) visit(cell_x, cell_y);
	}
}

bool is_wall(const formats::SecondMap::Unit& unit)
{
	const std::string name = formats::normalize_entry_name(unit.type);
	return name.starts_with("wall") || name.starts_with("palisade");
}

// what the walls of a map become
struct WallCell
{
	std::string_view type;
	uint32_t player;
	// of the units in it, for the scripts
	std::vector<uint32_t> units;
};

// Its walls are pieces at any angle, too. Gates are one of them, but take up four cells here, which come one after the other.
std::vector<std::pair<std::array<int, 2>, WallCell>> make_walls(const formats::SecondMap& map)
{
	constexpr int gate_length = int(sim::World::gate_length);
	std::map<uint32_t, const formats::SecondMap::Unit*> pieces;
	for (const formats::SecondMap::Unit& unit : map.units)
	{
		if (is_wall(unit)) pieces.emplace(unit.id, &unit);
	}
	std::vector<std::pair<std::array<int, 2>, WallCell>> cells;
	std::map<std::array<int, 2>, std::size_t> indices;
	const auto get_kind = [](const formats::SecondMap::Unit& unit, std::string_view of_wall, std::string_view of_palisade) { return formats::normalize_entry_name(unit.type).starts_with("wall") ? of_wall : of_palisade; };
	const auto add = [&](std::array<int, 2> cell, std::string_view type, uint32_t player) -> WallCell*
	{
		if (cell[0] < 0 || cell[1] < 0 || cell[0] >= int(map.width) || cell[1] >= int(map.height)) return nullptr;
		const auto [index, is_new] = indices.try_emplace(cell, cells.size());
		if (is_new) cells.push_back({cell, WallCell{.type = type, .player = player, .units = {}}});
		return &cells[index->second].second;
	};
	const auto get_cell = [](std::array<float, 2> position) { return std::array<int, 2>{int(std::floor(position[0])), int(std::floor(position[1]))}; };

	// by piece, the middles of the first and the last cell
	std::map<uint32_t, std::array<std::array<float, 2>, 2>> gates;
	for (const auto& [id, piece] : pieces)
	{
		if (!formats::normalize_entry_name(piece->type).ends_with("_gate")) continue;
		std::array<int, 2> step{};
		float best = -1.0f;
		for (const std::array<int, 2> other : {std::array<int, 2>{1, 0}, std::array<int, 2>{0, 1}, std::array<int, 2>{1, 1}, std::array<int, 2>{1, -1}})
		{
			const float fit = std::abs(std::cos(piece->angle) * float(other[0]) + std::sin(piece->angle) * float(other[1])) / std::hypot(float(other[0]), float(other[1]));
			if (fit <= best) continue;
			best = fit;
			step = other;
		}
		const std::array<int, 2> first = get_cell({piece->position[0] - 1.5f * float(step[0]), piece->position[1] - 1.5f * float(step[1])});
		std::vector<std::array<int, 2>> own;
		for (int i = 0; i < gate_length; i++) own.push_back({first[0] + i * step[0], first[1] + i * step[1]});
		const bool has_room = std::ranges::all_of(own, [&](std::array<int, 2> cell) { return cell[0] >= 0 && cell[1] >= 0 && cell[0] < int(map.width) && cell[1] < int(map.height) && !indices.contains(cell); });
		if (!has_room) continue;
		for (const std::array<int, 2> cell : own) add(cell, get_kind(*piece, "wall_gate", "palisade_gate"), piece->player);
		cells[cells.size() - own.size()].second.units.push_back(id);
		const auto get_middle = [](std::array<int, 2> cell) { return std::array<float, 2>{float(cell[0]) + 0.5f, float(cell[1]) + 0.5f}; };
		gates.emplace(id, std::array{get_middle(own.front()), get_middle(own.back())});
	}
	// where a line from a piece to another one starts
	const auto get_start = [&](uint32_t id, std::array<float, 2> other)
	{
		const auto gate = gates.find(id);
		if (gate == gates.end()) return pieces.at(id)->position;
		return get_distance(gate->second[0], other) < get_distance(gate->second[1], other) ? gate->second[0] : gate->second[1];
	};
	for (const auto& [id, piece] : pieces)
	{
		if (gates.contains(id)) continue;
		WallCell* const cell = add(get_cell(piece->position), get_kind(*piece, "wall", "palisade"), piece->player);
		if (!cell) continue;
		cell->units.push_back(id);
		if (formats::normalize_entry_name(piece->type).ends_with("_tower") && !cell->type.ends_with("_gate")) cell->type = "wall_tower";
	}
	for (const auto& [id, piece] : pieces)
	{
		if (!piece->connection) continue;
		for (const uint32_t neighbor : piece->connection->neighbors)
		{
			const auto other = pieces.find(neighbor);
			// once for both; those that are far from each other only had the same number
			constexpr float max_gap = 8.0f;
			if (other == pieces.end() || neighbor <= id || get_distance(piece->position, other->second->position) > max_gap) continue;
			visit_line(get_start(id, other->second->position), get_start(neighbor, piece->position), [&](int x, int y) { add({x, y}, get_kind(*piece, "wall", "palisade"), piece->player); });
		}
	}

	// Steps of a slanted wall are twice as thick as they have to be. What only connects cells that touch each other anyway isn't needed.
	const auto touch = [](std::array<int, 2> a, std::array<int, 2> b) { return a != b && std::abs(a[0] - b[0]) <= 1 && std::abs(a[1] - b[1]) <= 1; };
	for (std::size_t i = 0; i < cells.size(); i++)
	{
		const auto [x, y] = cells[i].first;
		if (cells[i].second.type != "wall" && cells[i].second.type != "palisade") continue;
		std::vector<std::array<int, 2>> neighbors;
		for (int other_y = y - 1; other_y <= y + 1; other_y++)
		{
			for (int other_x = x - 1; other_x <= x + 1; other_x++)
			{
				if ((other_x != x || other_y != y) && indices.contains({other_x, other_y})) neighbors.push_back({other_x, other_y});
			}
		}
		if (neighbors.size() < 2) continue;
		std::vector<std::array<int, 2>> connected{neighbors[0]};
		for (std::size_t next = 0; next < connected.size(); next++)
		{
			for (const std::array<int, 2> other : neighbors)
			{
				if (touch(connected[next], other) && !std::ranges::contains(connected, other)) connected.push_back(other);
			}
		}
		if (connected.size() < neighbors.size()) continue;
		cells[indices.at(neighbors[0])].second.units.append_range(cells[i].second.units);
		indices.erase(cells[i].first);
		cells[i].second.type = {};
	}
	std::erase_if(cells, [](const auto& cell) { return cell.second.type.empty(); });
	return cells;
}

// Its roads are pieces at any angle; ours are cells, for which it only counts what a piece is connected to.
void add_roads(const formats::SecondMap& map, formats::TerrainMap& terrain)
{
	std::map<uint32_t, const formats::SecondMap::Unit*> pieces;
	for (const formats::SecondMap::Unit& unit : map.units)
	{
		if (is_road(unit)) pieces.emplace(unit.id, &unit);
	}
	std::set<uint32_t> roads;
	std::set<uint32_t> paths;
	for (const auto& [id, piece] : pieces)
	{
		std::set<uint32_t>& cells = formats::normalize_entry_name(piece->type).starts_with("path") ? paths : roads;
		const auto add_line = [&](std::array<float, 2> end) { visit_line(piece->position, end, [&](int x, int y) { if (x < int(map.width) && y < int(map.height)) cells.insert(uint32_t(y) * terrain.size + uint32_t(x)); }); };
		add_line(piece->position);
		if (!piece->connection) continue;
		for (const uint32_t neighbor : piece->connection->neighbors)
		{
			// once for both
			if (const auto other = pieces.find(neighbor); other != pieces.end() && neighbor > id) add_line(other->second->position);
		}
	}
	terrain.roads.assign(roads.begin(), roads.end());
	terrain.paths.assign(paths.begin(), paths.end());
}

} // namespace

SecondMissionScenario make_second_mission_scenario(const GameData& data, const GameRules& rules, const formats::SecondMap& map, const std::vector<uint32_t>& epochs)
{
	SecondMissionScenario result{.scenario = {.terrain = make_terrain(data, map), .objects = {}, .players = {}, .script = std::nullopt}, .units = {}};
	if (!map.territories.empty()) add_territories(map, result.scenario.terrain);
	add_roads(map, result.scenario.terrain);
	const std::map<std::string, uint32_t> types = find_first_types(data);
	std::map<std::pair<uint32_t, uint32_t>, uint32_t> newest;
	const auto find_version = [&](uint32_t type, uint32_t player)
	{
		if (player == 0) return type;
		const auto [known, is_new] = newest.try_emplace({type, epochs[player]});
		if (is_new) known->second = find_newest(data, rules, type, epochs[player]);
		return known->second;
	};
	for (const auto& [cell, wall] : make_walls(map))
	{
		const auto type = types.find(std::string(wall.type));
		if (type == types.end() || wall.player >= epochs.size()) continue;
		for (const uint32_t unit : wall.units) result.units.emplace(unit, sim::EntityId(result.scenario.objects.size()));
		result.scenario.objects.push_back(make_object(map, find_version(type->second, wall.player), wall.player, {float(cell[0]) + 0.5f, float(cell[1]) + 0.5f}, 0.0f));
	}
	for (const formats::SecondMap::Unit& unit : map.units)
	{
		const auto type = types.find(formats::normalize_entry_name(unit.type));
		if (type == types.end() || unit.player >= epochs.size() || is_road(unit) || is_wall(unit)) continue;
		const uint32_t index = find_version(type->second, unit.player);
		// they have the same order in the game, see make_setup()
		result.units.emplace(unit.id, sim::EntityId(result.scenario.objects.size()));
		result.scenario.objects.push_back(make_object(map, index, unit.player, unit.position, unit.angle));
		if (rules.rules.types[index].is_bridge && unit.connection) result.scenario.objects.back().length = std::clamp(unit.connection->length, 1.0f, 39.0f);
	}
	for (std::size_t i = 0; i < map.trees.size(); i++)
	{
		const auto type = types.find(formats::normalize_entry_name(map.tree_names[map.trees[i].type]));
		if (type != types.end()) result.scenario.objects.push_back(make_object(map, type->second, 0, map.trees[i].position, get_tree_angle(i)));
	}
	return result;
}

std::vector<SecondMapInfo> find_second_maps(const std::filesystem::path& game_directory)
{
	std::vector<SecondMapInfo> maps;
	std::error_code error;
	for (std::filesystem::directory_iterator entry(game_directory / map_directory, error); !error && entry != std::filesystem::directory_iterator(); entry.increment(error))
	{
		if (entry->path().extension() != map_extension) continue;
		try
		{
			const formats::SecondMap map = formats::read_second_map_file(entry->path());
			if (map.start_positions.size() >= 2) maps.push_back({.name = entry->path().stem().string(), .path = entry->path(), .max_players = uint32_t(map.start_positions.size())});
		}
		catch (const std::exception& e)
		{
			spdlog::warn("{}: {}", entry->path().string(), e.what());
		}
	}
	std::ranges::sort(maps, {}, &SecondMapInfo::name);
	return maps;
}

formats::SecondMap load_second_map(const std::filesystem::path& game_directory, std::string_view name)
{
	// it comes from the name of a match, so it could be anything
	std::error_code error;
	for (std::filesystem::directory_iterator entry(game_directory / map_directory, error); !error && entry != std::filesystem::directory_iterator(); entry.increment(error))
	{
		if (entry->path().extension() == map_extension && entry->path().stem().string() == name) return formats::read_second_map_file(entry->path());
	}
	throw std::runtime_error(std::format("There is no map named \"{}\"", name));
}

formats::Scenario make_second_scenario(const GameData& data, const GameRules& rules, const formats::SecondMap& map, std::span<const uint32_t> regions, uint32_t epoch, uint32_t seed, bool has_territories, std::span<const uint32_t> teams)
{
	const uint32_t player_count = uint32_t(regions.size());
	if (map.start_positions.size() < player_count) throw std::runtime_error(std::format("The map only has room for {} players", map.start_positions.size()));
	formats::Scenario scenario{.terrain = make_terrain(data, map), .objects = {}, .players = {}, .script = std::nullopt};
	// there are none in the third game
	if (has_territories && !map.territories.empty()) add_territories(map, scenario.terrain);
	const std::map<std::string, uint32_t> types = find_first_types(data);
	Random random(seed);
	const auto add = [&](std::string_view name, uint32_t player, std::array<float, 2> position, float angle)
	{
		const auto type = types.find(formats::normalize_entry_name(name));
		if (type != types.end()) scenario.objects.push_back(make_object(map, player == 0 ? type->second : find_newest(data, rules, type->second, epoch), player, position, angle));
	};
	// what belongs to players is only for scenarios, and no map for skirmishes has roads
	for (const formats::SecondMap::Unit& unit : map.units)
	{
		if (unit.player == 0) add(unit.type, 0, unit.position, unit.angle);
	}
	for (std::size_t i = 0; i < map.trees.size(); i++) add(map.tree_names[map.trees[i].type], 0, map.trees[i].position, get_tree_angle(i));
	for (const formats::SecondMap::Site& site : map.sites)
	{
		if (site.kind != formats::SecondMap::Site::Kind::Village) add(get_deposit_name(site.kind), 0, site.position, 0.0f);
	}

	std::vector<std::array<float, 2>> places;
	for (const formats::SecondMap::StartPosition& start : map.start_positions) places.push_back(start.position);
	for (std::size_t i = places.size() - 1; i > 0; i--) std::swap(places[i], places[random.get(uint32_t(i + 1))]);
	if (has_allies(teams))
	{
		std::vector<std::array<int64_t, 2>> cells;
		for (const std::array<float, 2>& place : places) cells.push_back({int64_t(place[0]), int64_t(place[1])});
		std::vector<std::array<float, 2>> chosen;
		for (const std::size_t index : find_team_places(cells, teams, seed)) chosen.push_back(places[index]);
		places = std::move(chosen);
	}
	// some maps have no deposits, or only near a few of the places
	std::vector<std::array<float, 2>> taken;
	for (const formats::SecondMap::Unit& unit : map.units) taken.push_back(unit.position);
	for (const auto& tree : map.trees) taken.push_back(tree.position);
	for (const formats::SecondMap::Site& site : map.sites) taken.push_back(site.position);
	for (uint32_t player = 1; player <= player_count; player++)
	{
		const std::array<float, 2> town = places[player - 1];
		for (const std::string_view name : deposit_names)
		{
			if (!types.contains(formats::normalize_entry_name(name))) continue;
			const bool has_unit = std::ranges::any_of(map.units, [&](const formats::SecondMap::Unit& unit) { return formats::is_same_name(unit.type, name) && get_distance(unit.position, town) < max_deposit_distance; });
			const bool has_site = std::ranges::any_of(map.sites, [&](const formats::SecondMap::Site& site) { return site.kind != formats::SecondMap::Site::Kind::Village && get_deposit_name(site.kind) == name && get_distance(site.position, town) < max_deposit_distance; });
			if (has_unit || has_site) continue;
			const std::optional<std::array<float, 2>> place = find_deposit_place(map, scenario.terrain, taken, town, random);
			if (!place) continue;
			add(name, 0, *place, 0.0f);
			taken.push_back(*place);
		}
	}
	for (uint32_t player = 1; player <= player_count; player++)
	{
		const bool is_third = data.second_game->is_third();
		const ThirdTown& third_town = third_towns[std::min<std::size_t>(regions[player - 1], third_towns.size() - 1)];
		const std::string_view center_name = is_third ? third_town.center : usual_center_name;
		const std::string_view worker_name = is_third ? third_town.worker : usual_worker_name;
		const auto center_type = types.find(formats::normalize_entry_name(center_name));
		if (center_type == types.end()) throw std::runtime_error("The game has no city centers");
		const uint32_t size = rules.rules.types[center_type->second].size;
		// its cells fit to the others
		const float offset = float(size % 2) / 2.0f;
		const std::array<float, 2> center{std::round(places[player - 1][0] - offset) + offset, std::round(places[player - 1][1] - offset) + offset};
		add(center_name, player, center, 0.0f);
		for (uint32_t i = 0; i < starting_citizen_count; i++) add(worker_name, player, {center[0] + float(i % 3) - 1.0f, center[1] - float(size) / 2.0f - 1.0f - float(i / 3)}, 0.0f);
	}
	return scenario;
}
} // namespace app
