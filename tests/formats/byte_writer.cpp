#include "formats/byte_writer.hpp"

#include <bit>

namespace
{
void append_integer(std::vector<std::byte>& data, std::size_t value, uint32_t byte_size)
{
	for (uint32_t i = 0; i < byte_size; i++) data.push_back(std::byte((value >> (8 * i)) & 0xff));
}
} // namespace

void append_u8(std::vector<std::byte>& data, std::size_t value)
{
	append_integer(data, value, 1);
}

void append_u16(std::vector<std::byte>& data, std::size_t value)
{
	append_integer(data, value, 2);
}

void append_u32(std::vector<std::byte>& data, std::size_t value)
{
	append_integer(data, value, 4);
}

void append_f32(std::vector<std::byte>& data, std::initializer_list<float> values)
{
	for (const float value : values) append_u32(data, std::bit_cast<uint32_t>(value));
}

void append(std::vector<std::byte>& data, std::span<const std::byte> bytes)
{
	data.insert(data.end(), bytes.begin(), bytes.end());
}

void append_string(std::vector<std::byte>& data, std::string_view text)
{
	append_u32(data, text.size() + 1);
	append(data, std::as_bytes(std::span(text)));
	data.push_back(std::byte(0));
}
