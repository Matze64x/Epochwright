#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace formats
{
// A library of 32-bit Windows code, as it lies in memory: the missions of Empire Earth II are written as such libraries.
struct LibraryImage
{
	// where the first byte is, for which the code was made
	uint32_t base = 0;
	std::vector<std::byte> bytes;
	// addresses by name
	std::map<std::string, uint32_t> exports;
	// The names of functions of the system, by the address at which the code looks for a pointer to them.
	std::map<uint32_t, std::string> imports;
};

// throws a FormatError if it isn't one
LibraryImage read_library_image(std::span<const std::byte> data);
} // namespace formats
