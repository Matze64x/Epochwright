#include "formats/graphics_table.hpp"

#include <algorithm>
#include <format>

#include "formats/byte_reader.hpp"
#include "formats/error.hpp"
#include "formats/texture_path.hpp"

namespace formats
{
namespace
{
constexpr std::size_t internal_name_byte_size = 100;
constexpr std::size_t fields_byte_size = 612;
// from the start of the fields; the last seven follow each other
constexpr std::array<std::size_t, GraphicsEntry::action_count> animation_offsets{16, 56, 96, 136, 176, 264, 304, 344, 384, 424, 464, 504};
constexpr std::size_t sound_offset = 48;
constexpr std::size_t walking_sound_offset = 88;
constexpr uint32_t max_animation_ms = 10000;
constexpr uint32_t max_frame = 100000;
constexpr uint32_t no_sound = 0xffffffff;

std::optional<uint32_t> to_sound(uint32_t value)
{
	return value == no_sound || value == 0 ? std::nullopt : std::optional(value);
}

GraphicsEntry::Animation read_animation(std::span<const std::byte> data)
{
	ByteReader reader(data);
	reader.read_u32(); // flags that aren't known yet
	GraphicsEntry::Animation animation;
	animation.first_frame = reader.read_u32();
	animation.last_frame = reader.read_u32();
	const uint32_t ms_per_frame = reader.read_u32();
	reader.read_u32(); // whether it repeats
	const uint32_t pause_ms = reader.read_u32();
	animation.action_frame = std::clamp(reader.read_u32(), animation.first_frame, std::max(animation.first_frame, animation.last_frame));
	// a single frame is no animation, and what isn't in use has other values
	if (animation.first_frame >= animation.last_frame || ms_per_frame == 0 || ms_per_frame > max_animation_ms || animation.last_frame > max_frame) return {};
	animation.seconds_per_frame = float(ms_per_frame) / 1000.0f;
	animation.pause_seconds = float(pause_ms) / 1000.0f;
	reader.read_u32();
	animation.sound = to_sound(reader.read_u32());
	return animation;
}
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
		entry.look.texture_path = remove_texture_extension(reader.read_unterminated_string());
		for (GraphicsEntry::Look& look : entry.alternative_looks)
		{
			// here the texture comes first
			look.texture_path = remove_texture_extension(reader.read_unterminated_string());
			look.model_path = reader.read_unterminated_string();
		}
		if (!reader.read_unterminated_string().empty()) throw FormatError(std::format("The graphics entry \"{}\" uses an unknown field", entry.name));
		entry.shadow_texture_path = remove_texture_extension(reader.read_unterminated_string());
		reader.read_bytes(internal_name_byte_size); // the name once more
		entry.id = reader.read_u32();
		const std::span<const std::byte> fields = reader.read_bytes(fields_byte_size);
		entry.attack_sound = to_sound(ByteReader(fields.subspan(sound_offset)).read_u32());
		entry.walking_sound = to_sound(ByteReader(fields.subspan(walking_sound_offset)).read_u32());
		for (std::size_t j = 0; j < animation_offsets.size(); j++) entry.animations[j] = read_animation(fields.subspan(animation_offsets[j]));
		entries.push_back(std::move(entry));
	}
	if (reader.get_remaining() != 0) throw FormatError(std::format("The graphics table is followed by {} unknown bytes", reader.get_remaining()));
	return entries;
}
} // namespace formats
