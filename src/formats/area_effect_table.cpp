#include "formats/area_effect_table.hpp"

#include "formats/byte_reader.hpp"
#include "formats/fixed_records.hpp"

namespace formats
{
namespace
{
constexpr std::size_t record_byte_size = 188;
constexpr std::size_t name_byte_size = 100;
constexpr std::size_t number_offset = 104;
constexpr std::size_t healing_offset = 140;
constexpr std::size_t range_offset = 156;

std::optional<AreaEffectKind> to_kind(uint32_t value)
{
	switch (value)
	{
	case 1: return AreaEffectKind::Healing;
	case 3: return AreaEffectKind::TempleProtection;
	case 4: return AreaEffectKind::UniversityProtection;
	case 5: return AreaEffectKind::TownMorale;
	case 6: return AreaEffectKind::Morale;
	default: return std::nullopt;
	}
}
} // namespace

std::vector<AreaEffectEntry> read_area_effect_table(std::span<const std::byte> data)
{
	std::vector<AreaEffectEntry> entries;
	for (const std::span<const std::byte> record : read_fixed_records(data, record_byte_size, "area effect"))
	{
		AreaEffectEntry entry;
		entry.name = ByteReader(record).read_padded_string(name_byte_size);
		ByteReader reader(record.subspan(number_offset));
		entry.number = reader.read_u32();
		entry.kind = to_kind(reader.read_u32());
		entry.healing = ByteReader(record.subspan(healing_offset)).read_u32();
		entry.range = ByteReader(record.subspan(range_offset)).read_f32();
		entries.push_back(std::move(entry));
	}
	return entries;
}
} // namespace formats
