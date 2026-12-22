#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace formats
{
// A part of a RIFF file, which the music consists of (see docs/formats/music.md).
struct RiffChunk
{
	// four characters; of a list, those that tell what is in it
	std::string id;
	bool is_list;
	// without the header
	std::span<const std::byte> data;
};

// the chunks that follow each other in the data, such as the content of a list
std::vector<RiffChunk> read_riff_chunks(std::span<const std::byte> data);
// the content of a file that is a single list of this kind
std::vector<RiffChunk> read_riff_file(std::span<const std::byte> data, std::string_view id);
// null if there is none
const RiffChunk* find_chunk(std::span<const RiffChunk> chunks, std::string_view id);
// throws if there is none
const RiffChunk& get_chunk(std::span<const RiffChunk> chunks, std::string_view id);
} // namespace formats
