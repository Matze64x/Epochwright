#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace formats
{
// Reads little-endian values one after another and throws a FormatError instead of reading past the end.
class ByteReader
{
public:
	explicit ByteReader(std::span<const std::byte> data) : data(data) {}

	uint8_t read_u8();
	uint16_t read_u16();
	uint32_t read_u32();
	// rejects infinity and NaN, which nothing in the game's files has a use for
	float read_f32();
	// for the few places where the files have such numbers after all: they become 0
	float read_unchecked_f32();
	std::span<const std::byte> read_bytes(std::size_t count);
	// a length that includes the terminating zero, then the characters, as UTF-8
	std::string read_string();
	// a length, then as many characters, as UTF-8
	std::string read_unterminated_string();
	// a field of fixed size, of which the text takes up the part before the first zero, as UTF-8
	std::string read_padded_string(std::size_t byte_size);
	std::size_t get_position() const { return position; }
	std::size_t get_remaining() const { return data.size() - position; }

private:
	std::span<const std::byte> data;
	std::size_t position = 0;

	template<class T>
	T read_integer();
};

// the game's text is Windows-1252, of which only the part shared with Latin-1 is supported
std::string to_utf8(std::span<const std::byte> latin1);
} // namespace formats
