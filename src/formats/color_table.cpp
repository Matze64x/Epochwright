#include "formats/color_table.hpp"

#include "formats/byte_reader.hpp"
#include "formats/fixed_records.hpp"

namespace formats
{
namespace
{
constexpr std::size_t record_byte_size = 168;
constexpr std::size_t name_byte_size = 100;
} // namespace

std::vector<ColorEntry> read_color_table(std::span<const std::byte> data)
{
	std::vector<ColorEntry> entries;
	for (const std::span<const std::byte> record : read_fixed_records(data, record_byte_size, "color"))
	{
		ByteReader reader(record);
		ColorEntry entry;
		entry.name = reader.read_padded_string(name_byte_size);
		entry.id = reader.read_u32();
		reader.read_u32(); // its index
		for (float& channel : entry.color) channel = reader.read_f32();
		entries.push_back(std::move(entry));
	}
	return entries;
}
} // namespace formats
