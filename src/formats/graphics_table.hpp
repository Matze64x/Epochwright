#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace formats
{
// What objects look like, from db/dbgraphics.dat (see docs/formats/dat.md). Paths are as stored: relative to the archive,
// with backslashes and without an extension. They are empty if there is none.
struct GraphicsEntry
{
	struct Look
	{
		std::string model_path;
		std::string texture_path;
	};

	static constexpr std::size_t alternative_look_count = 14;

	std::string name;
	// not what ObjectEntry::graphics_index refers to, which is the position in the table; unused entries share the number 0
	uint32_t id;
	Look look;
	// while the object does something else, such as a citizen that carries wood
	std::array<Look, alternative_look_count> alternative_looks;
	std::string shadow_texture_path;
	// SoundEntry::number of its attack
	std::optional<uint32_t> attack_sound;
};

std::vector<GraphicsEntry> read_graphics_table(std::span<const std::byte> data);
} // namespace formats
