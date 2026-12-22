#include "formats/riff.hpp"

#include <algorithm>

#include "formats/byte_reader.hpp"
#include "formats/error.hpp"

namespace formats
{
namespace
{
constexpr std::size_t id_byte_size = 4;
} // namespace

std::vector<RiffChunk> read_riff_chunks(std::span<const std::byte> data)
{
	std::vector<RiffChunk> chunks;
	ByteReader reader(data);
	const auto read_id = [](ByteReader& source)
	{
		const std::span<const std::byte> bytes = source.read_bytes(id_byte_size);
		return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
	};
	while (reader.get_remaining() >= 2 * id_byte_size)
	{
		RiffChunk chunk{.id = read_id(reader), .is_list = false, .data = {}};
		const uint32_t byte_size = reader.read_u32();
		chunk.data = reader.read_bytes(byte_size);
		if (chunk.id == "RIFF" || chunk.id == "LIST")
		{
			ByteReader content(chunk.data);
			chunk.id = read_id(content);
			chunk.is_list = true;
			chunk.data = chunk.data.subspan(id_byte_size);
		}
		// they start at even positions
		if (byte_size % 2 == 1 && reader.get_remaining() > 0) reader.read_u8();
		chunks.push_back(std::move(chunk));
	}
	return chunks;
}

std::vector<RiffChunk> read_riff_file(std::span<const std::byte> data, std::string_view id)
{
	const std::vector<RiffChunk> chunks = read_riff_chunks(data);
	if (chunks.empty() || !chunks[0].is_list || chunks[0].id != id) throw FormatError("The file is not of the kind \"" + std::string(id) + "\"");
	return read_riff_chunks(chunks[0].data);
}

const RiffChunk* find_chunk(std::span<const RiffChunk> chunks, std::string_view id)
{
	const auto chunk = std::ranges::find(chunks, id, &RiffChunk::id);
	return chunk == chunks.end() ? nullptr : &*chunk;
}

const RiffChunk& get_chunk(std::span<const RiffChunk> chunks, std::string_view id)
{
	const RiffChunk* const chunk = find_chunk(chunks, id);
	if (!chunk) throw FormatError("There is no chunk \"" + std::string(id) + "\"");
	return *chunk;
}
} // namespace formats
