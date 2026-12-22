#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "formats/dls.hpp"
#include "formats/music.hpp"
#include "music/reverb.hpp"

namespace music
{
// everything that a player needs for a piece of music
struct Piece
{
	formats::MusicSegment segment;
	formats::MusicStyle style;
	std::vector<std::shared_ptr<const formats::DlsCollection>> collections;
	ReverbSettings reverb;
};

// The instruments that come with Windows, which some pieces use as well. Null if they aren't there.
std::shared_ptr<const formats::DlsCollection> load_system_instruments();
// from the game's directory of music; throws if a file is missing or damaged
Piece load_piece(const std::filesystem::path& directory, const formats::MusicEntry& entry, std::shared_ptr<const formats::DlsCollection> system_instruments);
} // namespace music
