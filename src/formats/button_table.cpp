#include "formats/button_table.hpp"

#include "formats/byte_reader.hpp"
#include "formats/fixed_records.hpp"
#include "formats/texture_path.hpp"

namespace formats
{
namespace
{
constexpr std::size_t record_byte_size = 224;
constexpr std::size_t text_byte_size = 100;
constexpr std::size_t id_offset = 204;
constexpr std::size_t position_offset = 216;
constexpr uint32_t no_position = 0xffffffff;
} // namespace

std::vector<ButtonEntry> read_button_table(std::span<const std::byte> data)
{
	std::vector<ButtonEntry> entries;
	for (const std::span<const std::byte> record : read_fixed_records(data, record_byte_size, "button"))
	{
		ByteReader reader(record);
		ButtonEntry entry;
		entry.name = reader.read_padded_string(text_byte_size);
		entry.texture_path = remove_texture_extension(reader.read_padded_string(text_byte_size));
		entry.id = ByteReader(record.subspan(id_offset)).read_u32();
		const uint32_t position = ByteReader(record.subspan(position_offset)).read_u32();
		if (position != no_position) entry.position = position;
		entries.push_back(std::move(entry));
	}
	return entries;
}
} // namespace formats
