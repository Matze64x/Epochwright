#include "formats/byte_reader.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <format>

#include "formats/error.hpp"

namespace formats
{
template<class T>
T ByteReader::read_integer()
{
	const std::span<const std::byte> bytes = read_bytes(sizeof(T));
	uint32_t value = 0;
	for (std::size_t i = 0; i < sizeof(T); i++) value |= std::to_integer<uint32_t>(bytes[i]) << (8 * i);
	return T(value);
}

uint8_t ByteReader::read_u8()
{
	return read_integer<uint8_t>();
}

uint16_t ByteReader::read_u16()
{
	return read_integer<uint16_t>();
}

uint32_t ByteReader::read_u32()
{
	return read_integer<uint32_t>();
}

float ByteReader::read_f32()
{
	const float value = std::bit_cast<float>(read_u32());
	if (!std::isfinite(value)) throw FormatError(std::format("The number at offset {} is not finite", position - sizeof(float)));
	return value;
}

float ByteReader::read_unchecked_f32()
{
	const float value = std::bit_cast<float>(read_u32());
	return std::isfinite(value) ? value : 0.0f;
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

std::string ByteReader::read_unterminated_string()
{
	return to_utf8(read_bytes(read_u32()));
}

std::string ByteReader::read_padded_string(std::size_t byte_size)
{
	const std::span<const std::byte> field = read_bytes(byte_size);
	return to_utf8(field.first(std::size_t(std::ranges::find(field, std::byte(0)) - field.begin())));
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
