#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace formats
{
// The buttons for what a player can build, train, research or order, from db/dbbuttons.dat (see docs/formats/dat.md).
struct ButtonEntry
{
	std::string name;
	// as stored, like the paths of GraphicsEntry
	std::string texture_path;
	// TechEntry::button_id refers to it
	uint32_t id;
	// among the buttons that are shown at the same time; none if it is not shown there
	std::optional<uint32_t> position;
};

std::vector<ButtonEntry> read_button_table(std::span<const std::byte> data);
} // namespace formats
