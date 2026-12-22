#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace formats
{
// Everything that can be heard, from db/dbsounds.dat (see docs/formats/dat.md).
struct SoundEntry
{
	std::string name;
	// in the archive; empty for unused entries
	std::string path;
	// what the other tables refer to; unused entries don't have a unique one
	uint32_t number;
	bool is_repeated;
	// from 0 to 100
	uint32_t volume;
};

std::vector<SoundEntry> read_sound_table(std::span<const std::byte> data);
} // namespace formats
