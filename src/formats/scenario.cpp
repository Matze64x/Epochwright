#include "formats/scenario.hpp"

#include <algorithm>
#include <format>
#include <optional>

#include "formats/byte_reader.hpp"
#include "formats/error.hpp"
#include "formats/packed_block.hpp"

namespace formats
{
namespace
{
constexpr uint32_t version = 231;
constexpr std::size_t chunk_header_byte_size = 16;
constexpr uint32_t first_chunk_type = 1;
constexpr uint32_t terrain_chunk_type = 4;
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
		if (zero != 0 || chunk_version != version || byte_size > reader.get_remaining()) return std::nullopt;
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

// The map's cells are stored in rows along the second coordinate, which are cut off where the rotated map ends. These are the
// cells of the row for a first coordinate, relative to the square that the map is in.
Range get_cell_row(int64_t width, int64_t height, int64_t x)
{
	return {.first = std::max(-x, x - 2 * height + 1) + height - 1, .last = std::min(2 * width - x, x + 1) + height - 1};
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

	const auto get_row = [&](uint32_t x) { return get_cell_row(map.width, map.height, x); };
	map.terrain_indices.assign(std::size_t(map.size) * map.size, TerrainMap::no_terrain);
	for (uint32_t x = 0; x < map.size; x++)
	{
		const Range row = get_row(x);
		for (int64_t y = row.first; y <= row.last; y++)
		{
			const uint8_t terrain_index = reader.read_u8();
			if (terrain_index == TerrainMap::no_terrain) throw FormatError("The map has a cell without terrain");
			map.terrain_indices[std::size_t(y) * map.size + x] = terrain_index;
			reader.read_u8(); // which of its corners are above the water
		}
	}

	constexpr std::size_t corner_byte_size = 5;
	if (reader.get_remaining() < corner_count * corner_byte_size) throw FormatError("The map has too few corners");
	map.corner_heights.assign((std::size_t(map.size) + 1) * (map.size + 1), 0.0f);
	for (uint32_t x = 0; x <= map.size; x++)
	{
		// the corners of the cells on both sides
		const Range before = get_row(x == 0 ? 0 : x - 1);
		const Range after = get_row(x == map.size ? x - 1 : x);
		for (int64_t y = std::min(before.first, after.first); y <= std::max(before.last, after.last) + 1; y++)
		{
			map.corner_heights[std::size_t(y) * (map.size + 1) + x] = reader.read_f32();
			reader.read_u8(); // a shade that belongs to a terrain type, perhaps for the minimap
		}
	}
	return map;
}
} // namespace

Scenario read_scenario(std::span<const std::byte> data)
{
	const std::vector<Chunk> chunks = find_chunks(data);
	const auto terrain_chunk = std::ranges::find(chunks, terrain_chunk_type, &Chunk::type);
	if (terrain_chunk == chunks.end()) throw FormatError("The scenario has no terrain");
	return Scenario{.terrain = read_terrain(unpack_block(terrain_chunk->data))};
}
} // namespace formats
