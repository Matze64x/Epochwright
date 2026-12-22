#include "formats/fixed_records.hpp"

#include <cstdint>
#include <format>

#include "formats/byte_reader.hpp"
#include "formats/error.hpp"

namespace formats
{
std::vector<std::span<const std::byte>> read_fixed_records(std::span<const std::byte> data, std::size_t record_byte_size, std::string_view table_name)
{
	ByteReader reader(data);
	const uint32_t record_count = reader.read_u32();
	if (reader.get_remaining() != record_count * record_byte_size) throw FormatError(std::format("The {} table has {} bytes for {} entries", table_name, reader.get_remaining(), record_count));
	std::vector<std::span<const std::byte>> records;
	records.reserve(record_count);
	for (uint32_t i = 0; i < record_count; i++) records.push_back(reader.read_bytes(record_byte_size));
	return records;
}
} // namespace formats
