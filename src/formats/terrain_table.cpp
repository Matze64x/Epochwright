#include "formats/terrain_table.hpp"

#include <format>

#include "formats/byte_reader.hpp"
#include "formats/error.hpp"
#include "formats/texture_path.hpp"

namespace formats
{
namespace
{
constexpr std::size_t name_byte_size = 100;
constexpr std::size_t first_unknown_fields_byte_size = 8;
constexpr std::size_t last_unknown_fields_byte_size = 72;
} // namespace

std::vector<TerrainEntry> read_terrain_table(std::span<const std::byte> data)
{
	ByteReader reader(data);
	const uint32_t entry_count = reader.read_u32();
	std::vector<TerrainEntry> entries;
	for (uint32_t i = 0; i < entry_count; i++)
	{
		TerrainEntry entry;
		entry.texture_path = remove_texture_extension(reader.read_unterminated_string());
		entry.name = reader.read_padded_string(name_byte_size);
		entry.id = reader.read_u32();
		reader.read_u32(); // the entry's index, if it is used
		reader.read_u32(); // unknown
		entry.name_string_id = reader.read_u32();
		reader.read_bytes(first_unknown_fields_byte_size);
		entry.texture_column_count = reader.read_u32();
		entry.texture_row_count = reader.read_u32();
		reader.read_bytes(last_unknown_fields_byte_size);
		entries.push_back(std::move(entry));
	}
	if (reader.get_remaining() != 0) throw FormatError(std::format("The terrain table is followed by {} unknown bytes", reader.get_remaining()));
	return entries;
}
} // namespace formats
