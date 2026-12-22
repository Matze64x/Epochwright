#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

// Writes the bits of packed data for tests. It knows only the few codes that the tests need.
class ImplodeWriter
{
public:
	explicit ImplodeWriter(uint32_t dictionary_bits = 6);
	void add_literal(std::byte value);
	// a match of length 3 at a distance of 1 to 64 bytes
	void add_match_of_3(uint32_t distance);
	std::vector<std::byte> finish();

private:
	std::vector<std::byte> bytes;
	uint32_t bit_count = 0;
	uint32_t dictionary_bits;

	void add_bits(uint32_t value, uint32_t count);
};

std::vector<std::byte> to_bytes(std::string_view text);
// packs everything as literals
std::vector<std::byte> implode_literals(std::span<const std::byte> data);
