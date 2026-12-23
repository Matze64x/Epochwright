#include "formats/calamity_table.hpp"

#include "formats/byte_reader.hpp"
#include "formats/fixed_records.hpp"

namespace formats
{
namespace
{
constexpr std::size_t record_byte_size = 236;
constexpr std::size_t name_byte_size = 100;
constexpr std::size_t radius_offset = 100;
constexpr std::size_t range_offset = 120;
constexpr std::size_t number_offset = 128;
constexpr std::size_t duration_offset = 140;
constexpr std::size_t sound_offset = 212;
constexpr std::size_t energy_offset = 220;
constexpr std::size_t name_string_offset = 228;
} // namespace

std::vector<CalamityEntry> read_calamity_table(std::span<const std::byte> data)
{
	std::vector<CalamityEntry> entries;
	for (const std::span<const std::byte> record : read_fixed_records(data, record_byte_size, "calamity"))
	{
		const auto read_u32_at = [&](std::size_t offset) { return ByteReader(record.subspan(offset)).read_u32(); };
		CalamityEntry entry;
		entry.name = ByteReader(record).read_padded_string(name_byte_size);
		entry.number = read_u32_at(number_offset);
		ByteReader floats(record.subspan(radius_offset));
		entry.radius = floats.read_f32();
		entry.spread_chance = floats.read_f32();
		entry.range = ByteReader(record.subspan(range_offset)).read_f32();
		entry.duration_ms = read_u32_at(duration_offset);
		ByteReader costs(record.subspan(energy_offset));
		entry.energy = costs.read_u32();
		entry.victims = costs.read_u32();
		if (const uint32_t sound = read_u32_at(sound_offset); sound != 0xffffffff) entry.sound = sound;
		entry.name_string_id = read_u32_at(name_string_offset);
		entries.push_back(std::move(entry));
	}
	return entries;
}
} // namespace formats
