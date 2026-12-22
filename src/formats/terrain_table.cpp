#include "formats/terrain_table.hpp"

#include <format>

#include "formats/byte_reader.hpp"
#include "formats/error.hpp"

namespace formats
{
namespace
{
constexpr std::size_t name_byte_size = 100;
constexpr std::size_t unknown_fields_byte_size = 88;
} // namespace

std::vector<TerrainEntry> read_terrain_table(std::span<const std::byte> data)
{
	ByteReader reader(data);
	const uint32_t entry_count = reader.read_u32();
	std::vector<TerrainEntry> entries;
	for (uint32_t i = 0; i < entry_count; i++)
	{
		TerrainEntry entry;
		entry.texture_path = reader.read_unterminated_string();
		entry.name = reader.read_padded_string(name_byte_size);
		entry.id = reader.read_u32();
		reader.read_u32(); // the entry's index, if it is used
		reader.read_u32(); // unknown
		entry.name_string_id = reader.read_u32();
		reader.read_bytes(unknown_fields_byte_size);
		entries.push_back(std::move(entry));
	}
	if (reader.get_remaining() != 0) throw FormatError(std::format("The terrain table is followed by {} unknown bytes", reader.get_remaining()));
	return entries;
}
} // namespace formats
