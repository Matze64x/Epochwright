#include "formats/scenario.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <format>
#include <map>
#include <optional>
#include <string_view>
#include <tuple>
#include <utility>

#include "formats/byte_reader.hpp"
#include "formats/error.hpp"
#include "formats/packed_block.hpp"

namespace formats
{
namespace
{
// the first is that of the original, the others are the expansion's
constexpr std::array<uint32_t, 4> versions{231, 248, 249, 250};
constexpr std::size_t chunk_header_byte_size = 16;
constexpr uint32_t first_chunk_type = 1;
constexpr uint32_t terrain_chunk_type = 4;
constexpr uint32_t player_chunk_type = 5;
constexpr uint32_t script_chunk_type = 6;
// the largest maps of the game have less than 200
constexpr uint32_t max_side_length = 1024;

struct Chunk
{
	uint32_t type;
	std::span<const std::byte> data;
};

// none if there are no chunks at the offset or if they don't end with the data
std::optional<std::vector<Chunk>> read_chunks(std::span<const std::byte> data, std::size_t offset)
{
	std::vector<Chunk> chunks;
	while (offset < data.size())
	{
		if (data.size() - offset < chunk_header_byte_size) return std::nullopt;
		ByteReader reader(data.subspan(offset));
		const uint32_t zero = reader.read_u32();
		const uint32_t chunk_version = reader.read_u32();
		const uint32_t type = reader.read_u32();
		const uint32_t byte_size = reader.read_u32();
		if (zero != 0 || !std::ranges::contains(versions, chunk_version) || byte_size > reader.get_remaining()) return std::nullopt;
		if (chunks.empty() && type != first_chunk_type) return std::nullopt;
		chunks.push_back(Chunk{.type = type, .data = reader.read_bytes(byte_size)});
		offset += chunk_header_byte_size + byte_size;
	}
	return chunks;
}

// The chunks follow a briefing of unknown structure. So they are found by trying where they could start.
std::vector<Chunk> find_chunks(std::span<const std::byte> data)
{
	for (std::size_t offset = 0; offset + chunk_header_byte_size <= data.size(); offset++)
	{
		if (std::optional<std::vector<Chunk>> chunks = read_chunks(data, offset)) return std::move(*chunks);
	}
	throw FormatError("The data is not a scenario of a known version");
}

struct Range
{
	int64_t first;
	int64_t last;
};

// The first coordinates of the cells in a row, which is cut off where the rotated map ends.
Range get_cell_row(int64_t width, int64_t height, int64_t y)
{
	return {.first = std::max(-y, y - 2 * height + 1) + height - 1, .last = std::min(2 * width - y, y + 1) + height - 1};
}

TerrainMap read_terrain(std::span<const std::byte> data)
{
	ByteReader reader(data);
	TerrainMap map;
	map.width = reader.read_u32();
	map.height = reader.read_u32();
	reader.read_u32(); // always 17
	if (map.width == 0 || map.height == 0 || map.width > max_side_length || map.height > max_side_length) throw FormatError(std::format("The map has the size {} x {}", map.width, map.height));
	map.size = map.width + map.height;
	const std::size_t cell_count = 2 * std::size_t(map.width) * map.height + map.size;
	const std::size_t corner_count = cell_count + 2 * std::size_t(map.size) + 1;

	constexpr std::size_t cell_heights_byte_size = 44;
	reader.read_bytes(cell_count * cell_heights_byte_size); // the lowest of its corners, then zeros
	if (reader.read_u32() != map.width || reader.read_u32() != map.height) throw FormatError("The map's size changes");

	const auto get_row = [&](uint32_t y) { return get_cell_row(map.width, map.height, y); };
	map.terrain_indices.assign(std::size_t(map.size) * map.size, TerrainMap::no_terrain);
	for (uint32_t y = 0; y < map.size; y++)
	{
		const Range row = get_row(y);
		for (int64_t x = row.first; x <= row.last; x++)
		{
			const uint8_t terrain_index = reader.read_u8();
			if (terrain_index == TerrainMap::no_terrain) throw FormatError("The map has a cell without terrain");
			map.terrain_indices[std::size_t(y) * map.size + std::size_t(x)] = terrain_index;
			reader.read_u8(); // which of its corners are above the water
		}
	}

	constexpr std::size_t corner_byte_size = 5;
	if (reader.get_remaining() < corner_count * corner_byte_size) throw FormatError("The map has too few corners");
	map.corner_heights.assign((std::size_t(map.size) + 1) * (map.size + 1), 0.0f);
	for (uint32_t y = 0; y <= map.size; y++)
	{
		// the corners of the cells on both sides
		const Range before = get_row(y == 0 ? 0 : y - 1);
		const Range after = get_row(y == map.size ? y - 1 : y);
		for (int64_t x = std::min(before.first, after.first); x <= std::max(before.last, after.last) + 1; x++)
		{
			map.corner_heights[std::size_t(y) * (map.size + 1) + std::size_t(x)] = reader.read_f32();
			reader.read_u8(); // a shade that belongs to a terrain type, perhaps for the minimap
		}
	}
	return map;
}

// The start of an object, which all kinds of them share. What follows depends on the kind and isn't known well enough to skip it.
constexpr std::size_t object_header_byte_size = 37;
constexpr std::size_t passenger_count_offset = 45;
// after the passengers
constexpr std::size_t passenger_byte_size = 4;
constexpr uint32_t max_passenger_count = 200;
constexpr std::size_t waypoint_byte_size = 20;
// if there are no passengers and waypoints before it
constexpr std::size_t transform_offset = 65;
// from the start of the transform
constexpr std::size_t look_index_offset = 157;
constexpr std::size_t placement_byte_size = look_index_offset + sizeof(uint32_t);

struct FoundObject
{
	MapObject object;
	// at least this many bytes belong to it
	std::size_t byte_size;
	bool is_on_map;
	std::vector<uint32_t> passengers;
};

bool has_unit_rows(const std::array<float, 12>& transform)
{
	constexpr float tolerance = 0.02f;
	for (std::size_t row = 0; row < 3; row++)
	{
		const float* const values = &transform[row * 4];
		if (std::abs(values[0] * values[0] + values[1] * values[1] + values[2] * values[2] - 1.0f) > tolerance) return false;
	}
	return true;
}

// the part of an object that only those with a transform have
struct Placement
{
	std::array<float, 12> transform;
	uint32_t look_index;
	// MapObject::instance_id of those inside
	std::vector<uint32_t> passengers;
	// where it ends in the object
	std::size_t end;
};

std::optional<Placement> find_placement(std::span<const std::byte> data)
{
	if (data.size() < transform_offset) return std::nullopt;
	ByteReader reader(data.subspan(passenger_count_offset));
	const uint32_t passenger_count = reader.read_u32();
	if (passenger_count > max_passenger_count || reader.get_remaining() < (passenger_count + 1) * passenger_byte_size) return std::nullopt;
	std::vector<uint32_t> passengers;
	for (uint32_t i = 0; i < passenger_count; i++) passengers.push_back(reader.read_u32());
	const uint32_t waypoint_count = reader.read_u32();
	if (waypoint_count > data.size() / waypoint_byte_size) return std::nullopt;
	const std::size_t offset = transform_offset + passenger_count * passenger_byte_size + waypoint_count * waypoint_byte_size;
	if (data.size() < offset + placement_byte_size) return std::nullopt;
	std::array<float, 16> matrix;
	std::memcpy(matrix.data(), data.data() + offset, sizeof(matrix));
	if (!std::ranges::all_of(matrix, [](float value) { return std::isfinite(value); })) return std::nullopt;
	if (matrix[12] != 0.0f || matrix[13] != 0.0f || matrix[14] != 0.0f || matrix[15] != 1.0f) return std::nullopt;
	Placement placement{.transform = {}, .look_index = ByteReader(data.subspan(offset + look_index_offset)).read_u32(), .passengers = std::move(passengers), .end = offset + placement_byte_size};
	std::copy_n(matrix.begin(), placement.transform.size(), placement.transform.begin());
	if (!has_unit_rows(placement.transform)) return std::nullopt;
	return placement;
}

// none if there can't be an object at the start of the data
std::optional<FoundObject> find_object(std::span<const std::byte> data, const TerrainMap& map)
{
	constexpr uint32_t max_object_id = 9999;
	constexpr uint32_t max_kind = 15;
	constexpr uint32_t one_as_float = 0x3f800000;
	// where an object is that isn't on the map
	constexpr uint32_t nowhere = uint32_t(-10000);
	if (data.size() < object_header_byte_size) return std::nullopt;
	ByteReader reader(data);
	const uint32_t object_id = reader.read_u32();
	// first, as most data fails here
	if (object_id == 0 || object_id > max_object_id) return std::nullopt;
	if (reader.read_u8() > 1 || reader.read_u8() > 1) return std::nullopt;
	const uint32_t cell_x = reader.read_u32();
	const uint32_t cell_y = reader.read_u32();
	const bool is_on_map = cell_x != nowhere || cell_y != nowhere;
	if (is_on_map && (cell_x >= map.size || cell_y >= map.size || map.get_terrain_index(cell_x, cell_y) == TerrainMap::no_terrain)) return std::nullopt;
	const uint32_t instance_id = reader.read_u32();
	if (reader.read_u16() != 0 || reader.read_u8() > 1 || reader.read_u32() > max_kind || reader.read_u32() != one_as_float) return std::nullopt;

	FoundObject found{.object = {.object_id = object_id, .owner = instance_id >> 24, .cell_x = cell_x, .cell_y = cell_y, .transform = std::nullopt, .look_index = 0, .instance_id = instance_id}, .byte_size = object_header_byte_size, .is_on_map = is_on_map, .passengers = {}};
	if (std::optional<Placement> placement = find_placement(data))
	{
		found.object.transform = placement->transform;
		found.object.look_index = placement->look_index;
		found.byte_size = placement->end;
		found.passengers = std::move(placement->passengers);
	}
	return found;
}

// The objects are scattered over the data of the players, between things that are not known yet. So they are found by what they
// look like. Those of nature come first and are counted; as only they can be without a transform, the others are safe to find.
std::vector<MapObject> read_objects(std::span<const std::byte> data, const TerrainMap& map)
{
	constexpr std::string_view nature_name("\6\0\0\0World\0", 10);
	const std::span<const std::byte> name = std::as_bytes(std::span(nature_name));
	const auto nature = std::ranges::search(data, name);
	if (nature.empty()) throw FormatError("The scenario has no objects");
	std::size_t offset = std::size_t(nature.end() - data.begin());
	ByteReader reader(data.subspan(offset));
	const uint32_t nature_count = reader.read_u32();
	reader.read_u32(); // not known
	offset += reader.get_position();

	std::vector<MapObject> objects;
	std::vector<bool> are_on_map;
	// by passenger
	std::map<uint32_t, uint32_t> carriers;
	uint32_t found_nature_count = 0;
	while (offset < data.size())
	{
		const std::optional<FoundObject> found = find_object(data.subspan(offset), map);
		const bool is_nature = found_nature_count < nature_count;
		if (found && (is_nature ? found->object.owner == 0 : found->object.transform.has_value()))
		{
			if (is_nature) found_nature_count++;
			for (const uint32_t passenger : found->passengers) carriers.emplace(passenger, found->object.instance_id);
			objects.push_back(found->object);
			are_on_map.push_back(found->is_on_map);
			offset += found->byte_size;
		}
		else offset++;
	}
	if (found_nature_count < nature_count) throw FormatError(std::format("The scenario has {} of its {} natural objects", found_nature_count, nature_count));

	// where those are that carry something
	std::map<uint32_t, std::pair<uint32_t, uint32_t>> cells;
	for (std::size_t i = 0; i < objects.size(); i++)
	{
		if (are_on_map[i]) cells.emplace(objects[i].instance_id, std::pair(objects[i].cell_x, objects[i].cell_y));
	}
	std::vector<MapObject> used_objects;
	for (std::size_t i = 0; i < objects.size(); i++)
	{
		MapObject& object = objects[i];
		const auto carrier = carriers.find(object.instance_id);
		const auto cell = carrier == carriers.end() || object.owner == 0 ? cells.end() : cells.find(carrier->second);
		if (cell != cells.end() && carrier->second != object.instance_id)
		{
			object.carrier_id = carrier->second;
			std::tie(object.cell_x, object.cell_y) = cell->second;
		}
		else if (!are_on_map[i]) continue;
		used_objects.push_back(std::move(object));
	}
	return used_objects;
}

// nature and 16 others
constexpr std::size_t player_count = 17;

struct PlayerStart
{
	std::size_t offset;
	std::size_t contents_offset;
	ScenarioPlayer player;
};

uint32_t peek_u32(std::span<const std::byte> data, std::size_t offset)
{
	return ByteReader(data.subspan(offset)).read_u32();
}

// The parts of the players follow each other: a number, a color and a name, and then much that isn't known.
std::optional<PlayerStart> find_player(std::span<const std::byte> data, std::size_t offset, uint32_t number)
{
	constexpr std::size_t header_byte_size = 5 * sizeof(uint32_t);
	constexpr uint32_t max_name_size = 60;
	for (; offset + header_byte_size <= data.size(); offset++)
	{
		if (data[offset] != std::byte(number) || peek_u32(data, offset) != number) continue;
		const uint32_t name_size = peek_u32(data, offset + 4 * sizeof(uint32_t));
		if (name_size < 2 || name_size > max_name_size || data.size() - offset - header_byte_size < name_size) continue;
		const std::span<const std::byte> name = data.subspan(offset + header_byte_size, name_size);
		if (name.back() != std::byte(0) || !std::ranges::all_of(name.first(name_size - 1), [](std::byte character) { return character >= std::byte(' '); })) continue;
		PlayerStart start{.offset = offset, .contents_offset = offset + header_byte_size + name_size, .player = {}};
		std::memcpy(start.player.color.data(), data.data() + offset + sizeof(uint32_t), sizeof(start.player.color));
		// what isn't a color is mostly a very small number
		if (!std::ranges::all_of(start.player.color, [](float value) { return value == 0.0f || (value > 0.001f && value <= 1.0f); })) continue;
		start.player.name = to_utf8(name.first(name_size - 1));
		return start;
	}
	return std::nullopt;
}

// by player, an ally (0) or an enemy (1), each followed by a flag that is always set; it is an ally of itself
std::optional<std::size_t> find_relations(std::span<const std::byte> data, std::size_t number)
{
	constexpr std::size_t entry_byte_size = 5;
	for (std::size_t offset = 0; offset + player_count * entry_byte_size <= data.size(); offset++)
	{
		const auto get_relation = [&](std::size_t i) { return peek_u32(data, offset + i * entry_byte_size); };
		const auto is_entry = [&](std::size_t i) { return data[offset + i * entry_byte_size + 4] == std::byte(1) && get_relation(i) <= 3; };
		std::size_t i = 0;
		while (i < player_count && is_entry(i)) i++;
		if (i == player_count && get_relation(number) == 0) return offset;
	}
	return std::nullopt;
}

void read_player_state(std::span<const std::byte> data, std::size_t number, ScenarioPlayer& player)
{
	constexpr std::size_t relation_byte_size = 5;
	const std::optional<std::size_t> relations = find_relations(data, number);
	if (!relations) return;
	for (std::size_t i = 0; i < player_count; i++) player.enemies.push_back(peek_u32(data, *relations + i * relation_byte_size) != 0);

	// the technologies: a flag, the number of epochs, something else, and their count
	constexpr std::size_t list_offset = 13;
	constexpr std::size_t tech_byte_size = 7;
	constexpr uint32_t max_tech_count = 1000;
	for (std::size_t offset = *relations; offset-- > 0;)
	{
		if (data[offset] != std::byte(1) || *relations - offset < list_offset) continue;
		const uint32_t epoch_count = peek_u32(data, offset + 1);
		if (epoch_count != 14 && epoch_count != 15) continue;
		const uint32_t tech_count = peek_u32(data, offset + 9);
		if (tech_count == 0 || tech_count > max_tech_count) continue;
		// what follows it differs between the two games
		const std::size_t end = offset + list_offset + tech_count * tech_byte_size;
		const std::size_t resources = end + (epoch_count == 14 ? 72 : 76);
		constexpr uint32_t resource_count = 7;
		if (resources + (1 + resource_count) * sizeof(uint32_t) > *relations || peek_u32(data, resources) != resource_count) continue;
		ByteReader reader(data.subspan(offset + list_offset));
		for (uint32_t i = 0; i < tech_count; i++)
		{
			ScenarioPlayer::Tech tech{.number = int32_t(reader.read_u32())};
			tech.is_done = reader.read_u8() != 0;
			reader.read_u8(); // that it is outdated
			tech.is_forbidden = reader.read_u8() != 0;
			player.techs.push_back(tech);
		}
		ByteReader amounts(data.subspan(resources + 3 * sizeof(uint32_t)));
		for (uint32_t* const amount : {&player.food, &player.wood, &player.stone, &player.gold, &player.iron}) *amount = amounts.read_u32();
		return;
	}
}

std::vector<ScenarioPlayer> read_players(std::span<const std::byte> data)
{
	std::vector<PlayerStart> starts;
	std::size_t offset = 0;
	for (uint32_t i = 0; i < player_count; i++)
	{
		std::optional<PlayerStart> start = find_player(data, offset, i);
		if (!start) break;
		offset = start->contents_offset;
		starts.push_back(std::move(*start));
	}
	std::vector<ScenarioPlayer> players;
	for (std::size_t i = 0; i < starts.size(); i++)
	{
		const std::size_t end = i + 1 < starts.size() ? starts[i + 1].offset : data.size();
		if (i > 0) read_player_state(data.subspan(starts[i].contents_offset, end - starts[i].contents_offset), i, starts[i].player);
		players.push_back(std::move(starts[i].player));
	}
	return players;
}
} // namespace

TerrainMap make_flat_terrain(uint32_t width, uint32_t height, uint8_t terrain_index)
{
	TerrainMap map{.width = width, .height = height, .size = width + height, .terrain_indices = {}, .corner_heights = {}};
	map.terrain_indices.assign(std::size_t(map.size) * map.size, TerrainMap::no_terrain);
	map.corner_heights.assign((std::size_t(map.size) + 1) * (map.size + 1), 0.0f);
	for (uint32_t y = 0; y < map.size; y++)
	{
		const Range row = get_cell_row(width, height, y);
		for (int64_t x = row.first; x <= row.last; x++) map.terrain_indices[std::size_t(y) * map.size + std::size_t(x)] = terrain_index;
	}
	return map;
}

Scenario read_scenario(std::span<const std::byte> data)
{
	const std::vector<Chunk> chunks = find_chunks(data);
	const auto terrain_chunk = std::ranges::find(chunks, terrain_chunk_type, &Chunk::type);
	if (terrain_chunk == chunks.end()) throw FormatError("The scenario has no terrain");
	const auto player_chunk = std::ranges::find(chunks, player_chunk_type, &Chunk::type);
	if (player_chunk == chunks.end()) throw FormatError("The scenario has no players");
	Scenario scenario{.terrain = read_terrain(unpack_block(terrain_chunk->data)), .objects = {}, .players = {}, .script = std::nullopt};
	const std::vector<std::byte> players = unpack_block(player_chunk->data);
	scenario.objects = read_objects(players, scenario.terrain);
	scenario.players = read_players(players);
	const auto script_chunk = std::ranges::find(chunks, script_chunk_type, &Chunk::type);
	if (script_chunk != chunks.end()) scenario.script = read_scenario_script(unpack_block(script_chunk->data));
	return scenario;
}
} // namespace formats
