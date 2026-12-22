#include "formats/sound_table.hpp"

#include <format>

#include "formats/byte_reader.hpp"
#include "formats/error.hpp"

namespace formats
{
namespace
{
constexpr std::size_t name_byte_size = 100;
} // namespace

std::vector<SoundEntry> read_sound_table(std::span<const std::byte> data)
{
	ByteReader reader(data);
	const uint32_t entry_count = reader.read_u32();
	std::vector<SoundEntry> entries;
	for (uint32_t i = 0; i < entry_count; i++)
	{
		SoundEntry entry;
		entry.path = reader.read_unterminated_string();
		entry.name = reader.read_padded_string(name_byte_size);
		reader.read_u32(); // another number
		entry.number = reader.read_u32();
		for (int j = 0; j < 3; j++) reader.read_u32(); // probably how many may be heard at once, and which of them
		entry.is_repeated = reader.read_u32() != 0;
		entry.volume = reader.read_u32();
		reader.read_u32(); // always 0
		entries.push_back(std::move(entry));
	}
	if (reader.get_remaining() != 0) throw FormatError(std::format("The sound table is followed by {} unknown bytes", reader.get_remaining()));
	return entries;
}
} // namespace formats
