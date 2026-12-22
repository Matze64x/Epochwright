#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace formats
{
// Colors that the game uses by number, from db/dbcolortable.dat (see docs/formats/dat.md). The first 16 are the players'.
struct ColorEntry
{
	std::string name;
	uint32_t id;
	// red, green and blue from 0 to 1
	std::array<float, 3> color;
};

std::vector<ColorEntry> read_color_table(std::span<const std::byte> data);
} // namespace formats
