#include "formats/object_table.hpp"

#include <format>

#include "formats/byte_reader.hpp"
#include "formats/error.hpp"

namespace formats
{
namespace
{
constexpr std::size_t record_byte_size = 1948;
constexpr std::size_t text_byte_size = 100;
constexpr std::size_t id_offset = 116;
constexpr std::size_t ai_script_name_offset = 236;
constexpr std::size_t tile_count_offset = 404;
constexpr std::size_t collision_radius_offset = 516;
constexpr std::size_t tech_id_offset = 888;
} // namespace

std::vector<ObjectEntry> read_object_table(std::span<const std::byte> data)
{
	ByteReader reader(data);
	const uint32_t entry_count = reader.read_u32();
	if (reader.get_remaining() != entry_count * record_byte_size) throw FormatError(std::format("The object table has {} bytes for {} entries", reader.get_remaining(), entry_count));
	std::vector<ObjectEntry> entries;
	entries.reserve(entry_count);
	for (uint32_t i = 0; i < entry_count; i++)
	{
		const std::span<const std::byte> record = reader.read_bytes(record_byte_size);
		const auto read_at = [&](std::size_t offset) { return ByteReader(record.subspan(offset)); };
		ObjectEntry entry;
		entry.name = read_at(0).read_padded_string(text_byte_size);
		entry.id = read_at(id_offset).read_u32();
		entry.ai_script_name = read_at(ai_script_name_offset).read_padded_string(text_byte_size);
		entry.tile_count = read_at(tile_count_offset).read_u32();
		entry.collision_radius = read_at(collision_radius_offset).read_f32();
		entry.tech_id = read_at(tech_id_offset).read_u32();
		entries.push_back(std::move(entry));
	}
	return entries;
}
} // namespace formats
