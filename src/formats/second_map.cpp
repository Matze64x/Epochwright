#include "formats/second_map.hpp"

#include <algorithm>
#include <format>
#include <string_view>
#include <utility>

#include "formats/byte_reader.hpp"
#include "formats/error.hpp"

namespace formats
{
namespace
{
constexpr std::string_view magic = "LChunkFile";
// after the magic and a checksum
constexpr std::size_t first_chunk_offset = 14;
constexpr std::size_t name_byte_size = 4;
constexpr uint32_t no_offset = 0xffffffff;
constexpr uint32_t max_depth = 16;
// the largest of the game's maps has 450 x 322 cells
constexpr uint32_t max_map_size = 1024;
constexpr uint32_t max_player_count = 64;
constexpr float positions_per_cell = 128.0f;

struct Chunk
{
	std::string name;
	// up to its first child, or all if there is none
	std::span<const std::byte> data;
	std::vector<Chunk> children;

	const Chunk* find(std::string_view child_name) const
	{
		const auto it = std::ranges::find(children, child_name, &Chunk::name);
		return it == children.end() ? nullptr : &*it;
	}
	const Chunk& get(std::string_view child_name) const
	{
		const Chunk* const child = find(child_name);
		if (!child) throw FormatError(std::format("The map has no \"{}\"", child_name));
		return *child;
	}
};

// the chunk at the offset and its siblings
std::vector<Chunk> read_chunks(std::span<const std::byte> file, std::size_t offset, uint32_t depth)
{
	if (depth > max_depth) throw FormatError("The map has too many chunks within each other");
	std::vector<Chunk> chunks;
	while (true)
	{
		if (offset > file.size()) throw FormatError("The map has a chunk after its end");
		ByteReader reader(file.subspan(offset));
		Chunk& chunk = chunks.emplace_back();
		chunk.name = to_utf8(reader.read_bytes(name_byte_size));
		const std::size_t end = reader.read_u32();
		// the version, always 1
		reader.read_u32();
		const uint32_t next = reader.read_u32();
		const uint32_t child = reader.read_u32();
		const std::size_t data_start = offset + reader.get_position();
		const std::size_t data_end = child == no_offset ? end : child;
		// everything follows what refers to it, so this ends
		if (end > file.size() || data_end < data_start || data_end > end || (next != no_offset && next <= offset)) throw FormatError(std::format("The map's chunk \"{}\" has an invalid size", chunk.name));
		chunk.data = file.subspan(data_start, data_end - data_start);
		if (child != no_offset) chunk.children = read_chunks(file.first(end), child, depth + 1);
		if (next == no_offset) return chunks;
		offset = next;
	}
}

// a length of 16 bits, then the characters
std::string read_text(ByteReader& reader)
{
	const std::size_t length = reader.read_u16();
	return to_utf8(reader.read_bytes(length));
}

void check_count(const ByteReader& reader, std::size_t count, std::size_t element_byte_size)
{
	if (count > reader.get_remaining() / element_byte_size) throw FormatError(std::format("The map has too little data for {} elements", count));
}

std::array<float, 2> check_position(const SecondMap& map, float x, float y)
{
	return {std::clamp(x, 0.0f, float(map.width)), std::clamp(y, 0.0f, float(map.height))};
}

void read_terrain(const Chunk& chunk, SecondMap& map)
{
	ByteReader reader(chunk.data);
	const uint32_t column_count = reader.read_u32();
	const uint32_t row_count = reader.read_u32();
	if (column_count < 2 || row_count < 2 || column_count > max_map_size + 1 || row_count > max_map_size + 1) throw FormatError(std::format("The map has an invalid size of {}x{}", column_count, row_count));
	map.width = column_count - 1;
	map.height = row_count - 1;
	const std::size_t corner_count = std::size_t(column_count) * row_count;
	check_count(reader, corner_count, sizeof(float) + sizeof(uint16_t) + sizeof(uint32_t));
	map.heights.resize(corner_count);
	for (float& height : map.heights) height = reader.read_f32();
	map.terrain_indices.resize(corner_count);
	for (uint16_t& index : map.terrain_indices) index = reader.read_u16();
	// the color that each corner is tinted in, which is always a neutral gray
	reader.read_bytes(corner_count * sizeof(uint32_t));
	map.climate = read_text(reader);

	const uint32_t cliff_count = reader.read_u32();
	check_count(reader, cliff_count, 12);
	for (uint32_t i = 0; i < cliff_count; i++)
	{
		SecondMap::Cliff cliff{.x = reader.read_u16(), .y = 0, .sides = {}};
		cliff.y = reader.read_u16();
		if (cliff.x >= map.width || cliff.y >= map.height) throw FormatError("The map has a cliff outside of it");
		const std::array<uint8_t, 2> sides{reader.read_u8(), reader.read_u8()};
		for (std::size_t side = 0; side < cliff.sides.size(); side++)
		{
			// a signed number of four bits
			const int value = (sides[side / 2] >> (side % 2 * 4)) & 15;
			cliff.sides[side] = int8_t(value < 8 ? value : value - 16);
		}
		// how it is cut into triangles, and its kind of terrain
		reader.read_bytes(6);
		map.cliffs.push_back(cliff);
	}
	// always 0
	reader.read_u32();
	const uint32_t name_count = reader.read_u32();
	check_count(reader, name_count, sizeof(uint16_t));
	for (uint32_t i = 0; i < name_count; i++) map.terrain_names.push_back(read_text(reader));
	if (std::ranges::any_of(map.terrain_indices, [&](uint16_t index) { return index >= name_count; })) throw FormatError("The map has a kind of terrain without a name");
}

void read_territories(const Chunk& chunk, SecondMap& map)
{
	ByteReader reader(chunk.data);
	// whether there are any
	if (reader.read_u8() == 0) return;
	map.territory_count = reader.read_u32();
	// unknown, always 1
	reader.read_u8();
	const std::size_t cell_count = std::size_t(map.width) * map.height;
	check_count(reader, cell_count, sizeof(int32_t));
	map.territories.resize(cell_count);
	for (int32_t& territory : map.territories)
	{
		territory = int32_t(reader.read_u32());
		if (territory < -1 || territory > int32_t(map.territory_count)) throw FormatError("The map has a cell in a territory that doesn't exist");
	}
}

void read_trees(const Chunk& chunk, SecondMap& map)
{
	ByteReader reader(chunk.data);
	// the map's size again
	reader.read_bytes(2 * sizeof(uint32_t));
	const uint32_t count = reader.read_u32();
	check_count(reader, count, 9);
	map.trees.reserve(count);
	for (uint32_t i = 0; i < count; i++)
	{
		const float x = float(reader.read_u16()) / positions_per_cell;
		const float y = float(reader.read_u16()) / positions_per_cell;
		const std::string name = read_text(reader);
		// unknown, nearly always the same
		reader.read_bytes(3);
		const auto it = std::ranges::find(map.tree_names, name);
		const uint32_t type = uint32_t(it - map.tree_names.begin());
		if (it == map.tree_names.end()) map.tree_names.push_back(name);
		map.trees.push_back({.type = type, .position = check_position(map, x, y)});
	}
}

SecondMap::Unit read_unit(const Chunk& chunk, const SecondMap& map, uint32_t player)
{
	ByteReader reader(chunk.data);
	SecondMap::Unit unit{};
	unit.id = reader.read_u32();
	const float x = reader.read_f32();
	const float y = reader.read_f32();
	unit.position = check_position(map, x, y);
	// always 1, like what follows the angle
	reader.read_f32();
	unit.angle = reader.read_f32();
	reader.read_f32();
	unit.type = read_text(reader);
	unit.player = player;
	return unit;
}

void read_start_positions(const Chunk& chunk, SecondMap& map)
{
	for (const Chunk& child : chunk.children)
	{
		if (child.name != "SPos") continue;
		ByteReader reader(child.data);
		const float x = reader.read_f32();
		const float y = reader.read_f32();
		map.start_positions.push_back({.player = reader.read_u32(), .position = check_position(map, x, y)});
	}
}
} // namespace

SecondMap read_second_map(std::span<const std::byte> data)
{
	const std::string start = to_utf8(data.first(std::min(data.size(), magic.size())));
	if (start != magic || data.size() < first_chunk_offset) throw FormatError("The file is not a map of Empire Earth II");
	const Chunk file{.name = {}, .data = {}, .children = read_chunks(data, first_chunk_offset, 0)};
	const Chunk& map_chunk = file.get("Wrld");
	SecondMap map;
	// the first one is the ground, the second one has the territories
	bool has_terrain = false;
	for (const Chunk& chunk : map_chunk.children)
	{
		if (chunk.name != "Terr") continue;
		if (std::exchange(has_terrain, true)) read_territories(chunk, map);
		else read_terrain(chunk, map);
	}
	if (!has_terrain) throw FormatError("The map has no ground");
	if (const Chunk* const positions = map_chunk.find("SPSL")) read_start_positions(*positions, map);
	// what is on it; everything belongs to the player before it
	uint32_t player = 0;
	for (const Chunk& chunk : map_chunk.get("Wrld").children)
	{
		if (chunk.name == "Plyr")
		{
			player = ByteReader(chunk.data).read_u32();
			if (player > max_player_count) throw FormatError("The map has too many players");
		}
		else if (chunk.name == "Unit") map.units.push_back(read_unit(chunk, map, player));
		else if (chunk.name == "UtFt") read_trees(chunk, map);
	}
	return map;
}
} // namespace formats
