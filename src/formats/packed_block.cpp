#include "formats/packed_block.hpp"

#include <algorithm>
#include <cstdint>
#include <string_view>

#include "formats/byte_reader.hpp"
#include "formats/dcl.hpp"
#include "formats/error.hpp"

namespace formats
{
namespace
{
constexpr std::string_view magic = "PK01";
constexpr std::size_t header_byte_size = 12;
} // namespace

bool is_packed_block(std::span<const std::byte> data)
{
	return data.size() >= magic.size() && std::ranges::equal(data.first(magic.size()), std::as_bytes(std::span(magic)));
}

std::vector<std::byte> unpack_block(std::span<const std::byte> data)
{
	if (!is_packed_block(data)) throw FormatError("The data is not packed");
	ByteReader reader(data.subspan(magic.size()));
	const uint32_t unpacked_byte_size = reader.read_u32();
	if (reader.read_u32() != 0) throw FormatError("The packed data has an unknown header");
	return explode(data.subspan(header_byte_size), unpacked_byte_size);
}
} // namespace formats
