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

	uint32_t read_u32();
	std::span<const std::byte> read_bytes(std::size_t count);
	// a length that includes the terminating zero, then the characters, as UTF-8
	std::string read_string();
	std::size_t get_position() const { return position; }

private:
	std::span<const std::byte> data;
	std::size_t position = 0;
};

// the game's text is Windows-1252, of which only the part shared with Latin-1 is supported
std::string to_utf8(std::span<const std::byte> latin1);
} // namespace formats
