#include "formats/graphics_table.hpp"

#include <format>

#include "formats/byte_reader.hpp"
#include "formats/error.hpp"

namespace formats
{
namespace
{
constexpr std::size_t internal_name_byte_size = 100;
constexpr std::size_t fields_before_sound_byte_size = 48;
constexpr std::size_t fields_after_sound_byte_size = 560;
constexpr uint32_t no_sound = 0xffffffff;
} // namespace

std::vector<GraphicsEntry> read_graphics_table(std::span<const std::byte> data)
{
	ByteReader reader(data);
	const uint32_t entry_count = reader.read_u32();
	std::vector<GraphicsEntry> entries;
	for (uint32_t i = 0; i < entry_count; i++)
	{
		GraphicsEntry entry;
		entry.name = reader.read_unterminated_string();
		entry.look.model_path = reader.read_unterminated_string();
		entry.look.texture_path = reader.read_unterminated_string();
		for (GraphicsEntry::Look& look : entry.alternative_looks)
		{
			// here the texture comes first
			look.texture_path = reader.read_unterminated_string();
			look.model_path = reader.read_unterminated_string();
		}
		if (!reader.read_unterminated_string().empty()) throw FormatError(std::format("The graphics entry \"{}\" uses an unknown field", entry.name));
		entry.shadow_texture_path = reader.read_unterminated_string();
		reader.read_bytes(internal_name_byte_size); // the name once more
		entry.id = reader.read_u32();
		reader.read_bytes(fields_before_sound_byte_size);
		if (const uint32_t sound = reader.read_u32(); sound != no_sound && sound != 0) entry.attack_sound = sound;
		reader.read_bytes(fields_after_sound_byte_size);
		entries.push_back(std::move(entry));
	}
	if (reader.get_remaining() != 0) throw FormatError(std::format("The graphics table is followed by {} unknown bytes", reader.get_remaining()));
	return entries;
}
} // namespace formats
