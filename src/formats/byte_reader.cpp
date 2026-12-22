#include "formats/byte_reader.hpp"

#include <format>

#include "formats/error.hpp"

namespace formats
{
uint32_t ByteReader::read_u32()
{
	const std::span<const std::byte> bytes = read_bytes(4);
	uint32_t value = 0;
	for (std::size_t i = 0; i < 4; i++) value |= std::to_integer<uint32_t>(bytes[i]) << (8 * i);
	return value;
}

std::span<const std::byte> ByteReader::read_bytes(std::size_t count)
{
	if (count > data.size() - position) throw FormatError(std::format("{} bytes expected at offset {}, but only {} are left", count, position, data.size() - position));
	const std::span<const std::byte> bytes = data.subspan(position, count);
	position += count;
	return bytes;
}

std::string ByteReader::read_string()
{
	const std::size_t start = position;
	const std::span<const std::byte> bytes = read_bytes(read_u32());
	if (bytes.empty() || bytes.back() != std::byte(0)) throw FormatError(std::format("The string at offset {} has no terminating zero", start));
	return to_utf8(bytes.first(bytes.size() - 1));
}

std::string to_utf8(std::span<const std::byte> latin1)
{
	std::string text;
	text.reserve(latin1.size());
	for (const std::byte byte : latin1)
	{
		const uint32_t character = std::to_integer<uint32_t>(byte);
		if (character < 0x80) text.push_back(char(character));
		else
		{
			text.push_back(char(0xc0 | (character >> 6)));
			text.push_back(char(0x80 | (character & 0x3f)));
		}
	}
	return text;
}
} // namespace formats
